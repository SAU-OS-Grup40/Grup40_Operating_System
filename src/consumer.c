/**
 * @file consumer.c
 * @brief Tüketici (Consumer) ve zincirli üretici-tüketici (B>C3>A) gerçeklemesi.
 *
 * Sorumlu: Kişi 1 (Adım 3)
 *
 * Üç farklı çalışma senaryosunu tek temiz modülde yönetir:
 *  1. Saf Tüketici (A>C1 — out_buffer == NULL):
 *     in_buffer'dan tamsayı alır (boşsa bekler), hesaplamayı simüle etmek
 *     için interval_ms kadar uyur.
 *  2. Normal Zincirli Tüketici (B>C3>A — out_buffer != NULL, deadlock_sim_mode == false):
 *     in_buffer'dan veri alır (kilidi hemen bırakır), interval_ms süresince
 *     işler (değeri dönüştürür), sonucu out_buffer'a ekler. Normal çalışma ve
 *     Deney 5 (Döngüsel Bağımlılık) bu güvenli yolu kullanır.
 *  3. Deney 3 Yapay Kilitlenme Modu (out_buffer != NULL, deadlock_sim_mode == true):
 *     PDF Sayfa 4 yönergesi gereği A>C>B ve B>C>A iş parçacıkları kaynak
 *     tampon (in_buffer) kilidini elinde tutarken hedef tampon (out_buffer)
 *     kilidini ister (zıt kilit sırası: A->B ve B->A). Böylece gerçek döngüsel
 *     bekleme (circular wait) oluşur. Kişi 2'nin deadlock tespit modülü döngüyü
 *     yakalayıp kurban seçerse (OS_ERR_ABORTED), kurban ilk kilidini güvenle
 *     bırakır, rastgele geri çekilme (backoff) yapar ve 60 sn boyunca gerçek
 *     kilitlenme sıklığı ölçülebilir.
 */

#include "consumer.h"
#include "logger.h"

#include <stdio.h>

/** Kapanış bayrağının denetleneceği en büyük tek uyku dilimi (ms) */
#define CONSUMER_SLEEP_SLICE_MS 25U

/**
 * @brief İş parçacığına özel, veri yarışmasız xorshift32 rastgele sayı üreteci.
 */
static unsigned int next_local_rand(unsigned int *state) {
    unsigned int x = (*state == 0U) ? 1357924681U : *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

/**
 * @brief Simülasyon sonlandırma bayrağına duyarlı milisaniye uyku yardımcısı.
 */
static void sleep_interruptible(unsigned int total_ms, atomic_bool *stop_flag) {
    unsigned int remaining = total_ms;
    while (remaining > 0U && !atomic_load(stop_flag)) {
        unsigned int step = (remaining > CONSUMER_SLEEP_SLICE_MS)
                                ? CONSUMER_SLEEP_SLICE_MS
                                : remaining;
        sleep_ms(step);
        remaining -= step;
    }
}

/**
 * @brief 1. Yol: Saf tüketici döngüsü (örn: A>C1).
 *
 * Tampon boşsa buffer_pop() içinde bloke olur; yalnızca veri çektiğinde
 * interval_ms kadar hesaplama simülasyonu yapar.
 */
static void run_simple_consumer(ConsumerArgs *args) {
    const ThreadConfig *cfg = args->config;
    BoundedBuffer *in_buf   = args->in_buffer;

    while (!atomic_load(args->stop_flag)) {
        int item = 0;
        OsStatus st = buffer_pop(in_buf, &item, cfg->id, cfg->name);

        if (st == OS_ERR_SHUTDOWN) {
            break;
        }
        if (st == OS_ERR_ABORTED) {
            sleep_interruptible(5U, args->stop_flag);
            continue;
        }
        if (st != OS_OK) {
            logger_log(LOG_HATA,
                       "Tuketici %s tampondan okuma hatasi (%s): %s",
                       cfg->name, in_buf->name, os_status_str(st));
            break;
        }

        /* Hesaplama süresini simüle etmek için yapılandırılan süre kadar bekle */
        sleep_interruptible(cfg->interval_ms, args->stop_flag);
    }
}

/**
 * @brief 2. Yol: Güvenli zincirli üretici-tüketici döngüsü (örn: B>C3>A).
 *
 * İki tamponun kilidini asla aynı anda tutmaz: önce in_buffer'dan çeker ve
 * kilidi bırakır, veriyi işler (sleep_ms), ardından out_buffer'a ekler.
 */
static void run_chained_consumer_normal(ConsumerArgs *args) {
    const ThreadConfig *cfg = args->config;
    BoundedBuffer *in_buf   = args->in_buffer;
    BoundedBuffer *out_buf  = args->out_buffer;

    while (!atomic_load(args->stop_flag)) {
        int item = 0;

        /* 1. Kaynak tampondan veri al (boşsa bekler, alınca kilidi bırakır) */
        OsStatus st = buffer_pop(in_buf, &item, cfg->id, cfg->name);
        if (st == OS_ERR_SHUTDOWN) {
            break;
        }
        if (st == OS_ERR_ABORTED) {
            sleep_interruptible(5U, args->stop_flag);
            continue;
        }
        if (st != OS_OK) {
            logger_log(LOG_HATA,
                       "Zincirli tuketici %s okuma hatasi (%s): %s",
                       cfg->name, in_buf->name, os_status_str(st));
            break;
        }

        /* 2. Alınan veriyi işle (hesaplama simülasyonu + veri dönüşümü) */
        sleep_interruptible(cfg->interval_ms, args->stop_flag);
        if (atomic_load(args->stop_flag)) {
            break;
        }
        int processed_item = item + 1;

        /* 3. İşlenen veriyi hedef tampona ekle (doluysa bekler) */
        st = buffer_push(out_buf, processed_item, cfg->id, cfg->name);
        if (st == OS_ERR_SHUTDOWN) {
            break;
        }
        if (st == OS_ERR_ABORTED) {
            sleep_interruptible(5U, args->stop_flag);
            continue;
        }
        if (st != OS_OK) {
            logger_log(LOG_HATA,
                       "Zincirli tuketici %s yazma hatasi (%s): %s",
                       cfg->name, out_buf->name, os_status_str(st));
            break;
        }
    }
}

/**
 * @brief 3. Yol: Deney 3 için yapay zıt kilit sırası (A->B ve B->A) döngüsü.
 *
 * Kilit edinim sırası kasıtlı olarak in_buffer -> out_buffer biçimindedir.
 * İlk kilidi aldıktan sonra kısa bir tutma penceresi bırakarak zıt yönlü
 * diğer zincirli tüketicilerin kendi ilk kilitlerini almasına fırsat tanır
 * ve gerçek döngüsel bekleme (deadlock) oluşturur.
 */
static void run_chained_consumer_deadlock_sim(ConsumerArgs *args,
                                              unsigned int *rng_state) {
    const ThreadConfig *cfg = args->config;
    BoundedBuffer *in_buf   = args->in_buffer;
    BoundedBuffer *out_buf  = args->out_buffer;

    /* Aynı tampona kendine-dönüş varsa kendi kendini kilitlememek için normal moda düş */
    if (in_buf == out_buf) {
        run_chained_consumer_normal(args);
        return;
    }

    /* İlk kilidi elde tutma ve kalan hesaplama sürelerini böl */
    unsigned int hold_ms = (cfg->interval_ms >= 4U) ? (cfg->interval_ms / 2U) : 2U;
    unsigned int rest_ms = (cfg->interval_ms > hold_ms) ? (cfg->interval_ms - hold_ms) : 2U;

    while (!atomic_load(args->stop_flag)) {
        /* 1. Kaynak tampon kilidini (örn: R_A veya R_B) al */
        OsStatus st1 = buffer_acquire_lock(in_buf, cfg->id, cfg->name);
        if (st1 == OS_ERR_SHUTDOWN) {
            break;
        }
        if (st1 == OS_ERR_ABORTED) {
            if (args->metrics != NULL) {
                metrics_record_recovery(args->metrics, cfg->id);
            }
            unsigned int backoff_ms = 10U + (next_local_rand(rng_state) % 25U);
            sleep_interruptible(backoff_ms, args->stop_flag);
            continue;
        }
        if (st1 != OS_OK) {
            logger_log(LOG_HATA,
                       "Tuketici %s ilk kilit alma hatasi (%s): %s",
                       cfg->name, in_buf->name, os_status_str(st1));
            break;
        }

        /* 2. İlk kilidi tutarken kısa bekleme: zıt yönlü thread'lerle çakışma penceresi */
        sleep_interruptible(hold_ms, args->stop_flag);
        if (atomic_load(args->stop_flag)) {
            buffer_release_lock(in_buf, cfg->id, cfg->name);
            break;
        }

        /* 3. İlk kilit HÂLÂ ELDEYKEN hedef tampon kilidini iste (AB-BA kilitlenme noktası) */
        OsStatus st2 = buffer_acquire_lock(out_buf, cfg->id, cfg->name);
        if (st2 == OS_ERR_SHUTDOWN) {
            /* Süre doldu: önce tuttuğumuz ilk kilidi güvenle bırak, sonra çık */
            buffer_release_lock(in_buf, cfg->id, cfg->name);
            break;
        }
        if (st2 == OS_ERR_ABORTED) {
            /*
             * Deadlock tespit modülü bu iş parçacığını kurtarma kurbanı seçti:
             * İlk kilidi hemen bırakarak karşıdaki iş parçacığının önünü aç ve
             * rastgele geri çekilme (backoff) ile döngüyü kır.
             */
            buffer_release_lock(in_buf, cfg->id, cfg->name);
            if (args->metrics != NULL) {
                metrics_record_recovery(args->metrics, cfg->id);
            }
            unsigned int backoff_ms = 10U + (next_local_rand(rng_state) % 25U);
            sleep_interruptible(backoff_ms, args->stop_flag);
            continue;
        }
        if (st2 != OS_OK) {
            buffer_release_lock(in_buf, cfg->id, cfg->name);
            logger_log(LOG_HATA,
                       "Tuketici %s ikinci kilit alma hatasi (%s): %s",
                       cfg->name, out_buf->name, os_status_str(st2));
            break;
        }

        /*
         * 4. Her iki kilit de elimizde! Veri kaybını önlemek için yalnızca
         * in_buf boş değilse ve out_buf dolu değilse atomik aktarım yap.
         */
        if (!buffer_is_empty(in_buf) && !buffer_is_full(out_buf)) {
            int item = 0;
            if (buffer_try_pop_locked(in_buf, &item, cfg->id, cfg->name) == OS_OK) {
                int processed_item = item + 1;
                (void)buffer_try_push_locked(out_buf, processed_item, cfg->id, cfg->name);
            }
        }

        /* 5. Kilitleri alınış sırasının tersine göre serbest bırak */
        buffer_release_lock(out_buf, cfg->id, cfg->name);
        buffer_release_lock(in_buf, cfg->id, cfg->name);

        /* Kalan hesaplama süresini tamamla */
        sleep_interruptible(rest_ms, args->stop_flag);
    }
}

void *consumer_thread_func(void *arg) {
    ConsumerArgs *args = (ConsumerArgs *)arg;

    /* Temel argüman geçerliliği kontrolü */
    if (args == NULL || args->config == NULL ||
        args->in_buffer == NULL || args->stop_flag == NULL) {
        logger_log(LOG_HATA, "consumer_thread_func: Gecersiz arguman (NULL).");
        return NULL;
    }

    const ThreadConfig *cfg = args->config;

    /* Geri çekilme (backoff) için iş parçacığına özel yerel tohum */
    unsigned int rng_state = args->seed ^ ((unsigned int)(cfg->id + 31) * 2246822519U);
    if (rng_state == 0U) {
        rng_state = (unsigned int)(cfg->id + 41) * 3266489917U;
    }

    if (args->out_buffer == NULL) {
        logger_log(LOG_BILGI,
                   "Tuketici %s baslatildi (kaynak: %s, sure: %u ms).",
                   cfg->name, args->in_buffer->name, cfg->interval_ms);
        run_simple_consumer(args);
    } else if (args->deadlock_sim_mode) {
        logger_log(LOG_BILGI,
                   "Zincirli tuketici %s baslatildi [KILITLENME MODU] (%s -> %s, sure: %u ms).",
                   cfg->name, args->in_buffer->name, args->out_buffer->name, cfg->interval_ms);
        run_chained_consumer_deadlock_sim(args, &rng_state);
    } else {
        logger_log(LOG_BILGI,
                   "Zincirli tuketici %s baslatildi (%s -> %s, sure: %u ms).",
                   cfg->name, args->in_buffer->name, args->out_buffer->name, cfg->interval_ms);
        run_chained_consumer_normal(args);
    }

    logger_log(LOG_BILGI, "Tuketici %s sonlandirildi.", cfg->name);
    return NULL;
}
