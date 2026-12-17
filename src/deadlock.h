/**
 * @file deadlock.h
 * @brief Kilitlenme (Deadlock) tespiti, RAG/WFG grafiği ve kaynak izleme arayüz sözleşmesi.
 *
 * Sorumlu Gerçekleme: Kişi 2 (Adım 5 — src/deadlock.c)
 *
 * PDF Bölüm 1.d gereğince bu modül:
 *  - Kaynak Tahsis Grafiği (Resource Allocation Graph — RAG) ve
 *    Bekleme Grafiği (Wait-For Graph — WFG) yapılarını yönetir,
 *  - DFS algoritması ile döngüsel beklemeyi (circular wait) tespit eder,
 *  - Bloke olmuş iş parçacıklarını ve kaynak çekişmesini (resource contention) izler,
 *  - Deney 3 için isteğe bağlı kurban geri çekilme (victim backoff) mekanizması sunar.
 */

#ifndef OS_DEADLOCK_H
#define OS_DEADLOCK_H

#include "common/utils.h"
#include <pthread.h>

/* Döngüsel #include önlemek için ileri bildirimler */
struct SyncLock;
struct MetricsCollector;

/**
 * @enum ResourceKind
 * @brief İzlenen kaynak düğümünün türü.
 */
typedef enum {
    RES_KIND_LOCK   = 0, /**< Karşılıklı dışlama kilidi (örn: R_A, R_B) */
    RES_KIND_BUFFER = 1  /**< Paylaşılan tampon doluluk/boşluk bekleme kaynağı */
} ResourceKind;

/**
 * @enum ThreadWaitStatus
 * @brief İş parçacığının kilitlenme izleyicisindeki anlık bekleme durumu.
 */
typedef enum {
    TSTATE_RUNNING           = 0, /**< Çalışıyor veya uyuyor (bloke değil) */
    TSTATE_WAIT_LOCK         = 1, /**< Bir kilit kaynağının serbest kalmasını bekliyor */
    TSTATE_WAIT_BUFFER_FULL  = 2, /**< Dolu tampondan yer açılmasını bekliyor */
    TSTATE_WAIT_BUFFER_EMPTY = 3  /**< Boş tampona veri gelmesini bekliyor */
} ThreadWaitStatus;

/**
 * @struct TrackedThread
 * @brief RAG/WFG grafiğindeki bir iş parçacığı düğümü.
 */
typedef struct {
    int              id;                  /**< İş parçacığı indeksi */
    char             name[MAX_NAME_LEN];  /**< İş parçacığı kimliği (örn: "C1") */
    ThreadRole       role;                /**< Rol (Üretici / Tüketici / Zincirli) */
    ThreadWaitStatus state;               /**< Güncel çalışma/bloke durumu */
    int              waiting_resource_id; /**< Beklediği kilit kaynağı indeksi (yoksa -1) */
    int              waiting_buffer_id;   /**< Bloke olduğu tampon indeksi (yoksa -1) */
    int              in_buffer_id;        /**< Girdi tampon indeksi (yoksa -1) */
    int              out_buffer_id;       /**< Çıktı tampon indeksi (yoksa -1) */
    double           block_start_ms;      /**< Bloke olmaya başladığı an (ms) */
    bool             is_victim;           /**< Kurtarma için geri çekilmesi istenen kurban bayrağı */
} TrackedThread;

/**
 * @struct TrackedResource
 * @brief RAG grafiğindeki bir kaynak düğümü ve sahiplik bilgisi.
 */
typedef struct {
    int              id;                 /**< Kaynak indeksi */
    char             name[MAX_NAME_LEN]; /**< Kaynak adı (örn: "R_A") */
    ResourceKind     kind;               /**< Kilit veya tampon türü */
    int              owner_thread_id;    /**< Kilidi tutan iş parçacığı indeksi (boşsa -1) */
    struct SyncLock *lock_ref;           /**< Kurtarma sırasında bekleyenleri uyandırmak için kilit adresi */
    unsigned long    contention_count;   /**< Toplam çekişme olay sayısı */
    unsigned int     current_waiters;    /**< Bu kaynakta anlık bekleyen iş parçacığı sayısı */
} TrackedResource;

/**
 * @struct DeadlockReport
 * @brief Bir tarama sonucunda elde edilen kilitlenme analiz raporu.
 */
typedef struct {
    bool          detected;                          /**< Döngüsel bekleme tespit edildiyse true */
    int           cycle_thread_ids[MAX_THREADS];     /**< Döngüye giren iş parçacığı indeksleri */
    int           cycle_length;                      /**< Döngüdeki iş parçacığı sayısı */
    char          cycle_description[MAX_LINE_LEN];   /**< Okunabilir döngü zinciri (C1 -> R_B -> C3 -> R_A -> C1) */
    char          blocked_threads_desc[MAX_LINE_LEN];/**< O an bloke olan tüm iş parçacıklarının özeti */
    int           victim_thread_id;                  /**< Kurtarma etkinse seçilen kurban iş parçacığı (-1: yok) */
    unsigned long total_contention;                  /**< Sistem genelindeki toplam çekişme sayısı */
} DeadlockReport;

/**
 * @struct DeadlockDetector
 * @brief RAG/WFG tabanlı kilitlenme tespit ve izleme motoru.
 */
typedef struct DeadlockDetector {
    pthread_mutex_t          mtx;                     /**< Grafik yapısını koruyan iç mutex */
    pthread_t                monitor_thread;          /**< Arka plan tarama iş parçacığı */
    bool                     monitor_running;         /**< İzleyici iş parçacığının aktiflik durumu */
    bool                     stop_requested;          /**< İzleyiciyi durdurma sinyali */
    bool                     recover_enabled;         /**< Tespit sonrası kurban geri çekilme modu */
    unsigned int             scan_interval_ms;        /**< Periyodik DFS tarama aralığı (ms) */
    TrackedThread            threads[MAX_THREADS];    /**< Kayıtlı iş parçacığı düğümleri */
    int                      thread_count;            /**< Kayıtlı iş parçacığı sayısı */
    TrackedResource          resources[MAX_RESOURCES];/**< Kayıtlı kaynak düğümleri */
    int                      resource_count;          /**< Kayıtlı kaynak sayısı */
    unsigned long            total_deadlocks_detected;/**< Toplam tespit edilen kilitlenme sayısı */
    bool                     last_cycle_active;       /**< Aynı kilitlenmenin tekrar tekrar yazılmasını önler */
    struct MetricsCollector *metrics;                 /**< Metrik bildirimi için toplayıcı adresi */
    bool                     initialized;             /**< Modülün başlatılma durumu */
} DeadlockDetector;

/**
 * @brief Kilitlenme tespit modülünü başlatır.
 *
 * @param dd               DeadlockDetector yapısı.
 * @param mc               Kilitlenme sayacının aktarılacağı MetricsCollector (NULL olabilir).
 * @param recover_enabled  true ise kilitlenme tespitinde kurban iş parçacığı uyandırılarak döngü kırılır.
 * @param scan_interval_ms Arka plan tarama periyodu (ms; 0 verilirse varsayılan 50 ms kullanılır).
 */
OsStatus deadlock_init(DeadlockDetector *dd,
                       struct MetricsCollector *mc,
                       bool recover_enabled,
                       unsigned int scan_interval_ms);

/**
 * @brief İzleyiciyi durdurur (çalışıyorsa) ve dahili kaynakları serbest bırakır.
 */
void deadlock_destroy(DeadlockDetector *dd);

/**
 * @brief Bir iş parçacığını RAG/WFG grafiğine düğüm olarak kaydeder.
 */
OsStatus deadlock_register_thread(DeadlockDetector *dd,
                                  int thread_id,
                                  const char *name,
                                  ThreadRole role,
                                  int in_buf_id,
                                  int out_buf_id);

/**
 * @brief Bir kilit veya tampon kaynağını RAG grafiğine kaydeder.
 */
OsStatus deadlock_register_resource(DeadlockDetector *dd,
                                    int resource_id,
                                    const char *name,
                                    ResourceKind kind,
                                    struct SyncLock *lock_ref);

/* --- Senkronizasyon ve Tampon Olay Kancaları (Hooks) --- */

/** İş parçacığı bir kilidi almak için beklemeye girdiğinde (WAIT kenarı eklenir) */
void deadlock_on_lock_wait(DeadlockDetector *dd, int thread_id, int resource_id);

/** İş parçacığı kilidi başarıyla aldığında (WAIT kenarı kaldırılır, HOLD kenarı eklenir) */
void deadlock_on_lock_acquired(DeadlockDetector *dd, int thread_id, int resource_id);

/** İş parçacığı tuttuğu kilidi bıraktığında (HOLD kenarı kaldırılır) */
void deadlock_on_lock_released(DeadlockDetector *dd, int thread_id, int resource_id);

/** Kilit bekleme kurtarma veya kapanış nedeniyle iptal edildiğinde (WAIT kenarı kaldırılır) */
void deadlock_on_lock_wait_cancelled(DeadlockDetector *dd, int thread_id, int resource_id);

/** Bir kilit kaynağında çekişme (meşgul kilit) oluştuğunda sayacı artırır */
void deadlock_on_lock_contention(DeadlockDetector *dd, int resource_id);

/** İş parçacığı dolu/boş tampon nedeniyle bloke olduğunda kaydeder */
void deadlock_on_buffer_block(DeadlockDetector *dd,
                              int thread_id,
                              int buffer_id,
                              bool waiting_full);

/** İş parçacığı tampon blokesinden çıktığında kaydeder */
void deadlock_on_buffer_unblock(DeadlockDetector *dd, int thread_id);

/* --- Kurtarma (Victim) Yardımcıları --- */

/** Belirtilen iş parçacığının kurban olarak işaretlenip işaretlenmediğini döner */
bool deadlock_is_victim(DeadlockDetector *dd, int thread_id);

/** Kurban iş parçacığı geri çekildiğinde bayrağını temizler */
void deadlock_clear_victim(DeadlockDetector *dd, int thread_id);

/* --- Tespit ve Arka Plan İzleme --- */

/**
 * @brief Güncel RAG/WFG üzerinde DFS çalıştırarak kilitlenme olup olmadığını denetler.
 *
 * Hem kilit düzeyindeki döngüsel beklemeyi (Deney 3) hem tampon bağımlılığı
 * kaynaklı tümleşik kilitlenmeleri (Deney 5) analiz eder.
 */
OsStatus deadlock_check_now(DeadlockDetector *dd, DeadlockReport *report);

/** Arka planda periyodik tarama yapan izleme iş parçacığını başlatır */
OsStatus deadlock_start_monitor(DeadlockDetector *dd);

/** Arka plan izleme iş parçacığını güvenle durdurup bekler (pthread_join) */
void deadlock_stop_monitor(DeadlockDetector *dd);

#endif /* OS_DEADLOCK_H */
