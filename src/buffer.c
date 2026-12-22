/**
 * @file buffer.c
 * @brief Paylaşılan sınırlı dairesel tampon (Bounded Circular Buffer) gerçeklemesi.
 *
 * Sorumlu: Kişi 1 (Adım 2)
 *
 * Bu modül, üretici ve tüketici iş parçacıkları arasında veri aktarımını
 * sağlayan sabit kapasiteli, FIFO (İlk Giren İlk Çıkar) sırasına uyan bir
 * dairesel tampon (ring buffer) uygular.
 *
 * Senkronizasyon ve Kilit Hiyerarşisi Tasarımı:
 *  - Her tampon iki düzeyde korunur:
 *      1. buf->lock (SyncLock — örn. R_A, R_B): Karşılıklı dışlama (mutual
 *         exclusion), kilit loglama, çekişme (contention) ölçümü ve RAG/WFG
 *         kilitlenme izlemesini sağlar.
 *      2. buf->cond_mtx + not_full_cv / not_empty_cv: Tampon dolu veya boş
 *         olduğunda üretici/tüketici iş parçacıklarını CPU tüketmeden uyutur.
 *  - Kilitlenme ve kayıp uyandırma (lost wakeup) önleme kuralı:
 *      * Tampon dolu/boş nedeniyle uykuya yatmadan hemen önce buf->lock
 *        serbest bırakılır; ancak buf->cond_mtx bu esnada tutulmaya devam
 *        edilir. Böylece karşı iş parçacığı buf->lock'u alabilse bile, bekleyen
 *        iş parçacığı pthread_cond_wait() içine atomik olarak girene kadar
 *        sinyal (signal) gönderemez. Sonuç: sıfır kayıp uyandırma ve sıfır
 *        iç kilitlenme.
 */

#include "buffer.h"
#include "logger.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/**
 * @brief NULL iş parçacığı adı geçilirse güvenli yedek isim döner.
 */
static const char *safe_thread_name(const char *thread_name) {
    return (thread_name != NULL && thread_name[0] != '\0')
               ? thread_name
               : "Bilinmeyen";
}

/* ============================================================================
 * Tampon Yaşam Döngüsü: Oluşturma ve Yok Etme
 * ============================================================================ */

OsStatus buffer_create(BoundedBuffer *buf,
                       int id,
                       const char *name,
                       int capacity,
                       int lock_resource_id,
                       DeadlockDetector *dd,
                       MetricsCollector *mc) {
    OS_CHECK_NULL(buf);
    OS_CHECK_NULL(name);

    if (name[0] == '\0' || capacity <= 0) {
        fprintf(stderr,
                "[HATA] buffer_create: Gecersiz tampon adi veya kapasite (%d).\n",
                capacity);
        return OS_ERR_INVALID_ARG;
    }

    /* Yapının tüm alanlarını temiz başlangıç durumuna sıfırla */
    memset(buf, 0, sizeof(BoundedBuffer));

    /* Dairesel tamsayı dizisi için dinamik bellek ayır */
    buf->items = (int *)safe_calloc((size_t)capacity, sizeof(int));
    if (buf->items == NULL) {
        return OS_ERR_MEMORY;
    }

    buf->id                = id;
    buf->capacity          = capacity;
    buf->head              = 0;
    buf->tail              = 0;
    buf->count             = 0;
    buf->shutdown          = false;
    buf->deadlock_detector = dd;
    buf->metrics           = mc;
    str_copy_safe(buf->name, sizeof(buf->name), name);

    /* Tampona karşılık gelen izlenebilir kaynak kilidi adını oluştur (örn: R_A) */
    char lock_name[MAX_NAME_LEN];
    snprintf(lock_name, sizeof(lock_name), "R_%.*s",
             (int)(sizeof(lock_name) - 3U), buf->name);

    OsStatus st = sync_lock_init(&buf->lock, lock_resource_id, lock_name, dd, mc);
    if (st != OS_OK) {
        free(buf->items);
        buf->items = NULL;
        return st;
    }

    /* Koşul değişkeni mutex'ini başlat */
    if (pthread_mutex_init(&buf->cond_mtx, NULL) != 0) {
        sync_lock_destroy(&buf->lock);
        free(buf->items);
        buf->items = NULL;
        return OS_ERR_SYNC;
    }

    /* Dolu değil (üreticiler için) koşul değişkenini başlat */
    if (pthread_cond_init(&buf->not_full_cv, NULL) != 0) {
        pthread_mutex_destroy(&buf->cond_mtx);
        sync_lock_destroy(&buf->lock);
        free(buf->items);
        buf->items = NULL;
        return OS_ERR_SYNC;
    }

    /* Boş değil (tüketiciler için) koşul değişkenini başlat */
    if (pthread_cond_init(&buf->not_empty_cv, NULL) != 0) {
        pthread_cond_destroy(&buf->not_full_cv);
        pthread_mutex_destroy(&buf->cond_mtx);
        sync_lock_destroy(&buf->lock);
        free(buf->items);
        buf->items = NULL;
        return OS_ERR_SYNC;
    }

    return OS_OK;
}

void buffer_destroy(BoundedBuffer *buf) {
    if (buf == NULL || buf->items == NULL) {
        return;
    }

    /* Senkronizasyon nesnelerini oluşturma sırasının tersine göre serbest bırak */
    pthread_cond_destroy(&buf->not_empty_cv);
    pthread_cond_destroy(&buf->not_full_cv);
    pthread_mutex_destroy(&buf->cond_mtx);
    sync_lock_destroy(&buf->lock);

    free(buf->items);
    buf->items    = NULL;
    buf->capacity = 0;
    buf->head     = 0;
    buf->tail     = 0;
    buf->count    = 0;
    buf->shutdown = true;
}

/* ============================================================================
 * Bloklayıcı Ekleme (Push) ve Çıkarma (Pop) İşlemleri
 * ============================================================================ */

OsStatus buffer_push(BoundedBuffer *buf,
                     int item,
                     int thread_id,
                     const char *thread_name) {
    OS_CHECK_NULL(buf);
    if (buf->items == NULL) {
        return OS_ERR_INVALID_ARG;
    }

    const char *tname = safe_thread_name(thread_name);

    for (;;) {
        /* 1. İzlenebilir tampon kilidini (örn: R_A) al */
        OsStatus st = sync_lock_acquire(&buf->lock, thread_id, tname);
        if (st != OS_OK) {
            /* OS_ERR_SHUTDOWN veya OS_ERR_ABORTED durumunda güvenle çık */
            return st;
        }

        /* 2. Kritik bölge iç durum kilidini al (kilit sırası: buf->lock -> cond_mtx) */
        pthread_mutex_lock(&buf->cond_mtx);

        if (buf->shutdown) {
            pthread_mutex_unlock(&buf->cond_mtx);
            sync_lock_release(&buf->lock, thread_id, tname);
            return OS_ERR_SHUTDOWN;
        }

        /* 3a. Tamponda boş yer varsa öğeyi dairesel kuyruğun sonuna (tail) ekle */
        if (buf->count < buf->capacity) {
            buf->items[buf->tail] = item;
            buf->tail = (buf->tail + 1) % buf->capacity;
            buf->count++;

            int cur_count = buf->count;
            int cap       = buf->capacity;

            /* Boş tamponda bekleyen bir tüketici varsa uyandır */
            pthread_cond_signal(&buf->not_empty_cv);
            pthread_mutex_unlock(&buf->cond_mtx);

            /* İzlenebilir kaynak kilidini serbest bırak */
            sync_lock_release(&buf->lock, thread_id, tname);

            /* Loglama ve üretim metriğini kilitler dışındayken kaydet */
            logger_log_produce(tname, buf->name, item, cur_count, cap);
            if (buf->metrics != NULL) {
                metrics_record_produce(buf->metrics, thread_id);
            }
            return OS_OK;
        }

        /*
         * 3b. Tampon DOLU: Üretici yer açılana kadar bloke olmalıdır.
         *
         * ÖNEMLİ: buf->cond_mtx hâlâ tutulurken buf->lock serbest bırakılır.
         * Böylece tüketiciler buf->lock'u alıp veri çekmeye hazırlanabilir,
         * ancak bu üretici pthread_cond_wait()'e atomik olarak girmeden önce
         * buf->cond_mtx'i alıp erken sinyal (lost wakeup) gönderemez.
         */
        sync_lock_release(&buf->lock, thread_id, tname);

        double block_start = get_monotonic_ms();
        if (buf->deadlock_detector != NULL) {
            deadlock_on_buffer_block(buf->deadlock_detector,
                                     thread_id,
                                     buf->id,
                                     true /* dolu tampon beklemesi */);
        }

        /* Sahte uyanmalara (spurious wakeup) karşı while döngüsü ile bekle */
        while (buf->count >= buf->capacity && !buf->shutdown) {
            pthread_cond_wait(&buf->not_full_cv, &buf->cond_mtx);
        }

        bool is_shut = buf->shutdown;
        pthread_mutex_unlock(&buf->cond_mtx);

        /* Bloke süresini hesapla ve izleyici/metrik modüllerine bildir */
        double block_ms = get_elapsed_ms(block_start);
        if (buf->deadlock_detector != NULL) {
            deadlock_on_buffer_unblock(buf->deadlock_detector, thread_id);
        }
        if (buf->metrics != NULL) {
            metrics_record_buffer_block(buf->metrics, thread_id, block_ms);
        }

        if (is_shut) {
            return OS_ERR_SHUTDOWN;
        }
        /* Yer açıldı: döngü başına dönüp buf->lock'u yeniden alarak eklemeyi dene */
    }
}

OsStatus buffer_pop(BoundedBuffer *buf,
                    int *out_item,
                    int thread_id,
                    const char *thread_name) {
    OS_CHECK_NULL(buf);
    OS_CHECK_NULL(out_item);
    if (buf->items == NULL) {
        return OS_ERR_INVALID_ARG;
    }

    const char *tname = safe_thread_name(thread_name);

    for (;;) {
        /* 1. İzlenebilir tampon kilidini (örn: R_A) al */
        OsStatus st = sync_lock_acquire(&buf->lock, thread_id, tname);
        if (st != OS_OK) {
            return st;
        }

        /* 2. Kritik bölge iç durum kilidini al */
        pthread_mutex_lock(&buf->cond_mtx);

        if (buf->shutdown) {
            pthread_mutex_unlock(&buf->cond_mtx);
            sync_lock_release(&buf->lock, thread_id, tname);
            return OS_ERR_SHUTDOWN;
        }

        /* 3a. Tamponda veri varsa baş (head) konumundan oku ve sil */
        if (buf->count > 0) {
            int item = buf->items[buf->head];
            buf->items[buf->head] = 0; /* Alınan veriyi paylaşılan tampondan sil */
            buf->head = (buf->head + 1) % buf->capacity;
            buf->count--;

            int cur_count = buf->count;
            int cap       = buf->capacity;

            /* Dolu tamponda bekleyen bir üretici varsa uyandır */
            pthread_cond_signal(&buf->not_full_cv);
            pthread_mutex_unlock(&buf->cond_mtx);

            /* İzlenebilir kaynak kilidini serbest bırak */
            sync_lock_release(&buf->lock, thread_id, tname);

            *out_item = item;

            /* Loglama ve tüketim metriğini kilitler dışındayken kaydet */
            logger_log_consume(tname, buf->name, item, cur_count, cap);
            if (buf->metrics != NULL) {
                metrics_record_consume(buf->metrics, thread_id);
            }
            return OS_OK;
        }

        /*
         * 3b. Tampon BOŞ: Tüketici veri gelene kadar bloke olmalıdır.
         * Kayıp uyandırmayı önlemek için cond_mtx eldeyken buf->lock bırakılır.
         */
        sync_lock_release(&buf->lock, thread_id, tname);

        double block_start = get_monotonic_ms();
        if (buf->deadlock_detector != NULL) {
            deadlock_on_buffer_block(buf->deadlock_detector,
                                     thread_id,
                                     buf->id,
                                     false /* boş tampon beklemesi */);
        }

        while (buf->count <= 0 && !buf->shutdown) {
            pthread_cond_wait(&buf->not_empty_cv, &buf->cond_mtx);
        }

        bool is_shut = buf->shutdown;
        pthread_mutex_unlock(&buf->cond_mtx);

        /* Bloke süresini hesapla ve izleyici/metrik modüllerine bildir */
        double block_ms = get_elapsed_ms(block_start);
        if (buf->deadlock_detector != NULL) {
            deadlock_on_buffer_unblock(buf->deadlock_detector, thread_id);
        }
        if (buf->metrics != NULL) {
            metrics_record_buffer_block(buf->metrics, thread_id, block_ms);
        }

        if (is_shut) {
            return OS_ERR_SHUTDOWN;
        }
        /* Veri geldi: döngü başına dönüp buf->lock'u yeniden alarak okumayı dene */
    }
}

/* ============================================================================
 * Dolu / Boş / Sayım Sorguları ve Zarif Kapanış
 * ============================================================================ */

bool buffer_is_full(BoundedBuffer *buf) {
    if (buf == NULL || buf->items == NULL) {
        return false;
    }
    pthread_mutex_lock(&buf->cond_mtx);
    bool full = (buf->count >= buf->capacity);
    pthread_mutex_unlock(&buf->cond_mtx);
    return full;
}

bool buffer_is_empty(BoundedBuffer *buf) {
    if (buf == NULL || buf->items == NULL) {
        return true;
    }
    pthread_mutex_lock(&buf->cond_mtx);
    bool empty = (buf->count == 0);
    pthread_mutex_unlock(&buf->cond_mtx);
    return empty;
}

int buffer_count(BoundedBuffer *buf) {
    if (buf == NULL || buf->items == NULL) {
        return 0;
    }
    pthread_mutex_lock(&buf->cond_mtx);
    int cnt = buf->count;
    pthread_mutex_unlock(&buf->cond_mtx);
    return cnt;
}

void buffer_shutdown(BoundedBuffer *buf) {
    if (buf == NULL || buf->items == NULL) {
        return;
    }

    /* 1. Koşul değişkenlerinde uyuyan tüm üretici ve tüketicileri uyandır */
    pthread_mutex_lock(&buf->cond_mtx);
    buf->shutdown = true;
    pthread_cond_broadcast(&buf->not_full_cv);
    pthread_cond_broadcast(&buf->not_empty_cv);
    pthread_mutex_unlock(&buf->cond_mtx);

    /* 2. SyncLock üzerinde bekleyen tüm iş parçacıklarını uyandır */
    sync_lock_signal_shutdown(&buf->lock);
}

/* ============================================================================
 * Deney 3 (Yapay Zıt Kilit Sırası) İçin Açık Kilit Yardımcıları
 * ============================================================================ */

OsStatus buffer_acquire_lock(BoundedBuffer *buf,
                             int thread_id,
                             const char *thread_name) {
    OS_CHECK_NULL(buf);
    if (buf->items == NULL) {
        return OS_ERR_INVALID_ARG;
    }
    return sync_lock_acquire(&buf->lock, thread_id, safe_thread_name(thread_name));
}

OsStatus buffer_release_lock(BoundedBuffer *buf,
                             int thread_id,
                             const char *thread_name) {
    OS_CHECK_NULL(buf);
    if (buf->items == NULL) {
        return OS_ERR_INVALID_ARG;
    }
    return sync_lock_release(&buf->lock, thread_id, safe_thread_name(thread_name));
}

OsStatus buffer_try_push_locked(BoundedBuffer *buf,
                                int item,
                                int thread_id,
                                const char *thread_name) {
    OS_CHECK_NULL(buf);
    if (buf->items == NULL) {
        return OS_ERR_INVALID_ARG;
    }

    const char *tname = safe_thread_name(thread_name);

    pthread_mutex_lock(&buf->cond_mtx);
    if (buf->shutdown) {
        pthread_mutex_unlock(&buf->cond_mtx);
        return OS_ERR_SHUTDOWN;
    }
    if (buf->count >= buf->capacity) {
        pthread_mutex_unlock(&buf->cond_mtx);
        return OS_ERR_BUSY;
    }

    buf->items[buf->tail] = item;
    buf->tail = (buf->tail + 1) % buf->capacity;
    buf->count++;

    int cur_count = buf->count;
    int cap       = buf->capacity;

    pthread_cond_signal(&buf->not_empty_cv);
    pthread_mutex_unlock(&buf->cond_mtx);

    logger_log_produce(tname, buf->name, item, cur_count, cap);
    if (buf->metrics != NULL) {
        metrics_record_produce(buf->metrics, thread_id);
    }
    return OS_OK;
}

OsStatus buffer_try_pop_locked(BoundedBuffer *buf,
                               int *out_item,
                               int thread_id,
                               const char *thread_name) {
    OS_CHECK_NULL(buf);
    OS_CHECK_NULL(out_item);
    if (buf->items == NULL) {
        return OS_ERR_INVALID_ARG;
    }

    const char *tname = safe_thread_name(thread_name);

    pthread_mutex_lock(&buf->cond_mtx);
    if (buf->shutdown) {
        pthread_mutex_unlock(&buf->cond_mtx);
        return OS_ERR_SHUTDOWN;
    }
    if (buf->count <= 0) {
        pthread_mutex_unlock(&buf->cond_mtx);
        return OS_ERR_BUSY;
    }

    int item = buf->items[buf->head];
    buf->items[buf->head] = 0; /* Tüketilen veriyi tampondan sil */
    buf->head = (buf->head + 1) % buf->capacity;
    buf->count--;

    int cur_count = buf->count;
    int cap       = buf->capacity;

    pthread_cond_signal(&buf->not_full_cv);
    pthread_mutex_unlock(&buf->cond_mtx);

    *out_item = item;

    logger_log_consume(tname, buf->name, item, cur_count, cap);
    if (buf->metrics != NULL) {
        metrics_record_consume(buf->metrics, thread_id);
    }
    return OS_OK;
}
