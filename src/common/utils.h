/**
 * @file utils.h
 * @brief İşletim Sistemleri Projesi ortak sabitler, veri tipleri ve taşınabilir yardımcı fonksiyonlar.
 *
 * Bu başlık dosyası tüm modüllerin (Kişi 1, Kişi 2, Kişi 3) ortaklaşa kullandığı:
 *  - Sabit sınırları (maksimum tampon, iş parçacığı, kaynak sayısı),
 *  - Standart hata/durum kodlarını,
 *  - Linux (POSIX) ve Windows (MinGW-w64) çift uyumlu zamanlama ve CPU ölçüm
 *    fonksiyonlarını,
 *  - Güvenli bellek ve metin işleme yardımcılarını tanımlar.
 */

#ifndef OS_COMMON_UTILS_H
#define OS_COMMON_UTILS_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>

/* ============================================================================
 * 1. Sistem Sınırları ve Sabitler
 * ============================================================================ */

/** Sistemde aynı anda tanımlanabilecek en fazla paylaşılan tampon sayısı */
#define MAX_BUFFERS     16

/** Sistemde aynı anda çalışabilecek en fazla üretici/tüketici iş parçacığı sayısı */
#define MAX_THREADS     64

/** Kilitlenme grafiğinde (RAG/WFG) izlenebilecek en fazla kaynak düğümü sayısı */
#define MAX_RESOURCES   64

/** Tampon, iş parçacığı ve kaynak adları için maksimum karakter uzunluğu */
#define MAX_NAME_LEN    32

/** Yapılandırma satırları ve log mesajları için maksimum tampon uzunluğu */
#define MAX_LINE_LEN    512

/** Dosya yolları için maksimum uzunluk */
#define MAX_PATH_LEN    256

/** Proje PDF'i gereği yapılandırmada bulunması gereken en az iş parçacığı sayısı */
#define MIN_REQUIRED_THREADS 3

/* ============================================================================
 * 2. Standart Dönüş / Durum Kodları
 * ============================================================================ */

/**
 * @enum OsStatus
 * @brief Tüm modüller arasında ortak kullanılan işlem sonuç kodları.
 */
typedef enum {
    OS_OK              =  0, /**< İşlem başarıyla tamamlandı */
    OS_ERR_INVALID_ARG = -1, /**< Geçersiz fonksiyon parametresi (NULL veya aralık dışı) */
    OS_ERR_MEMORY      = -2, /**< Bellek ayırma (malloc/calloc) hatası */
    OS_ERR_IO          = -3, /**< Dosya açma, okuma veya yazma hatası */
    OS_ERR_CONFIG      = -4, /**< Yapılandırma dosyası sözdizimi veya kural hatası */
    OS_ERR_SYNC        = -5, /**< Mutex/koşul değişkeni/semafor senkronizasyon hatası */
    OS_ERR_LIMIT       = -6, /**< Tanımlı maksimum kapasite (tampon/thread/kaynak) aşıldı */
    OS_ERR_NOT_FOUND   = -7, /**< Aranan tampon, iş parçacığı veya kaynak bulunamadı */
    OS_ERR_SHUTDOWN    = -8, /**< Simülasyon süresi dolduğu için işlem zarifçe durduruldu */
    OS_ERR_ABORTED     = -9, /**< Kilitlenme kurtarma (victim backoff) nedeniyle bekleme iptal edildi */
    OS_ERR_BUSY        = -10 /**< Kaynak şu anda başka bir iş parçacığı tarafından tutuluyor */
} OsStatus;

/**
 * @enum ThreadRole
 * @brief Yapılandırma dosyasından okunan iş parçacığı türleri.
 */
typedef enum {
    THREAD_ROLE_PRODUCER = 0, /**< Yalnızca üretim yapar (örn: P1>A) */
    THREAD_ROLE_CONSUMER = 1, /**< Yalnızca tüketim yapar (örn: A>C1) */
    THREAD_ROLE_CHAINED  = 2  /**< Bir tampondan tüketip başka tampona üretir (örn: B>C3>A) */
} ThreadRole;

/* ============================================================================
 * 3. Hata Kontrol Makroları
 * ============================================================================ */

/** İşaretçinin NULL olup olmadığını kontrol eder ve hata koduyla döner */
#define OS_CHECK_NULL(ptr) \
    do { \
        if ((ptr) == NULL) { \
            fprintf(stderr, "[HATA] %s:%d -> NULL isaretci hatasi: %s\n", \
                    __FILE__, __LINE__, #ptr); \
            return OS_ERR_INVALID_ARG; \
        } \
    } while (0)

/** POSIX pthread çağrısının dönüş değerini kontrol eder */
#define OS_CHECK_PTHREAD(rc, msg) \
    do { \
        int _os_rc = (rc); \
        if (_os_rc != 0) { \
            fprintf(stderr, "[HATA] %s:%d -> %s (hata kodu: %d)\n", \
                    __FILE__, __LINE__, (msg), _os_rc); \
            return OS_ERR_SYNC; \
        } \
    } while (0)

/* ============================================================================
 * 4. Taşınabilir Zamanlama ve CPU Ölçüm Fonksiyonları (Linux + Windows)
 * ============================================================================ */

/**
 * @brief İş parçacığını belirtilen milisaniye süresi kadar uyutur.
 *
 * Linux ortamında POSIX nanosleep(), Windows (MinGW-w64) ortamında Win32 Sleep()
 * çağrısını kullanır. Proje yönergesindeki sleep() zamanlama gereksinimini
 * milisaniye hassasiyetinde karşılar.
 *
 * @param ms Uyuma süresi (milisaniye cinsinden). 0 ise beklemeden döner.
 */
void sleep_ms(unsigned int ms);

/**
 * @brief İş parçacığını belirtilen saniye süresi kadar uyutur.
 *
 * Linux ortamında POSIX sleep(), Windows ortamında Sleep(sec * 1000) kullanır.
 * Ana simülasyon süresi (t:20, t:60) için uygundur.
 *
 * @param seconds Uyuma süresi (saniye cinsinden).
 */
void sleep_sec(unsigned int seconds);

/**
 * @brief Yüksek çözünürlüklü monotonik saatten milisaniye cinsinden zaman döner.
 *
 * Bekleme süreleri, bloke olma süreleri ve zaman damgaları için kullanılır.
 * Sistem saati değişikliklerinden etkilenmez.
 *
 * @return Monotonik zaman değeri (milisaniye, double).
 */
double get_monotonic_ms(void);

/**
 * @brief Başlangıç zamanından bu yana geçen süreyi milisaniye cinsinden hesaplar.
 *
 * @param start_ms Daha önce get_monotonic_ms() ile alınmış başlangıç zamanı.
 * @return Geçen süre (milisaniye). Negatif değer oluşursa 0.0 döner.
 */
double get_elapsed_ms(double start_ms);

/**
 * @brief Sürecin (process) tükettiği toplam CPU süresini (kullanıcı + sistem) döner.
 *
 * Linux ortamında getrusage(RUSAGE_SELF), Windows ortamında GetProcessTimes()
 * kullanarak performans analizindeki CPU kullanımı metriğini hesaplamaya olanak tanır.
 *
 * @return Toplam CPU süresi (milisaniye). Hata durumunda 0.0 döner.
 */
double get_cpu_time_ms(void);

/* ============================================================================
 * 5. Güvenli Bellek, Metin ve Durum Yardımcıları
 * ============================================================================ */

/**
 * @brief Hata kontrollü bellek ayırma fonksiyonu (calloc sarmalayıcısı).
 *
 * Ayrılan alanı sıfırlar; yetersiz bellek durumunda standart hata çıktısına
 * Türkçe mesaj yazar ve NULL döner.
 *
 * @param count Eleman sayısı.
 * @param size  Her elemanın bayt cinsinden boyutu.
 * @return Ayrılan bellek işaretçisi veya hata durumunda NULL.
 */
void *safe_calloc(size_t count, size_t size);

/**
 * @brief Metnin başındaki ve sonundaki boşluk/yeni satır karakterlerini temizler.
 *
 * Windows (\r\n) ve Linux (\n) satır sonlarını yerinde (in-place) temizler.
 *
 * @param str Temizlenecek null-sonlandırmalı karakter dizisi.
 * @return Temizlenmiş metnin başlangıç işaretçisi (NULL verilirse NULL).
 */
char *str_trim(char *str);

/**
 * @brief Taşma güvenliği sağlayan metin kopyalama fonksiyonu.
 *
 * Hedef tamponu her zaman '\0' ile sonlandırır.
 *
 * @param dst      Hedef tampon.
 * @param dst_size Hedef tamponun bayt cinsinden boyutu.
 * @param src      Kaynak metin.
 */
void str_copy_safe(char *dst, size_t dst_size, const char *src);

/**
 * @brief OsStatus hata kodunu okunabilir Türkçe açıklamaya çevirir.
 *
 * @param status Dönüştürülecek durum kodu.
 * @return Sabit Türkçe durum açıklaması.
 */
const char *os_status_str(OsStatus status);

/**
 * @brief ThreadRole değerini okunabilir Türkçe metne çevirir.
 *
 * @param role İş parçacığı rolü.
 * @return Sabit Türkçe rol adı ("Uretici", "Tuketici", "Zincirli").
 */
const char *thread_role_str(ThreadRole role);

#endif /* OS_COMMON_UTILS_H */
