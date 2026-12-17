/**
 * @file sync_wrapper.h
 * @brief İzlenebilir senkronizasyon kilidi (Traceable Monitor Lock) arayüz sözleşmesi.
 *
 * Sorumlu Gerçekleme: Kişi 2 (Adım 4 — src/sync_wrapper.c)
 *
 * Tasarım Yaklaşımı:
 *  Standart pthread_mutex_t + pthread_cond_t ikilisi ile monitör tabanlı bir
 *  kilit sarmalayıcısı sağlar. Bu tasarım sayesinde:
 *   1. Gerçek karşılıklı dışlama (mutual exclusion) ve uyku tabanlı bloklama sağlanır,
 *   2. Kilit alma/bırakma olayları otomatik olarak logger.h'ye bildirilir,
 *   3. WAIT/HOLD/RELEASE geçişleri deadlock.h (RAG/WFG) grafiğini anlık besler,
 *   4. Kilit bekleme süreleri ve çekişme (contention) metrikleri metrics.h'ye aktarılır,
 *   5. Kilitlenme kurtarma (--recover) veya süre bitimi (t:60) anında bekleyen iş
 *      parçacıkları POSIX kurallarını ihlal etmeden güvenle uyandırılır.
 */

#ifndef OS_SYNC_WRAPPER_H
#define OS_SYNC_WRAPPER_H

#include "common/utils.h"
#include <pthread.h>

/* İleri bildirimler */
struct DeadlockDetector;
struct MetricsCollector;

/**
 * @struct SyncLockStats
 * @brief Bir kilit kaynağının anlık kullanım ve çekişme istatistikleri.
 */
typedef struct {
    unsigned long acquire_count;    /**< Toplam başarılı kilit alma sayısı */
    unsigned long contention_count; /**< Kilidin meşgul bulunduğu (çekişme) sayısı */
    double        total_wait_ms;    /**< Toplam kilit bekleme süresi (ms) */
    unsigned int  current_waiters;  /**< Şu an kilit bekleyen iş parçacığı sayısı */
    unsigned int  peak_waiters;     /**< Aynı anda en fazla bekleyen iş parçacığı sayısı */
} SyncLockStats;

/**
 * @struct SyncLock
 * @brief İzlenebilir, kurtarılabilir ve istatistik toplayan kilit yapısı.
 */
typedef struct SyncLock {
    int                      resource_id;       /**< RAG ve metrik tablosundaki kaynak indeksi */
    char                     name[MAX_NAME_LEN];/**< Kilit adı (örn: "R_A", "R_B") */
    pthread_mutex_t          internal_mtx;      /**< Kilit durumunu koruyan dahili mutex */
    pthread_cond_t           available_cv;      /**< Kilit serbest kalınca / kapanışta uyandırma koşulu */
    bool                     is_locked;         /**< Kilidin şu an tutulup tutulmadığı */
    int                      owner_thread_id;   /**< Kilidi tutan iş parçacığı (serbestse -1) */
    bool                     shutdown;          /**< Simülasyon sonlandırılma bayrağı */
    unsigned long            acquire_count;     /**< Başarılı kilit alma sayacı */
    unsigned long            contention_count;  /**< Çekişme (bekleme) sayacı */
    double                   total_wait_ms;     /**< Toplam kilit bekleme süresi (ms) */
    unsigned int             current_waiters;   /**< Anlık bekleyen iş parçacığı sayısı */
    unsigned int             peak_waiters;      /**< En yüksek eşzamanlı bekleyen sayısı */
    struct DeadlockDetector *deadlock_detector; /**< Kilit olaylarının bildirileceği izleyici (NULL olabilir) */
    struct MetricsCollector *metrics;           /**< Bekleme/çekişme verilerinin gideceği toplayıcı (NULL olabilir) */
    bool                     initialized;       /**< Kilidin başlatılma durumu */
} SyncLock;

/**
 * @brief İzlenebilir kilit nesnesini başlatır ve isteğe bağlı olarak RAG/metrik sistemine bağlar.
 *
 * @param lock        Başlatılacak SyncLock işaretçisi.
 * @param resource_id Kaynak indeksi.
 * @param name        Kilit adı (örn: "R_A").
 * @param dd          DeadlockDetector işaretçisi (NULL olabilir).
 * @param mc          MetricsCollector işaretçisi (NULL olabilir).
 * @return OS_OK veya hata kodu.
 */
OsStatus sync_lock_init(SyncLock *lock,
                        int resource_id,
                        const char *name,
                        struct DeadlockDetector *dd,
                        struct MetricsCollector *mc);

/**
 * @brief Kilit nesnesinin dahili mutex ve koşul değişkenini serbest bırakır.
 */
void sync_lock_destroy(SyncLock *lock);

/**
 * @brief Kilidi bloklayarak alır; bekleme süresini, çekişmeyi ve RAG durumunu günceller.
 *
 * @param lock        Alınacak kilit.
 * @param thread_id   İsteyen iş parçacığının dahili indeksi.
 * @param thread_name İsteyen iş parçacığının adı (loglama için, örn: "P1").
 * @return
 *  - OS_OK           : Kilit başarıyla alındı.
 *  - OS_ERR_ABORTED  : İş parçacığı kilitlenme kurtarma kurbanı seçildi, kilit alınmadı.
 *  - OS_ERR_SHUTDOWN : Simülasyon süresi dolduğu için bekleme sonlandırıldı.
 */
OsStatus sync_lock_acquire(SyncLock *lock, int thread_id, const char *thread_name);

/**
 * @brief Kilidi beklemeden almayı dener (non-blocking trylock).
 *
 * @return Kilit boşsa OS_OK, meşgulse OS_ERR_BUSY, kapanıyorsa OS_ERR_SHUTDOWN.
 */
OsStatus sync_lock_try_acquire(SyncLock *lock, int thread_id, const char *thread_name);

/**
 * @brief Tutulan kilidi serbest bırakır, RAG'ı ve logu günceller, bekleyenleri uyandırır.
 *
 * @param lock        Bırakılacak kilit.
 * @param thread_id   Kilidi elinde tutan iş parçacığının indeksi.
 * @param thread_name Kilidi bırakan iş parçacığının adı.
 * @return OS_OK veya kilidin sahibi uyuşmazsa OS_ERR_SYNC.
 */
OsStatus sync_lock_release(SyncLock *lock, int thread_id, const char *thread_name);

/**
 * @brief Kilit üzerinde kapanış bayrağını açar ve tüm bekleyen iş parçacıklarını uyandırır.
 */
void sync_lock_signal_shutdown(SyncLock *lock);

/**
 * @brief Kilit üzerinde bekleyen tüm iş parçacıklarını uyandırır (deadlock kurtarma için).
 */
void sync_lock_wake_all(SyncLock *lock);

/**
 * @brief Kilidin anlık kullanım ve çekişme istatistiklerini thread-safe şekilde kopyalar.
 */
void sync_lock_get_stats(SyncLock *lock, SyncLockStats *out);

#endif /* OS_SYNC_WRAPPER_H */
