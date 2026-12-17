/**
 * @file config.h
 * @brief Yapılandırma dosyası ayrıştırıcısı (Configuration Parser) arayüz sözleşmesi.
 *
 * Sorumlu Gerçekleme: Kişi 3 (Adım 6 — src/config.c)
 *
 * Desteklenen yapılandırma sözdizimi (PDF Sayfa 3):
 *   - Tampon boyutu          : A[22]       // A tamponunun kapasitesi 22
 *   - Çalışma süresi (sn)    : t:20        // Simülasyon 20 saniye çalışır
 *   - Üretici bağlantısı     : P1>A        // P1 üreticisi A tamponuna üretir
 *   - Tüketici bağlantısı    : A>C1        // C1 tüketicisi A tamponundan tüketir
 *   - Zincirli tüketici      : B>C3>A      // C3, B'den tüketip A'ya üretir
 *   - İş parçacığı süresi    : P1:2 / C1:2 // Milisaniye cinsinden çalışma aralığı
 *   - Satır içi / tam yorum  : // yorum metni
 *   - İsteğe bağlı direktif  : deadlock_mode:on / recover:on (Deney 3 kolaylığı için)
 */

#ifndef OS_CONFIG_H
#define OS_CONFIG_H

#include "common/utils.h"

/**
 * @struct BufferConfig
 * @brief Yapılandırmada tanımlanan tek bir paylaşılan tamponun bilgisi.
 */
typedef struct {
    char name[MAX_NAME_LEN]; /**< Tampon adı (örn: "A", "B") */
    int  capacity;           /**< Tamponun alabileceği maksimum öğe sayısı (> 0) */
} BufferConfig;

/**
 * @struct ThreadConfig
 * @brief Yapılandırmada tanımlanan tek bir üretici veya tüketici iş parçacığı.
 */
typedef struct {
    int          id;                       /**< Dahili sıfır tabanlı iş parçacığı indeksi */
    char         name[MAX_NAME_LEN];       /**< İş parçacığı kimliği (örn: "P1", "C3") */
    ThreadRole   role;                     /**< Üretici, tüketici veya zincirli tüketici */
    char         in_buffer[MAX_NAME_LEN];  /**< Girdi (tüketim) tampon adı; üreticiyse boş */
    char         out_buffer[MAX_NAME_LEN]; /**< Çıktı (üretim) tampon adı; saf tüketiciyse boş */
    int          in_buffer_idx;            /**< Çözümlenmiş girdi tampon indeksi (yoksa -1) */
    int          out_buffer_idx;           /**< Çözümlenmiş çıktı tampon indeksi (yoksa -1) */
    unsigned int interval_ms;              /**< Üretim aralığı veya tüketim bekleme süresi (ms) */
    bool         has_timing;               /**< Yapılandırmada süre satırının (örn: P1:2) bulunup bulunmadığı */
} ThreadConfig;

/**
 * @struct AppConfig
 * @brief Tüm simülasyon oturumunun ayrıştırılmış ve doğrulanmış yapılandırması.
 */
typedef struct {
    BufferConfig buffers[MAX_BUFFERS]; /**< Tanımlı tamponlar dizisi */
    int          buffer_count;         /**< Toplam tampon sayısı */

    ThreadConfig threads[MAX_THREADS]; /**< Tanımlı iş parçacıkları dizisi */
    int          thread_count;         /**< Toplam iş parçacığı sayısı (en az 3 olmalı) */

    unsigned int duration_sec;         /**< Simülasyon süresi (saniye, örn: t:20 veya t:60) */
    bool         has_duration;         /**< Dosyada t:<sn> satırının belirtilip belirtilmediği */

    bool         deadlock_sim_mode;    /**< Deney 3: Zıt kilit sırası ile yapay kilitlenme modu */
    bool         recover_on_deadlock;  /**< Deney 3: Kilitlenme tespiti sonrası kurban serbest bırakma */
    unsigned int monitor_interval_ms;  /**< Deadlock izleme iş parçacığı tarama periyodu (ms) */

    char         config_path[MAX_PATH_LEN]; /**< Yüklenen yapılandırma dosyasının yolu */
} AppConfig;

/**
 * @brief AppConfig yapısını güvenli varsayılan değerlerle sıfırlar.
 *
 * @param cfg Başlatılacak yapılandırma işaretçisi.
 * @return OS_OK veya geçersiz parametre durumunda OS_ERR_INVALID_ARG.
 */
OsStatus config_init(AppConfig *cfg);

/**
 * @brief Verilen yapılandırma dosyasını okur, ayrıştırır ve doğrular.
 *
 * Satır içi '//' yorumlarını, boş satırları ve Windows/Linux satır sonlarını
 * temizler; tamponları, bağlantıları ve zamanlamaları sıradan bağımsız olarak
 * çözümler.
 *
 * @param filepath Yapılandırma dosyasının yolu.
 * @param cfg      Doldurulacak AppConfig yapısı.
 * @return OS_OK veya hata kodu (OS_ERR_IO, OS_ERR_CONFIG, OS_ERR_LIMIT).
 */
OsStatus config_load(const char *filepath, AppConfig *cfg);

/**
 * @brief Ayrıştırılmış yapılandırmanın tüm proje kurallarına uygunluğunu denetler.
 *
 * Kontroller:
 *  - En az 1 tampon ve her tampon için kapasite > 0,
 *  - En az MIN_REQUIRED_THREADS (3) iş parçacığı,
 *  - Geçerli çalışma süresi (duration_sec > 0),
 *  - Tüm iş parçacıklarının geçerli tamponlara bağlı olması ve süre tanımlı olması.
 * Ayrıca her iş parçacığının in_buffer_idx / out_buffer_idx alanlarını doldurur.
 *
 * @param cfg Doğrulanacak yapılandırma.
 * @return OS_OK veya kural ihlali durumunda OS_ERR_CONFIG.
 */
OsStatus config_validate(AppConfig *cfg);

/**
 * @brief Verilen tampon adının buffers dizisindeki indeksini döner.
 *
 * @param cfg      Yapılandırma yapısı.
 * @param buf_name Aranacak tampon adı (örn: "A").
 * @return Bulunursa 0..buffer_count-1 arası indeks, bulunamazsa -1.
 */
int config_find_buffer_index(const AppConfig *cfg, const char *buf_name);

/**
 * @brief Verilen iş parçacığı adının threads dizisindeki indeksini döner.
 *
 * @param cfg         Yapılandırma yapısı.
 * @param thread_name Aranacak iş parçacığı adı (örn: "P1", "C3").
 * @return Bulunursa 0..thread_count-1 arası indeks, bulunamazsa -1.
 */
int config_find_thread_index(const AppConfig *cfg, const char *thread_name);

/**
 * @brief Yüklenen yapılandırmanın okunabilir özetini terminale yazdırır.
 *
 * @param cfg Yazdırılacak yapılandırma.
 */
void config_print(const AppConfig *cfg);

#endif /* OS_CONFIG_H */
