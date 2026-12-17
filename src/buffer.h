/**
 * @file buffer.h
 * @brief Paylaşılan sınırlı dairesel tampon (Bounded Circular Buffer) arayüz sözleşmesi.
 *
 * Sorumlu Gerçekleme: Kişi 1 (Adım 2 — src/buffer.c)
 *
 * PDF Bölüm 1.b ve 1.c gereğince:
 *  - Ekleme (push), çıkarma (pop) ve dolu/boş kontrollerini destekler,
 *  - SyncLock (karşılıklı dışlama) + koşul değişkenleri (not_full / not_empty)
 *    ile tam senkronizasyon doğruluğu sağlar,
 *  - Simülasyon sonlandırıldığında bekleyen tüm üretici ve tüketicileri
 *    buffer_shutdown() ile güvenle uyandırır,
 *  - Deney 3 (yapay kilitlenme) için açık kilit alma/bırakma yardımcılarını sunar.
 */

#ifndef OS_BUFFER_H
#define OS_BUFFER_H

#include "common/utils.h"
#include "sync_wrapper.h"
#include "deadlock.h"
#include "metrics.h"
#include <pthread.h>

/**
 * @struct BoundedBuffer
 * @brief Üretici ve tüketici iş parçacıkları arasında paylaşılan sınırlı dairesel tampon.
 */
typedef struct BoundedBuffer {
    int               id;                /**< Tampon indeksi (0..buffer_count-1) */
    char              name[MAX_NAME_LEN];/**< Tampon adı (örn: "A", "B") */
    int              *items;             /**< Dinamik olarak ayrılan dairesel tamsayı dizisi */
    int               capacity;          /**< Tamponun maksimum öğe kapasitesi */
    int               head;              /**< Okuma (tüketim) indeksi */
    int               tail;              /**< Yazma (üretim) indeksi */
    int               count;             /**< Tamponda mevcut öğe sayısı */

    SyncLock          lock;              /**< İzlenebilir kaynak kilidi (örn: "R_A", "R_B") */
    pthread_mutex_t   cond_mtx;          /**< Koşul değişkeni beklemesini yöneten dahili mutex */
    pthread_cond_t    not_full_cv;       /**< Tamponda boş yer açıldığında üreticileri uyandırır */
    pthread_cond_t    not_empty_cv;      /**< Tampona veri geldiğinde tüketicileri uyandırır */
    bool              shutdown;          /**< Tamponun kapatılma bayrağı */

    DeadlockDetector *deadlock_detector; /**< Tampon blokelerini bildirmek için izleyici */
    MetricsCollector *metrics;           /**< Bloke sürelerini kaydetmek için metrik toplayıcı */
} BoundedBuffer;

/**
 * @brief Sınırlı dairesel tamponu ve senkronizasyon nesnelerini oluşturur.
 *
 * @param buf              Başlatılacak tampon yapısı.
 * @param id               Tampon indeksi.
 * @param name             Tampon adı (örn: "A").
 * @param capacity         Maksimum öğe kapasitesi (> 0).
 * @param lock_resource_id Bu tamponun kilidine atanacak kaynak indeksi.
 * @param dd               DeadlockDetector işaretçisi (NULL olabilir).
 * @param mc               MetricsCollector işaretçisi (NULL olabilir).
 * @return OS_OK veya hata kodu.
 */
OsStatus buffer_create(BoundedBuffer *buf,
                       int id,
                       const char *name,
                       int capacity,
                       int lock_resource_id,
                       DeadlockDetector *dd,
                       MetricsCollector *mc);

/**
 * @brief Tampon belleğini ve tüm senkronizasyon kaynaklarını serbest bırakır.
 */
void buffer_destroy(BoundedBuffer *buf);

/**
 * @brief Tampona bir tamsayı öğe ekler; tampon doluysa yer açılana kadar bekler.
 *
 * @param buf         Hedef tampon.
 * @param item        Eklenecek tamsayı değer.
 * @param thread_id   Üretici iş parçacığı indeksi.
 * @param thread_name Üretici iş parçacığı adı (loglama için).
 * @return OS_OK, OS_ERR_SHUTDOWN veya OS_ERR_ABORTED.
 */
OsStatus buffer_push(BoundedBuffer *buf,
                     int item,
                     int thread_id,
                     const char *thread_name);

/**
 * @brief Tampondan bir tamsayı öğe çıkarır (siler); tampon boşsa veri gelene kadar bekler.
 *
 * @param buf         Kaynak tampon.
 * @param out_item    Çıkarılan tamsayının yazılacağı adres.
 * @param thread_id   Tüketici iş parçacığı indeksi.
 * @param thread_name Tüketici iş parçacığı adı (loglama için).
 * @return OS_OK, OS_ERR_SHUTDOWN veya OS_ERR_ABORTED.
 */
OsStatus buffer_pop(BoundedBuffer *buf,
                    int *out_item,
                    int thread_id,
                    const char *thread_name);

/** @brief Tamponun anlık olarak dolu olup olmadığını thread-safe şekilde döner. */
bool buffer_is_full(BoundedBuffer *buf);

/** @brief Tamponun anlık olarak boş olup olmadığını thread-safe şekilde döner. */
bool buffer_is_empty(BoundedBuffer *buf);

/** @brief Tampondaki güncel öğe sayısını thread-safe şekilde döner. */
int buffer_count(BoundedBuffer *buf);

/**
 * @brief Tamponda kapanış durumunu etkinleştirir ve tüm bekleyen üretici/tüketicileri uyandırır.
 */
void buffer_shutdown(BoundedBuffer *buf);

/* ============================================================================
 * Deney 3 (Yapay Zıt Kilit Sırası) İçin Açık Kilit Yardımcıları
 * ============================================================================ */

/** @brief Tamponun izlenebilir kilidini (R_A / R_B) doğrudan alır. */
OsStatus buffer_acquire_lock(BoundedBuffer *buf, int thread_id, const char *thread_name);

/** @brief Tamponun izlenebilir kilidini (R_A / R_B) doğrudan bırakır. */
OsStatus buffer_release_lock(BoundedBuffer *buf, int thread_id, const char *thread_name);

/**
 * @brief Kilit zaten eldeyken bloklamadan veri eklemeyi dener.
 * @return Eklendiyse OS_OK, tampon doluysa OS_ERR_BUSY.
 */
OsStatus buffer_try_push_locked(BoundedBuffer *buf,
                                int item,
                                int thread_id,
                                const char *thread_name);

/**
 * @brief Kilit zaten eldeyken bloklamadan veri çıkarmayı dener.
 * @return Çıkarıldıysa OS_OK, tampon boşsa OS_ERR_BUSY.
 */
OsStatus buffer_try_pop_locked(BoundedBuffer *buf,
                               int *out_item,
                               int thread_id,
                               const char *thread_name);

#endif /* OS_BUFFER_H */
