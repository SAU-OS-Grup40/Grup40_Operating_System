// Terminale ve dosyaya zaman damgalı log yazar. Satırlar karışmasın diye tek mutex var.
// Örnek satır: [   0.003s] [SENKRON]    Is parcacigi P2, R_A kilidini aldi

#include "logger.h"

#include <pthread.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>

// Modülün ortak değişkenleri, hepsine log_mtx alınarak erişiliyor.
// Mutex burada kurulu geldiği için logger_init'ten önce de log yazılabiliyor.
static pthread_mutex_t log_mtx = PTHREAD_MUTEX_INITIALIZER;
static FILE *log_file = NULL;
static LoggerOptions log_opts;
static bool log_ready = false;

// olay türünün satırda görünen etiketi
static const char *category_tag(LogCategory c)
{
    switch (c) {
    case LOG_URETIM:     return "[URETIM]";
    case LOG_TUKETIM:    return "[TUKETIM]";
    case LOG_SENKRON:    return "[SENKRON]";
    case LOG_KILITLENME: return "[KILITLENME]";
    case LOG_BILGI:      return "[BILGI]";
    case LOG_HATA:       return "[HATA]";
    }
    return "[?]";
}

// Dosyaya her şey yazılıyor, terminalde bazıları kapatılabiliyor (--sessiz)
static bool show_on_console(LogCategory c)
{
    if (!log_ready)
        return true;
    if (!log_opts.console_enabled)
        return false;
    // en çok satır üreten türler bunlar, --sessiz terminalde bunları kapatıyor
    if (c == LOG_URETIM || c == LOG_TUKETIM)
        return log_opts.log_ops_to_console;
    if (c == LOG_SENKRON)
        return log_opts.log_sync_to_console;
    // kilitlenme, bilgi ve hata satırları --sessiz olsa da görünsün
    return true;
}

// başlangıçtan beri geçen saniye
static double elapsed_sec(void)
{
    double t;

    if (!log_ready)
        return 0.0;
    t = get_monotonic_ms() - log_opts.start_time_ms;
    return t > 0.0 ? t / 1000.0 : 0.0;
}

// Satırı aynı biçimde terminale ve dosyaya yazar.
// log_mtx tutulurken çağrılmalı
static void write_line(LogCategory c, double t, const char *msg)
{
    if (show_on_console(c))
        printf("[%8.3fs] %-12s %s\n", t, category_tag(c), msg);
    if (log_file != NULL)
        fprintf(log_file, "[%8.3fs] %-12s %s\n", t, category_tag(c), msg);
}

// Seçenekleri alır, yol verildiyse log dosyasını açar
OsStatus logger_init(const LoggerOptions *opts)
{
    OsStatus st = OS_OK;

    pthread_mutex_lock(&log_mtx);

    // daha önce açılmış bir dosya varsa kapat
    if (log_file != NULL) {
        fclose(log_file);
        log_file = NULL;
    }

    // seçenek verilmediyse her şey terminale yazılsın
    if (opts != NULL) {
        log_opts = *opts;
    } else {
        memset(&log_opts, 0, sizeof(log_opts));
        log_opts.console_enabled = true;
        log_opts.log_sync_to_console = true;
        log_opts.log_ops_to_console = true;
    }
    // satır başındaki süre bu andan itibaren sayılıyor
    if (log_opts.start_time_ms <= 0.0)
        log_opts.start_time_ms = get_monotonic_ms();

    if (log_opts.log_file_path != NULL && log_opts.log_file_path[0] != '\0') {
        // aynı deney tekrar çalışırsa eski logun üzerine yazılıyor
        log_file = fopen(log_opts.log_file_path, "w");
        if (log_file == NULL) {
            fprintf(stderr, "[HATA] Log dosyasi acilamadi: %s\n", log_opts.log_file_path);
            st = OS_ERR_IO;
        } else {
            char date[64] = "?";
            time_t now = time(NULL);
            struct tm *tm_now = localtime(&now);

            if (tm_now != NULL)
                strftime(date, sizeof(date), "%Y-%m-%d %H:%M:%S", tm_now);
            fprintf(log_file, "Log baslangici: %s\n", date);
        }
    }
    // yol çağıranın dizisinde duruyor, sonradan kullanmayalım
    log_opts.log_file_path = NULL;

    // dosya açılmasa bile terminale yazmaya devam
    log_ready = true;

    pthread_mutex_unlock(&log_mtx);
    return st;
}

// Son satırı yazıp dosyayı kapatır. Mutex statik olduğu için yok edilmiyor.
void logger_destroy(void)
{
    pthread_mutex_lock(&log_mtx);
    if (log_file != NULL) {
        fprintf(log_file, "[%8.3fs] %-12s Log kapatildi\n", elapsed_sec(), category_tag(LOG_BILGI));
        fclose(log_file);
        log_file = NULL;
    }
    fflush(stdout);
    log_ready = false;
    pthread_mutex_unlock(&log_mtx);
}

// printf gibi kullanılır. Mesaj kilitten önce hazırlanıyor, kilit kısa tutulsun diye.
void logger_log(LogCategory category, const char *fmt, ...)
{
    char msg[MAX_LINE_LEN];
    va_list ap;

    va_start(ap, fmt);
    // sığmayan mesaj kesiliyor, dizinin dışına taşmıyor
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    pthread_mutex_lock(&log_mtx);
    write_line(category, elapsed_sec(), msg);
    // program çökerse en azından bunlar dosyada kalsın
    if (category == LOG_KILITLENME || category == LOG_HATA) {
        fflush(stdout);
        if (log_file != NULL)
            fflush(log_file);
    }
    pthread_mutex_unlock(&log_mtx);
}

// üretim ve tüketim satırları, sonda tamponun doluluğu yazıyor
// örnek: P1 -> A : 4821 uretildi (tampon 3/6)
void logger_log_produce(const char *thread_name, const char *buf_name,
                        int item, int cur_count, int capacity)
{
    logger_log(LOG_URETIM, "%s -> %s : %d uretildi (tampon %d/%d)",
               thread_name, buf_name, item, cur_count, capacity);
}

// örnek: C1 <- A : 4821 tuketildi (tampon 2/6)
void logger_log_consume(const char *thread_name, const char *buf_name,
                        int item, int cur_count, int capacity)
{
    logger_log(LOG_TUKETIM, "%s <- %s : %d tuketildi (tampon %d/%d)",
               thread_name, buf_name, item, cur_count, capacity);
}

// ödevde istenen kilit kayıtları: kilidi kim aldı, kim bıraktı
void logger_log_lock_acquired(const char *thread_name, const char *lock_name)
{
    logger_log(LOG_SENKRON, "Is parcacigi %s, %s kilidini aldi",
               thread_name, lock_name);
}

// kilit bırakılmadan hemen önce çağrılıyor, yeni sahibin satırı hep bunun altında kalıyor
void logger_log_lock_released(const char *thread_name, const char *lock_name)
{
    logger_log(LOG_SENKRON, "Is parcacigi %s, %s kilidini birakti",
               thread_name, lock_name);
}

// izleyici kilitlenme bulunca çağırıyor
// Döngüyü, bekleyen iş parçacıklarını ve çekişme sayısını alt alta yazar.
void logger_log_deadlock(const char *cycle_desc, const char *blocked_threads,
                         unsigned long contention_count)
{
    // +64 satırların başındaki sabit yazı için
    char msg[MAX_LINE_LEN + 64];
    double t;

    // dört satırın arasına başka log girmesin
    // (logger_log da aynı mutex'i alıyor, burada onu çağırırsak kendimizi kilitleriz)
    pthread_mutex_lock(&log_mtx);
    t = elapsed_sec();
    write_line(LOG_KILITLENME, t, "KILITLENME TESPIT EDILDI!");
    snprintf(msg, sizeof(msg), "  Dongusel bekleme      : %s", cycle_desc);
    write_line(LOG_KILITLENME, t, msg);
    snprintf(msg, sizeof(msg), "  Bloke is parcaciklari : %s", blocked_threads);
    write_line(LOG_KILITLENME, t, msg);
    snprintf(msg, sizeof(msg), "  Kaynak cekismesi      : %lu", contention_count);
    write_line(LOG_KILITLENME, t, msg);
    fflush(stdout);
    if (log_file != NULL)
        fflush(log_file);
    pthread_mutex_unlock(&log_mtx);
}
