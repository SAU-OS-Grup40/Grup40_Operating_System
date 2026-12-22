// Zaman damgalı log modülü. Her satır tek bir mutex altında yazılır,
// böylece farklı iş parçacıklarının satırları birbirine karışmaz.

#include "logger.h"

#include <pthread.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>

// Statik başlatıldığı için logger_init çağrılmadan önce de kullanılabilir
static pthread_mutex_t log_mtx = PTHREAD_MUTEX_INITIALIZER;
static FILE *log_file = NULL;
static LoggerOptions log_opts;
static bool log_ready = false;

// Olay türünün log satırında görünecek etiketini verir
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

// NULL gelen adların printf'i bozmaması için yedek metin
static const char *or_unknown(const char *s)
{
    return s != NULL ? s : "?";
}

// Dosyaya her şey yazılır, terminal ise seçeneklere göre süzülür
static bool show_on_console(LogCategory c)
{
    if (!log_ready)
        return true;
    if (!log_opts.console_enabled)
        return false;
    if (c == LOG_URETIM || c == LOG_TUKETIM)
        return log_opts.log_ops_to_console;
    if (c == LOG_SENKRON)
        return log_opts.log_sync_to_console;
    return true;
}

// Log başlangıcından bu yana geçen süre (sn); satır başındaki zaman damgası budur
static double elapsed_sec(void)
{
    double t;

    if (!log_ready)
        return 0.0;
    t = get_monotonic_ms() - log_opts.start_time_ms;
    return t > 0.0 ? t / 1000.0 : 0.0;
}

// log_mtx tutulurken çağrılmalı
static void write_line(LogCategory c, double t, const char *msg)
{
    if (show_on_console(c))
        printf("[%8.3fs] %-12s %s\n", t, category_tag(c), msg);
    if (log_file != NULL)
        fprintf(log_file, "[%8.3fs] %-12s %s\n", t, category_tag(c), msg);
}

// Seçenekleri kaydeder ve istenmişse log dosyasını açar. Seçenek verilmezse
// her olay türü terminale yazılır. Yeniden çağrılırsa eski dosya önce kapatılır.
OsStatus logger_init(const LoggerOptions *opts)
{
    OsStatus st = OS_OK;

    pthread_mutex_lock(&log_mtx);

    if (log_file != NULL) {
        fclose(log_file);
        log_file = NULL;
    }

    if (opts != NULL) {
        log_opts = *opts;
    } else {
        memset(&log_opts, 0, sizeof(log_opts));
        log_opts.console_enabled = true;
        log_opts.log_sync_to_console = true;
        log_opts.log_ops_to_console = true;
    }
    // başlangıç zamanı verilmediyse zaman damgaları şu andan itibaren sayılır
    if (log_opts.start_time_ms <= 0.0)
        log_opts.start_time_ms = get_monotonic_ms();

    if (log_opts.log_file_path != NULL && log_opts.log_file_path[0] != '\0') {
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
    // yol işaretçisini saklamıyoruz, çağıranın dizisi sonra geçersiz olabilir
    log_opts.log_file_path = NULL;

    // dosya açılamasa da terminale yazmaya devam edilebilir
    log_ready = true;

    pthread_mutex_unlock(&log_mtx);
    return st;
}

// Kapanış satırını yazar, dosyayı kapatır ve bekleyen terminal çıktısını boşaltır.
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
    // mutex statik olduğu için destroy edilmiyor, logger tekrar init edilebilir
}

// Bütün log satırlarının geçtiği ortak fonksiyon. Metin kilit alınmadan önce
// hazırlanır, böylece mutex yalnızca yazma süresince tutulur.
void logger_log(LogCategory category, const char *fmt, ...)
{
    char msg[MAX_LINE_LEN];
    va_list ap;

    if (fmt == NULL)
        return;

    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    pthread_mutex_lock(&log_mtx);
    write_line(category, elapsed_sec(), msg);
    // önemli olaylar program çökse bile dosyada kalsın
    if (category == LOG_KILITLENME || category == LOG_HATA) {
        fflush(stdout);
        if (log_file != NULL)
            fflush(log_file);
    }
    pthread_mutex_unlock(&log_mtx);
}

// [URETIM] olayı: hangi üretici, hangi tampona, hangi öğeyi ekledi ve doluluk
void logger_log_produce(const char *thread_name, const char *buf_name,
                        int item, int cur_count, int capacity)
{
    logger_log(LOG_URETIM, "%s -> %s : %d uretildi (tampon %d/%d)",
               or_unknown(thread_name), or_unknown(buf_name), item, cur_count, capacity);
}

// [TUKETIM] olayı: hangi tüketici, hangi tampondan, hangi öğeyi aldı ve doluluk
void logger_log_consume(const char *thread_name, const char *buf_name,
                        int item, int cur_count, int capacity)
{
    logger_log(LOG_TUKETIM, "%s <- %s : %d tuketildi (tampon %d/%d)",
               or_unknown(thread_name), or_unknown(buf_name), item, cur_count, capacity);
}

// [SENKRON] olayı: kilit alındı
void logger_log_lock_acquired(const char *thread_name, const char *lock_name)
{
    logger_log(LOG_SENKRON, "Is parcacigi %s, %s kilidini aldi",
               or_unknown(thread_name), or_unknown(lock_name));
}

// [SENKRON] olayı: kilit bırakıldı
void logger_log_lock_released(const char *thread_name, const char *lock_name)
{
    logger_log(LOG_SENKRON, "Is parcacigi %s, %s kilidini birakti",
               or_unknown(thread_name), or_unknown(lock_name));
}

// [KILITLENME] raporu: bekleme döngüsü, bloke iş parçacıkları ve kaynak çekişmesi
void logger_log_deadlock(const char *cycle_desc, const char *blocked_threads,
                         unsigned long contention_count)
{
    char msg[MAX_LINE_LEN + 64];
    double t;

    // dört satır arka arkaya çıksın diye kilidi bir kez alıyoruz
    pthread_mutex_lock(&log_mtx);
    t = elapsed_sec();
    write_line(LOG_KILITLENME, t, "KILITLENME TESPIT EDILDI!");
    snprintf(msg, sizeof(msg), "  Dongusel bekleme      : %s", or_unknown(cycle_desc));
    write_line(LOG_KILITLENME, t, msg);
    snprintf(msg, sizeof(msg), "  Bloke is parcaciklari : %s", or_unknown(blocked_threads));
    write_line(LOG_KILITLENME, t, msg);
    snprintf(msg, sizeof(msg), "  Kaynak cekismesi      : %lu", contention_count);
    write_line(LOG_KILITLENME, t, msg);
    fflush(stdout);
    if (log_file != NULL)
        fflush(log_file);
    pthread_mutex_unlock(&log_mtx);
}
