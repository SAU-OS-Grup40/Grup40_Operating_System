/**
 * @file logger.h
 * @brief İş parçacığı güvenli (thread-safe) zaman damgalı loglama arayüz sözleşmesi.
 *
 * Sorumlu Gerçekleme: Kişi 3 (Adım 6 — src/logger.c)
 *
 * PDF Bölüm 2.b gereğince loglanması zorunlu 4 olay türü:
 *  1. Üreticilerin öğe üretmesi       (LOG_URETIM)
 *  2. Tüketicilerin öğe tüketmesi     (LOG_TUKETIM)
 *  3. Senkronizasyon kilit olayları   (LOG_SENKRON)
 *  4. Kilitlenmeler (deadlock)        (LOG_KILITLENME)
 */

#ifndef OS_LOGGER_H
#define OS_LOGGER_H

#include "common/utils.h"

/**
 * @enum LogCategory
 * @brief Log kayıtlarının sınıflandırıldığı olay kategorileri.
 */
typedef enum {
    LOG_URETIM     = 0, /**< Üretici öğe üretimi ([URETIM]) */
    LOG_TUKETIM    = 1, /**< Tüketici öğe tüketimi ([TUKETIM]) */
    LOG_SENKRON    = 2, /**< Kilit alma/bırakma senkronizasyon olayı ([SENKRON]) */
    LOG_KILITLENME = 3, /**< Deadlock tespiti veya kurtarma olayı ([KILITLENME]) */
    LOG_BILGI      = 4, /**< Genel sistem başlangıç/bitiş bilgisi ([BILGI]) */
    LOG_HATA       = 5  /**< Hata ve uyarı mesajları ([HATA]) */
} LogCategory;

/**
 * @struct LoggerOptions
 * @brief Loglama sisteminin çalışma seçenekleri.
 */
typedef struct {
    const char *log_file_path;       /**< Logların yazılacağı dosya yolu (NULL ise dosyaya yazılmaz) */
    bool        console_enabled;     /**< Konsola (stdout) log yazılıp yazılmayacağı */
    bool        log_sync_to_console; /**< Yüksek yükte konsol yoğunluğunu azaltmak için senkron log filtresi */
    bool        log_ops_to_console;  /**< Üretim/tüketim satırlarının konsola yazılıp yazılmayacağı */
    double      start_time_ms;       /**< Göreli zaman damgası [00.000s] için başlangıç anı */
} LoggerOptions;

/**
 * @brief Küresel thread-safe loglama alt sistemini başlatır.
 *
 * @param opts Loglama seçenekleri (NULL verilirse yalnızca konsol varsayılanı kullanılır).
 * @return OS_OK veya dosya/mutex hatası durumunda hata kodu.
 */
OsStatus logger_init(const LoggerOptions *opts);

/**
 * @brief Loglama alt sistemini temizler, açık log dosyasını kapatır ve mutex'i serbest bırakır.
 */
void logger_destroy(void);

/**
 * @brief Belirtilen kategoride biçimlendirilmiş (printf benzeri) zaman damgalı log kaydı yazar.
 *
 * @param category Olay kategorisi.
 * @param fmt      Biçim dizgesi.
 */
void logger_log(LogCategory category, const char *fmt, ...);

/**
 * @brief Üretici öğe üretim olayını standart biçimde loglar.
 *
 * @param thread_name Üretici kimliği (örn: "P1").
 * @param buf_name    Hedef tampon adı (örn: "A").
 * @param item        Üretilen tamsayı değer.
 * @param cur_count   Ekleme sonrası tampondaki öğe sayısı.
 * @param capacity    Tamponun maksimum kapasitesi.
 */
void logger_log_produce(const char *thread_name,
                        const char *buf_name,
                        int item,
                        int cur_count,
                        int capacity);

/**
 * @brief Tüketici öğe tüketim olayını standart biçimde loglar.
 *
 * @param thread_name Tüketici kimliği (örn: "C1").
 * @param buf_name    Kaynak tampon adı (örn: "A").
 * @param item        Tüketilen tamsayı değer.
 * @param cur_count   Çıkarma sonrası tampondaki öğe sayısı.
 * @param capacity    Tamponun maksimum kapasitesi.
 */
void logger_log_consume(const char *thread_name,
                        const char *buf_name,
                        int item,
                        int cur_count,
                        int capacity);

/**
 * @brief Bir iş parçacığının kilit almasını loglar.
 * Örnek çıktı: "Is parcacigi P1, R_A kilidini aldi"
 *
 * @param thread_name İş parçacığı adı.
 * @param lock_name   Kilit kaynağı adı (örn: "R_A").
 */
void logger_log_lock_acquired(const char *thread_name, const char *lock_name);

/**
 * @brief Bir iş parçacığının kilidi bırakmasını loglar.
 * Örnek çıktı: "Is parcacigi P1, R_A kilidini birakti"
 *
 * @param thread_name İş parçacığı adı.
 * @param lock_name   Kilit kaynağı adı (örn: "R_A").
 */
void logger_log_lock_released(const char *thread_name, const char *lock_name);

/**
 * @brief Tespit edilen kilitlenme (deadlock) durumunu tüm ayrıntılarıyla loglar.
 *
 * @param cycle_desc       Döngüsel bekleme zinciri (örn: "C1 -> R_B -> C3 -> R_A -> C1").
 * @param blocked_threads  Bloke olmuş iş parçacıklarının listesi.
 * @param contention_count Kaydedilen toplam kaynak çekişmesi sayısı.
 */
void logger_log_deadlock(const char *cycle_desc,
                         const char *blocked_threads,
                         unsigned long contention_count);

#endif /* OS_LOGGER_H */
