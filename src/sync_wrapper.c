/**
 * @file sync_wrapper.c
 * @brief İzlenebilir senkronizasyon kilidi (Traceable Monitor Lock) gerçeklemesi.
 *
 * Sorumlu: Kişi 2 (Adım 4)
 *
 * Bu modül her paylaşılan kaynak kilidini (R_A, R_B, ...) pthread_mutex_t +
 * pthread_cond_t ikilisiyle kurulmuş bir "monitör kilidi" olarak sarmalar.
 * Kilidin mantıksal durumu (is_locked / owner_thread_id) dahili mutex
 * (internal_mtx) ile korunur; kilit meşgulse isteyen iş parçacığı koşul
 * değişkeninde (available_cv) CPU tüketmeden uyur.
 *
 * Kilit Yaşam Döngüsü (WAIT -> HOLD -> RELEASE):
 *  1. WAIT    : Kilit meşgul bulunursa çekişme (contention) sayılır, deadlock
 *               modülüne bekleme kenarı (iş parçacığı -> kaynak) bildirilir ve
 *               "Is parcacigi C2, R_A kilidini bekliyor" loglanır.
 *  2. HOLD    : Kilit alındığında bekleme kenarı silinip sahiplik kenarı
 *               (kaynak -> iş parçacığı) eklenir, bekleme süresi metrics.h'ye
 *               aktarılır ve "Is parcacigi C2, R_A kilidini aldi" loglanır.
 *  3. RELEASE : Kilit bırakılırken sahiplik kenarı silinir, bekleyenlerden
 *               biri uyandırılır ve "Is parcacigi C2, R_A kilidini birakti"
 *               loglanır.
 *
 * Kilit Sıralaması (modüller arası iç kilitlenmeyi önleyen hiyerarşi):
 *    (tampon cond_mtx) -> internal_mtx -> { deadlock mtx | logger mtx }
 *  - metrics.h fonksiyonları ve "aldi" logu internal_mtx bırakıldıktan sonra
 *    çağrılır; metrik mutex'i hiçbir zaman internal_mtx altında alınmaz.
 *  - Deadlock kancaları internal_mtx tutulurken çağrılır. Böylece RAG/WFG
 *    grafiği, kilidin gerçek durum değişiklikleriyle birebir aynı sırada
 *    güncellenir ve izleyicinin aldığı anlık görüntü her zaman tutarlıdır.
 *  - Deadlock modülü kendi mutex'ini tutarken hiçbir sync_lock_* fonksiyonu
 *    çağırmaz (kurtarma uyandırması mutex bırakıldıktan sonra yapılır).
 *  - "aldi" logu kilit elde edildikten, "birakti" logu ise kilit henüz
 *    bırakılmadan yazılır; böylece aynı kilide ait log satırlarının sırası
 *    gerçek sahiplik sırasıyla her zaman aynıdır.
 *
 * Kurtarma (--recover) ve Kapanış:
 *  - Bekleyen iş parçacığı her uyanışında sırasıyla şunlara bakar:
 *    (1) kilit boşaldı mı, (2) kapanış istendi mi, (3) deadlock modülü onu
 *    kurban (victim) seçti mi. Döngüden çıkınca kapanış her zaman önceliklidir
 *    (kilit boşalmış olsa bile OS_ERR_SHUTDOWN döner). Kurban seçildiyse ve
 *    kilit hâlâ meşgulse beklemeyi iptal eder ve OS_ERR_ABORTED döner; çağıran
 *    (consumer.c) elindeki ilk kilidi bırakarak döngüsel beklemeyi kırar ve
 *    geri çekilir (backoff). Kilit o arada boşaldıysa kurban da normal biçimde
 *    kilidi alır (döngü zaten çözülmüştür) ve kurbanlık bayrağı temizlenir.
 *  - sync_lock_signal_shutdown() tüm bekleyenleri OS_ERR_SHUTDOWN ile uyandırır.
 *    Kilidi elinde tutan iş parçacığı onu kapanıştan sonra da normal biçimde
 *    bırakabilir.
 *
 * Metrik Sözleşmesi (Kişi 3 için):
 *  - metrics_register_resource() sync_lock_init() içinde bir kez çağrılır.
 *  - metrics_record_lock_wait() yalnızca BAŞARILI her kilit alımında bir kez
 *    çağrılır: wait_ms = bekleme süresi, had_contention = kilit meşgul
 *    bulunup beklendi mi, current_waiters = beklemeye girildiği andaki
 *    bekleyen sayısı (kendisi dahil; beklenmediyse 0).
 *  - Başarısız trylock ve iptal edilen beklemeler metrics.h'ye gönderilmez;
 *    bunlar SyncLock sayaçlarında ve deadlock modülünde tutulur.
 */

#include "sync_wrapper.h"
#include "deadlock.h"
#include "metrics.h"
#include "logger.h"

#include <stdio.h>
#include <string.h>

/** Kilidin sahibi olmadığını gösteren iş parçacığı indeksi */
#define SYNC_NO_OWNER (-1)

/* ============================================================================
 * Dahili Yardımcılar
 * ============================================================================ */

/**
 * @brief NULL veya boş iş parçacığı adı geçilirse güvenli yedek isim döner.
 */
static const char *sync_safe_name(const char *thread_name) {
    return (thread_name != NULL && thread_name[0] != '\0')
               ? thread_name
               : "Bilinmeyen";
}

/**
 * @brief Kilidin başlatılmış ve kullanılabilir olup olmadığını denetler.
 *
 * initialized alanı yalnızca sync_lock_init() / sync_lock_destroy() içinde
 * değiştirilir; bu iki çağrı iş parçacıkları çalışırken yapılmamalıdır.
 */
static bool sync_lock_usable(const SyncLock *lock) {
    return lock != NULL && lock->initialized;
}

/**
 * @brief Beklemeye giren iş parçacığını sayar ve en yüksek eşzamanlı bekleyen
 *        sayısını günceller. Çağıran internal_mtx'i tutmalıdır.
 *
 * @return Bu iş parçacığı dahil, anlık bekleyen iş parçacığı sayısı.
 */
static unsigned int sync_enter_wait_locked(SyncLock *lock) {
    lock->current_waiters++;
    if (lock->current_waiters > lock->peak_waiters) {
        lock->peak_waiters = lock->current_waiters;
    }
    return lock->current_waiters;
}

/**
 * @brief Bekleme sırasından çıkan iş parçacığını sayaçtan düşer.
 *        Çağıran internal_mtx'i tutmalıdır.
 */
static void sync_leave_wait_locked(SyncLock *lock) {
    if (lock->current_waiters > 0U) {
        lock->current_waiters--;
    }
}

/* ============================================================================
 * Kilit Yaşam Döngüsü: Başlatma ve Yok Etme
 * ============================================================================ */

OsStatus sync_lock_init(SyncLock *lock,
                        int resource_id,
                        const char *name,
                        struct DeadlockDetector *dd,
                        struct MetricsCollector *mc) {
    OS_CHECK_NULL(lock);
    if (resource_id < 0) {
        fprintf(stderr,
                "[HATA] sync_lock_init: Gecersiz kaynak indeksi (%d).\n",
                resource_id);
        return OS_ERR_INVALID_ARG;
    }

    /* Yapının tüm alanlarını temiz başlangıç durumuna sıfırla */
    memset(lock, 0, sizeof(*lock));
    lock->resource_id       = resource_id;
    lock->is_locked         = false;
    lock->owner_thread_id   = SYNC_NO_OWNER;
    lock->shutdown          = false;
    lock->deadlock_detector = dd;
    lock->metrics           = mc;

    /* Kilit adı verilmemişse kaynak indeksinden türet (örn: "R3") */
    if (name != NULL && name[0] != '\0') {
        str_copy_safe(lock->name, sizeof(lock->name), name);
    } else {
        (void)snprintf(lock->name, sizeof(lock->name), "R%d", resource_id);
    }

    /* Kilit durumunu koruyan dahili mutex'i başlat */
    int rc = pthread_mutex_init(&lock->internal_mtx, NULL);
    if (rc != 0) {
        fprintf(stderr,
                "[HATA] sync_lock_init: %s icin mutex olusturulamadi (hata kodu: %d).\n",
                lock->name, rc);
        return OS_ERR_SYNC;
    }

    /* Kilit boşaldığında / kapanışta bekleyenleri uyandıracak koşul değişkeni */
    rc = pthread_cond_init(&lock->available_cv, NULL);
    if (rc != 0) {
        fprintf(stderr,
                "[HATA] sync_lock_init: %s icin kosul degiskeni olusturulamadi (hata kodu: %d).\n",
                lock->name, rc);
        pthread_mutex_destroy(&lock->internal_mtx);
        return OS_ERR_SYNC;
    }

    /*
     * Kilidi RAG grafiğine kaynak düğümü olarak kaydet. lock_ref olarak bu
     * kilidin adresi verilir; kurtarma sırasında deadlock modülü bekleyenleri
     * sync_lock_wake_all() ile bu adres üzerinden uyandırır. Kayıt işlemi
     * idempotenttir (aynı indeks tekrar kaydedilirse yalnızca güncellenir).
     */
    if (dd != NULL) {
        OsStatus st = deadlock_register_resource(dd, resource_id, lock->name,
                                                 RES_KIND_LOCK, lock);
        if (st != OS_OK) {
            fprintf(stderr,
                    "[HATA] sync_lock_init: %s kilitlenme grafigine kaydedilemedi (%s).\n",
                    lock->name, os_status_str(st));
            pthread_cond_destroy(&lock->available_cv);
            pthread_mutex_destroy(&lock->internal_mtx);
            return st;
        }
    }

    /* Kilidi çekişme metrikleri tablosuna kaydet (metrik hatası kritik değildir) */
    if (mc != NULL) {
        OsStatus st = metrics_register_resource(mc, resource_id, lock->name);
        if (st != OS_OK) {
            fprintf(stderr,
                    "[HATA] sync_lock_init: %s metrik tablosuna kaydedilemedi (%s); "
                    "kilit calismaya devam edecek.\n",
                    lock->name, os_status_str(st));
        }
    }

    lock->initialized = true;
    return OS_OK;
}

void sync_lock_destroy(SyncLock *lock) {
    if (!sync_lock_usable(lock)) {
        return;
    }

    pthread_mutex_lock(&lock->internal_mtx);
    if (lock->current_waiters > 0U) {
        /*
         * Üzerinde hâlâ uyuyan iş parçacığı olan bir koşul değişkenini yok etmek
         * tanımsız davranıştır. Bekleyenleri kapanış koduyla uyandır ve yok
         * etmeyi ertele; çağıran, iş parçacıklarını join ettikten sonra tekrar
         * sync_lock_destroy() çağırmalıdır.
         */
        unsigned int waiters = lock->current_waiters;
        lock->shutdown = true;
        pthread_cond_broadcast(&lock->available_cv);
        pthread_mutex_unlock(&lock->internal_mtx);
        logger_log(LOG_HATA,
                   "%s kilidi yok edilemedi: hala %u bekleyen is parcacigi var "
                   "(once kapanis + pthread_join yapilmali).",
                   lock->name, waiters);
        return;
    }
    bool still_held  = lock->is_locked;
    int  owner       = lock->owner_thread_id;
    lock->initialized = false;
    pthread_mutex_unlock(&lock->internal_mtx);

    if (still_held) {
        logger_log(LOG_HATA,
                   "%s kilidi yok edilirken hala tutuluyordu (sahip indeksi: %d).",
                   lock->name, owner);
    }

    /* Senkronizasyon nesnelerini oluşturma sırasının tersine göre serbest bırak */
    pthread_cond_destroy(&lock->available_cv);
    pthread_mutex_destroy(&lock->internal_mtx);

    lock->is_locked         = false;
    lock->owner_thread_id   = SYNC_NO_OWNER;
    lock->current_waiters   = 0U;
    lock->deadlock_detector = NULL;
    lock->metrics           = NULL;
}

/* ============================================================================
 * Kilit Alma (WAIT -> HOLD)
 * ============================================================================ */

OsStatus sync_lock_acquire(SyncLock *lock, int thread_id, const char *thread_name) {
    if (!sync_lock_usable(lock) || thread_id < 0) {
        return OS_ERR_INVALID_ARG;
    }

    const char       *tname          = sync_safe_name(thread_name);
    DeadlockDetector *dd             = lock->deadlock_detector;
    MetricsCollector *mc             = lock->metrics;
    double            start_ms       = get_monotonic_ms();
    bool              had_contention = false;
    unsigned int      waiters_seen   = 0U;

    pthread_mutex_lock(&lock->internal_mtx);

    /* Simülasyon süresi dolduysa yeni kilit isteği kabul edilmez */
    if (lock->shutdown) {
        pthread_mutex_unlock(&lock->internal_mtx);
        return OS_ERR_SHUTDOWN;
    }

    /* Özyinelemeli (recursive) alma desteklenmez: kendi kendini kilitlemeyi önle */
    if (lock->is_locked && lock->owner_thread_id == thread_id) {
        pthread_mutex_unlock(&lock->internal_mtx);
        logger_log(LOG_HATA,
                   "Is parcacigi %s, zaten tuttugu %s kilidini tekrar almaya calisti "
                   "(ozyinelemeli kilit desteklenmez).",
                   tname, lock->name);
        return OS_ERR_SYNC;
    }

    if (lock->is_locked) {
        /* ---------------- WAIT: kilit meşgul, çekişme var ---------------- */
        had_contention = true;
        lock->contention_count++;
        waiters_seen = sync_enter_wait_locked(lock);

        if (dd != NULL) {
            deadlock_on_lock_contention(dd, lock->resource_id);
            deadlock_on_lock_wait(dd, thread_id, lock->resource_id);
        }
        logger_log(LOG_SENKRON,
                   "Is parcacigi %s, %s kilidini bekliyor (kilit mesgul, bekleyen: %u)",
                   tname, lock->name, waiters_seen);

        bool is_victim = false;
        int  wait_rc   = 0;
        for (;;) {
            /* (1) Kilit boşaldıysa beklemeden çık ve kilidi al */
            if (!lock->is_locked) {
                break;
            }
            /* (2) Kapanış istendiyse beklemeyi sonlandır */
            if (lock->shutdown) {
                break;
            }
            /* (3) Deadlock modülü bu iş parçacığını kurban seçtiyse geri çekil */
            if (dd != NULL && deadlock_is_victim(dd, thread_id)) {
                is_victim = true;
                break;
            }
            /* Kilit serbest kalana, kapanışa veya kurtarma uyandırmasına kadar uyu */
            wait_rc = pthread_cond_wait(&lock->available_cv, &lock->internal_mtx);
            if (wait_rc != 0) {
                break;
            }
        }
        sync_leave_wait_locked(lock);

        if (lock->shutdown || is_victim || wait_rc != 0) {
            /* Bekleme kilit alınmadan sona erdi: WAIT kenarını grafikten kaldır */
            double waited_ms = get_elapsed_ms(start_ms);
            lock->total_wait_ms += waited_ms;
            if (dd != NULL) {
                deadlock_on_lock_wait_cancelled(dd, thread_id, lock->resource_id);
                if (is_victim) {
                    deadlock_clear_victim(dd, thread_id);
                }
            }
            bool shut = lock->shutdown;
            pthread_mutex_unlock(&lock->internal_mtx);

            if (wait_rc != 0) {
                logger_log(LOG_HATA,
                           "Is parcacigi %s, %s kilidini beklerken kosul degiskeni hatasi "
                           "(hata kodu: %d).",
                           tname, lock->name, wait_rc);
                return OS_ERR_SYNC;
            }
            if (shut) {
                logger_log(LOG_SENKRON,
                           "Is parcacigi %s, %s kilidi beklemesini kapanis nedeniyle "
                           "sonlandirdi (%.1f ms beklendi)",
                           tname, lock->name, waited_ms);
                return OS_ERR_SHUTDOWN;
            }
            logger_log(LOG_KILITLENME,
                       "Is parcacigi %s, %s kilidi beklemesini iptal etti (kilitlenme "
                       "kurbani, %.1f ms beklendi; geri cekiliyor)",
                       tname, lock->name, waited_ms);
            return OS_ERR_ABORTED;
        }
    }

    /* ---------------- HOLD: kilit bu iş parçacığına geçti ---------------- */
    lock->is_locked       = true;
    lock->owner_thread_id = thread_id;
    lock->acquire_count++;
    double wait_ms = get_elapsed_ms(start_ms);
    lock->total_wait_ms += wait_ms;
    if (dd != NULL) {
        deadlock_on_lock_acquired(dd, thread_id, lock->resource_id);
    }
    pthread_mutex_unlock(&lock->internal_mtx);

    /*
     * Log ve metrik kaydı dahili mutex dışında yapılır. Mantıksal kilit hâlâ
     * bu iş parçacığında olduğundan "aldi" satırı, aynı kilidin bir sonraki
     * "birakti" satırından önce yazılmış olur.
     */
    logger_log_lock_acquired(tname, lock->name);
    if (mc != NULL) {
        metrics_record_lock_wait(mc, thread_id, lock->resource_id,
                                 wait_ms, had_contention, waiters_seen);
    }
    return OS_OK;
}

OsStatus sync_lock_try_acquire(SyncLock *lock, int thread_id, const char *thread_name) {
    if (!sync_lock_usable(lock) || thread_id < 0) {
        return OS_ERR_INVALID_ARG;
    }

    const char       *tname = sync_safe_name(thread_name);
    DeadlockDetector *dd    = lock->deadlock_detector;
    MetricsCollector *mc    = lock->metrics;

    pthread_mutex_lock(&lock->internal_mtx);

    if (lock->shutdown) {
        pthread_mutex_unlock(&lock->internal_mtx);
        return OS_ERR_SHUTDOWN;
    }

    if (lock->is_locked) {
        /* Kilit meşgul: beklemeden dön. Başka bir iş parçacığı tutuyorsa çekişme say. */
        bool         by_other = (lock->owner_thread_id != thread_id);
        unsigned int waiters  = lock->current_waiters;
        if (by_other) {
            lock->contention_count++;
            if (dd != NULL) {
                deadlock_on_lock_contention(dd, lock->resource_id);
            }
        }
        pthread_mutex_unlock(&lock->internal_mtx);

        if (by_other) {
            logger_log(LOG_SENKRON,
                       "Is parcacigi %s, %s kilidini alamadi (trylock basarisiz: kilit "
                       "mesgul, bekleyen: %u)",
                       tname, lock->name, waiters);
        }
        return OS_ERR_BUSY;
    }

    /* Kilit boş: beklemeden al (HOLD) */
    lock->is_locked       = true;
    lock->owner_thread_id = thread_id;
    lock->acquire_count++;
    if (dd != NULL) {
        deadlock_on_lock_acquired(dd, thread_id, lock->resource_id);
    }
    pthread_mutex_unlock(&lock->internal_mtx);

    logger_log_lock_acquired(tname, lock->name);
    if (mc != NULL) {
        metrics_record_lock_wait(mc, thread_id, lock->resource_id, 0.0, false, 0U);
    }
    return OS_OK;
}

/* ============================================================================
 * Kilit Bırakma (RELEASE)
 * ============================================================================ */

OsStatus sync_lock_release(SyncLock *lock, int thread_id, const char *thread_name) {
    if (!sync_lock_usable(lock)) {
        return OS_ERR_INVALID_ARG;
    }

    const char       *tname = sync_safe_name(thread_name);
    DeadlockDetector *dd    = lock->deadlock_detector;

    pthread_mutex_lock(&lock->internal_mtx);

    /* Yalnızca kilidin gerçek sahibi kilidi bırakabilir */
    if (!lock->is_locked || lock->owner_thread_id != thread_id) {
        bool held  = lock->is_locked;
        int  owner = lock->owner_thread_id;
        pthread_mutex_unlock(&lock->internal_mtx);
        logger_log(LOG_HATA,
                   "Is parcacigi %s, sahibi olmadigi %s kilidini birakmaya calisti "
                   "(kilit %s, sahip indeksi: %d).",
                   tname, lock->name, held ? "tutuluyor" : "bos", owner);
        return OS_ERR_SYNC;
    }

    /*
     * RELEASE logu kilit hâlâ bu iş parçacığındayken yazılır: böylece bir
     * sonraki sahibin "aldi" satırı her zaman bu satırdan sonra gelir.
     */
    logger_log_lock_released(tname, lock->name);

    lock->is_locked       = false;
    lock->owner_thread_id = SYNC_NO_OWNER;
    if (dd != NULL) {
        deadlock_on_lock_released(dd, thread_id, lock->resource_id);
    }

    /* Bekleyen varsa birini uyandır (uyanan, döngüde kilidi yeniden denetler) */
    if (lock->current_waiters > 0U) {
        pthread_cond_signal(&lock->available_cv);
    }
    pthread_mutex_unlock(&lock->internal_mtx);
    return OS_OK;
}

/* ============================================================================
 * Kapanış, Kurtarma Uyandırması ve İstatistikler
 * ============================================================================ */

void sync_lock_signal_shutdown(SyncLock *lock) {
    if (!sync_lock_usable(lock)) {
        return;
    }

    pthread_mutex_lock(&lock->internal_mtx);
    bool         already = lock->shutdown;
    unsigned int waiters = lock->current_waiters;
    lock->shutdown = true;
    /* Uyuyan tüm iş parçacıkları kapanış bayrağını görüp OS_ERR_SHUTDOWN ile döner */
    pthread_cond_broadcast(&lock->available_cv);
    pthread_mutex_unlock(&lock->internal_mtx);

    if (!already) {
        logger_log(LOG_SENKRON,
                   "%s kilidi kapanis moduna alindi (%u bekleyen is parcacigi uyandirildi)",
                   lock->name, waiters);
    }
}

void sync_lock_wake_all(SyncLock *lock) {
    if (!sync_lock_usable(lock)) {
        return;
    }

    /*
     * Kilitlenme kurtarması: tüm bekleyenler uyanır. Kurban seçilen iş
     * parçacığı beklemeyi iptal edip OS_ERR_ABORTED döner; diğerleri kilit hâlâ
     * meşgul olduğu için döngüde yeniden uykuya geçer.
     */
    pthread_mutex_lock(&lock->internal_mtx);
    pthread_cond_broadcast(&lock->available_cv);
    pthread_mutex_unlock(&lock->internal_mtx);
}

void sync_lock_get_stats(SyncLock *lock, SyncLockStats *out) {
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    if (!sync_lock_usable(lock)) {
        return;
    }

    /* Tutarlı bir anlık görüntü için tüm sayaçları tek kritik bölgede kopyala */
    pthread_mutex_lock(&lock->internal_mtx);
    out->acquire_count    = lock->acquire_count;
    out->contention_count = lock->contention_count;
    out->total_wait_ms    = lock->total_wait_ms;
    out->current_waiters  = lock->current_waiters;
    out->peak_waiters     = lock->peak_waiters;
    pthread_mutex_unlock(&lock->internal_mtx);
}
