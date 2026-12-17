/**
 * @file metrics.h
 * @brief Performans ölçüm, analiz ve CSV dışa aktarım arayüz sözleşmesi.
 *
 * Sorumlu Gerçekleme: Kişi 3 (Adım 7 — src/metrics.c)
 *
 * PDF Bölüm 2.c gereğince ölçülen metrikler:
 *  - Verim (Throughput — öğe/sn)
 *  - Ortalama bekleme süreleri (ms)
 *  - CPU kullanımı (%)
 *  - İş parçacığı bloke olma süreleri (toplam, ortalama, maksimum, thread bazlı)
 *  - Kilitlenme sıklığı (toplam sayı ve kilitlenme/dakika)
 */

#ifndef OS_METRICS_H
#define OS_METRICS_H

#include "common/utils.h"
#include <pthread.h>

/**
 * @struct ThreadMetrics
 * @brief Tek bir iş parçacığı için biriktirilen çalışma ve bekleme metrikleri.
 */
typedef struct {
    int           thread_id;           /**< İş parçacığı indeksi */
    char          name[MAX_NAME_LEN];  /**< İş parçacığı kimliği (örn: "P1", "C3") */
    ThreadRole    role;                /**< İş parçacığı rolü */
    unsigned long produced_count;      /**< Üretilen toplam öğe sayısı */
    unsigned long consumed_count;      /**< Tüketilen toplam öğe sayısı */
    unsigned long lock_acquires;       /**< Başarılı kilit alma sayısı */
    unsigned long lock_wait_events;    /**< Kilit bekleme olay sayısı */
    double        total_lock_wait_ms;  /**< Kilit bekleyerek geçen toplam süre (ms) */
    unsigned long buffer_block_events; /**< Dolu/boş tampon nedeniyle bloke olma sayısı */
    double        total_buffer_block_ms; /**< Tamponda bloke kalarak geçen toplam süre (ms) */
    double        max_block_ms;        /**< Tek seferde gözlenen en uzun bloke süresi (ms) */
    unsigned long deadlock_recoveries; /**< Kilitlenme kurtarma nedeniyle geri çekilme sayısı */
} ThreadMetrics;

/**
 * @struct ResourceMetrics
 * @brief Tek bir kilit kaynağı (örn: R_A, R_B) için çekişme (contention) metrikleri.
 */
typedef struct {
    int           resource_id;         /**< Kaynak indeksi */
    char          name[MAX_NAME_LEN];  /**< Kaynak adı (örn: "R_A") */
    unsigned long total_acquires;      /**< Toplam kilit alınma sayısı */
    unsigned long contention_events;   /**< Kaynağın meşgul bulunduğu (çekişme) olay sayısı */
    double        total_wait_ms;       /**< Bu kaynak için beklenen toplam süre (ms) */
    unsigned int  peak_waiters;        /**< Aynı anda en fazla bekleyen iş parçacığı sayısı */
} ResourceMetrics;

/**
 * @struct SystemMetricsSnapshot
 * @brief Tüm deneyin sonunda hesaplanan özet performans göstergeleri.
 *
 * CSV dışa aktarım sütunları bu yapıya birebir karşılık gelir; böylece
 * Deney 1–5 sonuçları tek bir ortak formatta grafikleştirilebilir.
 */
typedef struct {
    double        elapsed_sec;             /**< Toplam simülasyon süresi (sn) */
    double        cpu_time_ms;             /**< Tüketilen kullanıcı + sistem CPU süresi (ms) */
    double        cpu_usage_percent;       /**< Ortalama CPU kullanım yüzdesi (%) */
    unsigned long total_produced;          /**< Toplam üretilen öğe sayısı */
    unsigned long total_consumed;          /**< Toplam tüketilen öğe sayısı */
    double        produce_throughput;      /**< Üretim verimi (öğe/sn) */
    double        consume_throughput;      /**< Tüketim verimi (öğe/sn) */
    double        total_throughput;        /**< Toplam işlem verimi (üretim+tüketim / sn) */
    double        avg_producer_wait_ms;    /**< Üretici başına ortalama bekleme süresi (ms) */
    double        avg_consumer_wait_ms;    /**< Tüketici başına ortalama bekleme süresi (ms) */
    double        avg_lock_wait_ms;        /**< Olay başına ortalama kilit bekleme süresi (ms) */
    double        total_thread_block_ms;   /**< Tüm iş parçacıklarının toplam bloke süresi (ms) */
    double        avg_thread_block_ms;     /**< İş parçacığı başına ortalama bloke süresi (ms) */
    double        max_thread_block_ms;     /**< Gözlenen en uzun tekil bloke süresi (ms) */
    unsigned long total_contention_events; /**< Toplam kaynak çekişmesi sayısı */
    unsigned long deadlock_count;          /**< Tespit edilen toplam kilitlenme sayısı */
    double        deadlocks_per_min;       /**< Dakika başına kilitlenme sıklığı */
} SystemMetricsSnapshot;

/**
 * @struct MetricsCollector
 * @brief Tüm iş parçacıklarından gelen metrikleri thread-safe biçimde toplayan yapı.
 */
typedef struct MetricsCollector {
    pthread_mutex_t mtx;                     /**< Metrik güncellemelerini koruyan mutex */
    double          start_time_ms;           /**< Ölçüm başlangıç monotonik zamanı */
    double          start_cpu_ms;            /**< Ölçüm başlangıç CPU zamanı */
    ThreadMetrics   threads[MAX_THREADS];    /**< İş parçacığı bazlı metrikler */
    int             thread_count;            /**< Kayıtlı iş parçacığı sayısı */
    ResourceMetrics resources[MAX_RESOURCES];/**< Kaynak bazlı çekişme metrikleri */
    int             resource_count;          /**< Kayıtlı kaynak sayısı */
    unsigned long   deadlock_count;          /**< Toplam tespit edilen deadlock sayısı */
    bool            initialized;             /**< Yapının başlatılıp başlatılmadığı */
} MetricsCollector;

/**
 * @brief Performans metrik toplayıcısını başlatır ve başlangıç zamanını kaydeder.
 */
OsStatus metrics_init(MetricsCollector *mc);

/**
 * @brief Metrik toplayıcısının mutex kaynağını serbest bırakır.
 */
void metrics_destroy(MetricsCollector *mc);

/**
 * @brief Bir iş parçacığını metrik tablosuna kaydeder.
 */
OsStatus metrics_register_thread(MetricsCollector *mc,
                                 int thread_id,
                                 const char *name,
                                 ThreadRole role);

/**
 * @brief Bir kilit kaynağını metrik tablosuna kaydeder.
 */
OsStatus metrics_register_resource(MetricsCollector *mc,
                                   int resource_id,
                                   const char *name);

/**
 * @brief İş parçacığının bir öğe ürettiğini kaydeder.
 */
void metrics_record_produce(MetricsCollector *mc, int thread_id);

/**
 * @brief İş parçacığının bir öğe tükettiğini kaydeder.
 */
void metrics_record_consume(MetricsCollector *mc, int thread_id);

/**
 * @brief Kilit alma bekleme süresini ve çekişme bilgisini kaydeder.
 */
void metrics_record_lock_wait(MetricsCollector *mc,
                              int thread_id,
                              int resource_id,
                              double wait_ms,
                              bool had_contention,
                              unsigned int current_waiters);

/**
 * @brief İş parçacığının dolu veya boş tamponda bloke kaldığı süreyi kaydeder.
 */
void metrics_record_buffer_block(MetricsCollector *mc,
                                 int thread_id,
                                 double block_ms);

/**
 * @brief Tespit edilen bir kilitlenme olayını kaydeder.
 */
void metrics_record_deadlock(MetricsCollector *mc);

/**
 * @brief Kilitlenme kurtarma nedeniyle geri çekilen iş parçacığını kaydeder.
 */
void metrics_record_recovery(MetricsCollector *mc, int thread_id);

/**
 * @brief Anlık toplam performans özetini hesaplar.
 */
OsStatus metrics_compute_snapshot(MetricsCollector *mc, SystemMetricsSnapshot *out);

/**
 * @brief Tüm deney metriklerini ve iş parçacığı dökümünü terminale tablo olarak basar.
 */
void metrics_print_summary(MetricsCollector *mc, const char *experiment_name);

/**
 * @brief Özet metrikleri grafik üretimi için standart sütunlarla CSV dosyasına yazar.
 *
 * Dosya yoksa başlık satırını oluşturur, varsa yeni deney satırını sona ekler.
 */
OsStatus metrics_export_csv(MetricsCollector *mc,
                            const char *csv_path,
                            const char *experiment_name);

#endif /* OS_METRICS_H */
