// Terminale ve dosyaya zaman damgalı log yazar. Satırlar karışmasın diye tek mutex var.

#include "logger.h"

#include <pthread.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>

static pthread_mutex_t log_mtx = PTHREAD_MUTEX_INITIALIZER;
static FILE *log_file = NULL;
static LoggerOptions log_opts;
static bool log_ready = false;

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
    if (c == LOG_URETIM || c == LOG_TUKETIM)
        return log_opts.log_ops_to_console;
    if (c == LOG_SENKRON)
        return log_opts.log_sync_to_console;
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
    // yol çağıranın dizisinde duruyor, sonradan kullanmayalım
    log_opts.log_file_path = NULL;

    // dosya açılmasa bile terminale yazmaya devam
    log_ready = true;

    pthread_mutex_unlock(&log_mtx);
    return st;
}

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
void logger_log_produce(const char *thread_name, const char *buf_name,
                        int item, int cur_count, int capacity)
{
    logger_log(LOG_URETIM, "%s -> %s : %d uretildi (tampon %d/%d)",
               thread_name, buf_name, item, cur_count, capacity);
}

void logger_log_consume(const char *thread_name, const char *buf_name,
                        int item, int cur_count, int capacity)
{
    logger_log(LOG_TUKETIM, "%s <- %s : %d tuketildi (tampon %d/%d)",
               thread_name, buf_name, item, cur_count, capacity);
}

void logger_log_lock_acquired(const char *thread_name, const char *lock_name)
{
    logger_log(LOG_SENKRON, "Is parcacigi %s, %s kilidini aldi",
               thread_name, lock_name);
}

void logger_log_lock_released(const char *thread_name, const char *lock_name)
{
    logger_log(LOG_SENKRON, "Is parcacigi %s, %s kilidini birakti",
               thread_name, lock_name);
}

// izleyici kilitlenme bulunca çağırıyor
void logger_log_deadlock(const char *cycle_desc, const char *blocked_threads,
                         unsigned long contention_count)
{
    char msg[MAX_LINE_LEN + 64];
    double t;

    // dört satırın arasına başka log girmesin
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
