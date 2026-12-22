// Ana program: yapılandırmayı okur, tampon ve iş parçacıklarını başlatır,
// t saniye çalıştırıp hepsini düzgünce kapatır ve metrik özetini yazar.

#include "config.h"
#include "logger.h"
#include "metrics.h"
#include "deadlock.h"
#include "buffer.h"
#include "producer.h"
#include "consumer.h"

#include <signal.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define DEFAULT_CONFIG "configs/ornek_pdf.cfg"
#define DEFAULT_CSV    "outputs/metrikler.csv"

// Komut satırından okunan seçenekler (NULL bırakılan yollar için varsayılan kullanılır)
typedef struct {
    const char *config_path;
    const char *log_path;
    const char *csv_path;
    const char *name;
    bool deadlock_sim;
    bool recover;
    bool quiet;
} Options;

// Ctrl+C gelirse süreyi beklemeden kapanışa geçmek için
static volatile sig_atomic_t interrupted = 0;

// Sinyal işleyicide yalnızca bayrak kaldırılır; asıl kapanışı ana döngü yapar
static void on_sigint(int sig)
{
    (void)sig;
    interrupted = 1;
}

// Kullanım yardımını yazar
static void usage(const char *prog)
{
    printf("Kullanim: %s [yapilandirma.cfg] [secenekler]\n", prog);
    printf("Dosya verilmezse %s kullanilir.\n\n", DEFAULT_CONFIG);
    printf("  --deadlock-sim   Deney 3: zincirli tuketiciler kilitleri zit sirada alir\n");
    printf("  --recover        kilitlenme bulununca kurban secilip dongu kirilir\n");
    printf("  --log <dosya>    log dosyasi (varsayilan outputs/<deney adi>_log.txt)\n");
    printf("  --csv <dosya>    metrik satirinin eklenecegi CSV (varsayilan %s)\n", DEFAULT_CSV);
    printf("  --ad <isim>      ozette ve CSV'de gorunecek deney adi\n");
    printf("  --sessiz         uretim, tuketim ve kilit satirlarini terminale basma\n");
    printf("  -h, --help       bu yardimi goster\n");
}

// 0: devam, 1: yardım istendi, -1: hatalı argüman
static int parse_args(int argc, char **argv, Options *o)
{
    int i;

    memset(o, 0, sizeof(*o));
    o->config_path = DEFAULT_CONFIG;
    o->csv_path = DEFAULT_CSV;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];

        if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) {
            return 1;
        } else if (strcmp(a, "--deadlock-sim") == 0) {
            o->deadlock_sim = true;
        } else if (strcmp(a, "--recover") == 0) {
            o->recover = true;
        } else if (strcmp(a, "--sessiz") == 0) {
            o->quiet = true;
        } else if (strcmp(a, "--log") == 0 || strcmp(a, "--csv") == 0 || strcmp(a, "--ad") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "%s seceneginden sonra bir deger gerekli\n", a);
                return -1;
            }
            if (strcmp(a, "--log") == 0)
                o->log_path = argv[++i];
            else if (strcmp(a, "--csv") == 0)
                o->csv_path = argv[++i];
            else
                o->name = argv[++i];
        } else if (a[0] == '-') {
            fprintf(stderr, "Bilinmeyen secenek: %s\n", a);
            return -1;
        } else {
            o->config_path = a;
        }
    }
    return 0;
}

// "configs/deney1_dusuk_yuk.cfg" -> "deney1_dusuk_yuk"
static void name_from_path(const char *path, char *out, size_t size)
{
    const char *base = path;
    const char *p;
    char *dot;

    for (p = path; *p != '\0'; p++) {
        if (*p == '/' || *p == '\\')
            base = p + 1;
    }
    str_copy_safe(out, size, base);
    dot = strrchr(out, '.');
    if (dot != NULL && dot != out)
        *dot = '\0';
}

// Akış: argümanlar -> yapılandırma -> log ve metrikler -> kilitlenme izleyicisi ->
// tamponlar -> iş parçacıkları -> t saniye bekleme -> kapanış -> özet ve CSV.
// Bir adım başarısız olursa goto ile yalnızca o ana kadar kurulanlar geri alınır.
int main(int argc, char **argv)
{
    Options opt;
    AppConfig cfg;
    LoggerOptions lopt;
    MetricsCollector mc;
    DeadlockDetector dd;
    BoundedBuffer buffers[MAX_BUFFERS];
    pthread_t tids[MAX_THREADS];
    ProducerArgs *pargs = NULL;
    ConsumerArgs *cargs = NULL;
    atomic_bool stop_flag;
    char exp_name[MAX_NAME_LEN];
    char log_path[MAX_PATH_LEN];
    int buffers_ready = 0, started = 0;
    int exit_code = 1;
    int i, rc;
    unsigned int seed;
    double run_start;

    rc = parse_args(argc, argv, &opt);
    if (rc != 0) {
        usage(argv[0]);
        return rc > 0 ? 0 : 1;
    }

    if (config_load(opt.config_path, &cfg) != OS_OK) {
        fprintf(stderr, "Yapilandirma yuklenemedi, program sonlaniyor.\n");
        return 1;
    }
    // komut satırı bayrakları dosyadaki ayarları açabilir
    if (opt.deadlock_sim)
        cfg.deadlock_sim_mode = true;
    if (opt.recover)
        cfg.recover_on_deadlock = true;
    config_print(&cfg);

    // deney adı verilmediyse dosya adından türetilir; log yolu da bu ada göre belirlenir
    if (opt.name != NULL)
        str_copy_safe(exp_name, sizeof(exp_name), opt.name);
    else
        name_from_path(opt.config_path, exp_name, sizeof(exp_name));

    if (opt.log_path != NULL)
        str_copy_safe(log_path, sizeof(log_path), opt.log_path);
    else
        snprintf(log_path, sizeof(log_path), "outputs/%s_log.txt", exp_name);

    // --sessiz yalnızca terminali sadeleştirir, log dosyasına her olay yine yazılır
    memset(&lopt, 0, sizeof(lopt));
    lopt.log_file_path = log_path;
    lopt.console_enabled = true;
    lopt.log_ops_to_console = !opt.quiet;
    lopt.log_sync_to_console = !opt.quiet;
    lopt.start_time_ms = get_monotonic_ms();
    if (logger_init(&lopt) != OS_OK)
        fprintf(stderr, "Uyari: log dosyasi acilamadi, loglar yalnizca terminale yazilacak.\n");

    if (metrics_init(&mc) != OS_OK) {
        logger_destroy();
        return 1;
    }
    if (deadlock_init(&dd, &mc, cfg.recover_on_deadlock, cfg.monitor_interval_ms) != OS_OK) {
        logger_log(LOG_HATA, "Kilitlenme izleyicisi baslatilamadi");
        goto end_metrics;
    }

    // her tamponun kilidi kaynak olarak tamponla aynı indeksi alıyor (R_A = 0, R_B = 1 ...)
    for (i = 0; i < cfg.buffer_count; i++) {
        BufferConfig *b = &cfg.buffers[i];

        if (buffer_create(&buffers[i], i, b->name, b->capacity, i, &dd, &mc) != OS_OK) {
            logger_log(LOG_HATA, "%s tamponu olusturulamadi", b->name);
            goto end_buffers;
        }
        buffers_ready++;
        metrics_register_resource(&mc, i, buffers[i].lock.name);
        deadlock_register_resource(&dd, i, buffers[i].lock.name, RES_KIND_LOCK, &buffers[i].lock);
    }

    for (i = 0; i < cfg.thread_count; i++) {
        ThreadConfig *t = &cfg.threads[i];

        // izleyici, bağlı tamponları bilirse tampon beklemelerini de grafiğe ekleyebilir
        metrics_register_thread(&mc, t->id, t->name, t->role);
        deadlock_register_thread(&dd, t->id, t->name, t->role, t->in_buffer_idx, t->out_buffer_idx);
    }

    pargs = safe_calloc((size_t)cfg.thread_count, sizeof(*pargs));
    cargs = safe_calloc((size_t)cfg.thread_count, sizeof(*cargs));
    if (pargs == NULL || cargs == NULL)
        goto end_buffers;

    // izleyici, ilk kilit olayını kaçırmamak için iş parçacıklarından önce başlar
    if (deadlock_start_monitor(&dd) != OS_OK) {
        logger_log(LOG_HATA, "Kilitlenme izleme is parcacigi baslatilamadi");
        goto end_buffers;
    }

    atomic_init(&stop_flag, false);
    signal(SIGINT, on_sigint);
    seed = (unsigned int)time(NULL);

    logger_log(LOG_BILGI, "Simulasyon basladi: %d tampon, %d is parcacigi, %u sn",
               cfg.buffer_count, cfg.thread_count, cfg.duration_sec);

    for (i = 0; i < cfg.thread_count; i++) {
        ThreadConfig *t = &cfg.threads[i];

        // her iş parçacığına ortak nesneler ve kendine ait bir rastgele sayı tohumu verilir
        if (t->role == THREAD_ROLE_PRODUCER) {
            pargs[i].config = t;
            pargs[i].out_buffer = &buffers[t->out_buffer_idx];
            pargs[i].metrics = &mc;
            pargs[i].deadlock_detector = &dd;
            pargs[i].stop_flag = &stop_flag;
            pargs[i].seed = seed + (unsigned int)i * 7919u;
            rc = pthread_create(&tids[i], NULL, producer_thread_func, &pargs[i]);
        } else {
            cargs[i].config = t;
            cargs[i].in_buffer = &buffers[t->in_buffer_idx];
            cargs[i].out_buffer = t->out_buffer_idx >= 0 ? &buffers[t->out_buffer_idx] : NULL;
            cargs[i].metrics = &mc;
            cargs[i].deadlock_detector = &dd;
            cargs[i].stop_flag = &stop_flag;
            cargs[i].deadlock_sim_mode = cfg.deadlock_sim_mode;
            cargs[i].seed = seed + (unsigned int)i * 7919u;
            rc = pthread_create(&tids[i], NULL, consumer_thread_func, &cargs[i]);
        }
        if (rc != 0) {
            logger_log(LOG_HATA, "%s icin pthread_create basarisiz (kod %d)", t->name, rc);
            break;
        }
        started++;
    }

    if (started == cfg.thread_count) {
        // süreyi küçük adımlarla bekliyoruz ki Ctrl+C hemen fark edilsin
        run_start = get_monotonic_ms();
        while (!interrupted && get_elapsed_ms(run_start) < cfg.duration_sec * 1000.0)
            sleep_ms(100);
        if (interrupted)
            logger_log(LOG_BILGI, "Ctrl+C alindi, simulasyon erken durduruluyor");
        else
            logger_log(LOG_BILGI, "Sure doldu (%u sn), is parcaciklari durduruluyor", cfg.duration_sec);
        exit_code = 0;
    }

    // önce bayrak, sonra tamponda ya da kilitte bekleyenleri uyandır, en son join
    atomic_store(&stop_flag, true);
    for (i = 0; i < buffers_ready; i++)
        buffer_shutdown(&buffers[i]);
    for (i = 0; i < started; i++)
        pthread_join(tids[i], NULL);
    deadlock_stop_monitor(&dd);
    logger_log(LOG_BILGI, "Tum is parcaciklari sonlandi");

    metrics_print_summary(&mc, exp_name);
    if (metrics_export_csv(&mc, opt.csv_path, exp_name) == OS_OK)
        printf("Metrikler %s dosyasina eklendi, log: %s\n", opt.csv_path, log_path);

// temizlik: kurulumun tersi sırayla bellek, tamponlar, izleyici, metrikler ve log
end_buffers:
    free(pargs);
    free(cargs);
    for (i = 0; i < buffers_ready; i++)
        buffer_destroy(&buffers[i]);
    deadlock_destroy(&dd);
end_metrics:
    metrics_destroy(&mc);
    logger_destroy();
    return exit_code;
}
