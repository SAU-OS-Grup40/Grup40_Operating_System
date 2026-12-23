// Performans ölçümleri: verim, bekleme ve bloke süreleri, CPU, kilitlenme sayısı.
// Dizilerde indeks olarak doğrudan thread ve kaynak id'si kullanılıyor.
// Sayaçları bütün iş parçacıkları artırdığı için hepsi mc->mtx ile korunuyor.

#include "metrics.h"

#include <string.h>

// toplayıcı kurulu mu, id dizinin içinde mi
static bool valid_thread(const MetricsCollector *mc, int id)
{
    return mc != NULL && mc->initialized && id >= 0 && id < MAX_THREADS;
}

// aynı kontrol kilitler için
static bool valid_resource(const MetricsCollector *mc, int id)
{
    return mc != NULL && mc->initialized && id >= 0 && id < MAX_RESOURCES;
}

// bloke süresi = tamponda bekleme + kilitte bekleme
static double thread_block_ms(const ThreadMetrics *t)
{
    return t->total_buffer_block_ms + t->total_lock_wait_ms;
}

// Sayaçları sıfırlar, süre ve CPU ölçümü buradan başlar
OsStatus metrics_init(MetricsCollector *mc)
{
    int i;

    if (mc == NULL)
        return OS_ERR_INVALID_ARG;

    memset(mc, 0, sizeof(*mc));
    if (pthread_mutex_init(&mc->mtx, NULL) != 0) {
        fprintf(stderr, "[HATA] Metrik mutex'i olusturulamadi\n");
        return OS_ERR_SYNC;
    }
    // id -1 ise o eleman kullanılmıyor
    for (i = 0; i < MAX_THREADS; i++)
        mc->threads[i].thread_id = -1;
    for (i = 0; i < MAX_RESOURCES; i++)
        mc->resources[i].resource_id = -1;

    mc->start_time_ms = get_monotonic_ms();
    mc->start_cpu_ms = get_cpu_time_ms();
    mc->initialized = true;
    return OS_OK;
}

// Mutex'i yok eder, bundan sonra gelen kayıt çağrıları bir şey yapmadan dönüyor.
void metrics_destroy(MetricsCollector *mc)
{
    if (mc == NULL || !mc->initialized)
        return;
    mc->initialized = false;
    pthread_mutex_destroy(&mc->mtx);
}

// main, iş parçacıklarını başlatmadan önce hepsini buraya kaydediyor
OsStatus metrics_register_thread(MetricsCollector *mc, int thread_id,
                                 const char *name, ThreadRole role)
{
    ThreadMetrics *t;

    if (mc == NULL || !mc->initialized || name == NULL)
        return OS_ERR_INVALID_ARG;
    if (thread_id < 0 || thread_id >= MAX_THREADS)
        return OS_ERR_LIMIT;

    pthread_mutex_lock(&mc->mtx);
    t = &mc->threads[thread_id];
    memset(t, 0, sizeof(*t));
    t->thread_id = thread_id;
    t->role = role;
    str_copy_safe(t->name, sizeof(t->name), name);
    // en büyük id + 1; döngüler buraya kadar gidip id'si -1 olanları atlıyor
    if (thread_id + 1 > mc->thread_count)
        mc->thread_count = thread_id + 1;
    pthread_mutex_unlock(&mc->mtx);
    return OS_OK;
}

// aynısı kilitler için (R_A, R_B ...)
OsStatus metrics_register_resource(MetricsCollector *mc, int resource_id, const char *name)
{
    ResourceMetrics *r;

    if (mc == NULL || !mc->initialized || name == NULL)
        return OS_ERR_INVALID_ARG;
    if (resource_id < 0 || resource_id >= MAX_RESOURCES)
        return OS_ERR_LIMIT;

    pthread_mutex_lock(&mc->mtx);
    r = &mc->resources[resource_id];
    memset(r, 0, sizeof(*r));
    r->resource_id = resource_id;
    str_copy_safe(r->name, sizeof(r->name), name);
    if (resource_id + 1 > mc->resource_count)
        mc->resource_count = resource_id + 1;
    pthread_mutex_unlock(&mc->mtx);
    return OS_OK;
}

// bir öğe tampona eklendi
void metrics_record_produce(MetricsCollector *mc, int thread_id)
{
    if (!valid_thread(mc, thread_id))
        return;
    pthread_mutex_lock(&mc->mtx);
    mc->threads[thread_id].produced_count++;
    pthread_mutex_unlock(&mc->mtx);
}

// bir öğe tampondan alındı
void metrics_record_consume(MetricsCollector *mc, int thread_id)
{
    if (!valid_thread(mc, thread_id))
        return;
    pthread_mutex_lock(&mc->mtx);
    mc->threads[thread_id].consumed_count++;
    pthread_mutex_unlock(&mc->mtx);
}

// Kilit her alındığında çağrılır, kilit o an başkasındaysa had_contention true gelir
void metrics_record_lock_wait(MetricsCollector *mc, int thread_id, int resource_id,
                              double wait_ms, bool had_contention,
                              unsigned int current_waiters)
{
    if (mc == NULL || !mc->initialized)
        return;

    pthread_mutex_lock(&mc->mtx);
    if (thread_id >= 0 && thread_id < MAX_THREADS) {
        ThreadMetrics *t = &mc->threads[thread_id];

        t->lock_acquires++;
        // kilit boşsa bekleme yok, süre yalnız çekişme olunca ekleniyor
        if (had_contention) {
            t->lock_wait_events++;
            t->total_lock_wait_ms += wait_ms;
            if (wait_ms > t->max_block_ms)
                t->max_block_ms = wait_ms;
        }
    }
    // aynı bilgiyi kilit için de tutuyoruz
    if (valid_resource(mc, resource_id)) {
        ResourceMetrics *r = &mc->resources[resource_id];

        r->total_acquires++;
        if (had_contention) {
            r->contention_events++;
            r->total_wait_ms += wait_ms;
        }
        // bu kilitte aynı anda en çok kaç iş parçacığı bekledi
        if (current_waiters > r->peak_waiters)
            r->peak_waiters = current_waiters;
    }
    pthread_mutex_unlock(&mc->mtx);
}

// dolu ya da boş tamponda beklenen süre
// (tampon doluyken ekleyen, boşken alan bekler; bekleme bitince çağrılıyor)
void metrics_record_buffer_block(MetricsCollector *mc, int thread_id, double block_ms)
{
    ThreadMetrics *t;

    if (!valid_thread(mc, thread_id))
        return;

    pthread_mutex_lock(&mc->mtx);
    t = &mc->threads[thread_id];
    t->buffer_block_events++;
    t->total_buffer_block_ms += block_ms;
    if (block_ms > t->max_block_ms)
        t->max_block_ms = block_ms;
    pthread_mutex_unlock(&mc->mtx);
}

// İzleyici yeni bir kilitlenme bulunca çağırıyor, süren kilitlenme bir kez sayılıyor.
void metrics_record_deadlock(MetricsCollector *mc)
{
    if (mc == NULL || !mc->initialized)
        return;
    pthread_mutex_lock(&mc->mtx);
    mc->deadlock_count++;
    pthread_mutex_unlock(&mc->mtx);
}

// kurban seçilip kilidini bırakan iş parçacığı için
void metrics_record_recovery(MetricsCollector *mc, int thread_id)
{
    if (!valid_thread(mc, thread_id))
        return;
    pthread_mutex_lock(&mc->mtx);
    mc->threads[thread_id].deadlock_recoveries++;
    pthread_mutex_unlock(&mc->mtx);
}

// Sayaçları toplayıp verim ve ortalamaları hesaplar
// Sayaçlar mutex altında toplanıyor, ortalamalar mutex bırakıldıktan sonra bulunuyor.
OsStatus metrics_compute_snapshot(MetricsCollector *mc, SystemMetricsSnapshot *out)
{
    double elapsed_ms, prod_wait = 0.0, cons_wait = 0.0, lock_wait = 0.0;
    unsigned long lock_events = 0;
    int producers = 0, consumers = 0, active = 0;
    int i;

    if (mc == NULL || !mc->initialized || out == NULL)
        return OS_ERR_INVALID_ARG;

    memset(out, 0, sizeof(*out));

    pthread_mutex_lock(&mc->mtx);

    elapsed_ms = get_elapsed_ms(mc->start_time_ms);
    out->elapsed_sec = elapsed_ms / 1000.0;
    out->cpu_time_ms = get_cpu_time_ms() - mc->start_cpu_ms;
    // tek çekirdeğe göre, birden fazla çekirdek kullanılırsa 100'ü geçebilir
    if (elapsed_ms > 0.0)
        out->cpu_usage_percent = out->cpu_time_ms / elapsed_ms * 100.0;

    // iş parçacıklarının sayaçlarını sistem toplamına ekle
    for (i = 0; i < mc->thread_count; i++) {
        const ThreadMetrics *t = &mc->threads[i];
        double block;

        if (t->thread_id < 0)
            continue;
        active++;
        block = thread_block_ms(t);

        out->total_produced += t->produced_count;
        out->total_consumed += t->consumed_count;
        out->total_thread_block_ms += block;
        if (t->max_block_ms > out->max_thread_block_ms)
            out->max_thread_block_ms = t->max_block_ms;
        lock_wait += t->total_lock_wait_ms;
        lock_events += t->lock_wait_events;

        // zincirli tüketiciler tüketici tarafında sayılıyor
        if (t->role == THREAD_ROLE_PRODUCER) {
            prod_wait += block;
            producers++;
        } else {
            cons_wait += block;
            consumers++;
        }
    }

    // çekişme sayısı kilitlerin kendi sayaçlarından toplanıyor
    for (i = 0; i < mc->resource_count; i++) {
        if (mc->resources[i].resource_id >= 0)
            out->total_contention_events += mc->resources[i].contention_events;
    }

    out->deadlock_count = mc->deadlock_count;
    pthread_mutex_unlock(&mc->mtx);

    // verim saniyeye, kilitlenme sıklığı dakikaya göre; toplam verim = üretim + tüketim
    if (out->elapsed_sec > 0.0) {
        out->produce_throughput = out->total_produced / out->elapsed_sec;
        out->consume_throughput = out->total_consumed / out->elapsed_sec;
        out->total_throughput = (out->total_produced + out->total_consumed) / out->elapsed_sec;
        out->deadlocks_per_min = out->deadlock_count / (out->elapsed_sec / 60.0);
    }
    // bunlar iş parçacığı başına ortalama, kilit beklemesi ise olay başına
    // (hiç olay yoksa bölme yapılmıyor, değer 0 kalıyor)
    if (producers > 0)
        out->avg_producer_wait_ms = prod_wait / producers;
    if (consumers > 0)
        out->avg_consumer_wait_ms = cons_wait / consumers;
    if (lock_events > 0)
        out->avg_lock_wait_ms = lock_wait / lock_events;
    if (active > 0)
        out->avg_thread_block_ms = out->total_thread_block_ms / active;

    return OS_OK;
}

// deney sonunda ekrana basılan özet
// Önce sistemin geneli, sonra iş parçacığı ve kilit tabloları.
void metrics_print_summary(MetricsCollector *mc, const char *experiment_name)
{
    SystemMetricsSnapshot s;
    int i;

    if (metrics_compute_snapshot(mc, &s) != OS_OK)
        return;

    printf("\n==================== PERFORMANS OZETI: %s ====================\n",
           experiment_name != NULL ? experiment_name : "deney");
    printf("Gecen sure                 : %.2f sn\n", s.elapsed_sec);
    printf("Uretilen / tuketilen oge   : %lu / %lu\n", s.total_produced, s.total_consumed);
    printf("Verim (uretim)             : %.2f oge/sn\n", s.produce_throughput);
    printf("Verim (tuketim)            : %.2f oge/sn\n", s.consume_throughput);
    printf("Verim (toplam islem)       : %.2f islem/sn\n", s.total_throughput);
    printf("Ort. bekleme (uretici)     : %.2f ms\n", s.avg_producer_wait_ms);
    printf("Ort. bekleme (tuketici)    : %.2f ms\n", s.avg_consumer_wait_ms);
    printf("Ort. kilit bekleme (olay)  : %.3f ms\n", s.avg_lock_wait_ms);
    printf("Toplam bloke suresi        : %.2f ms\n", s.total_thread_block_ms);
    printf("Ort. bloke (is parcacigi)  : %.2f ms\n", s.avg_thread_block_ms);
    printf("En uzun tek bloke          : %.2f ms\n", s.max_thread_block_ms);
    printf("CPU kullanimi              : %.2f %% (CPU suresi %.0f ms)\n", s.cpu_usage_percent, s.cpu_time_ms);
    printf("Kaynak cekismesi           : %lu\n", s.total_contention_events);
    printf("Kilitlenme sayisi          : %lu (%.2f / dk)\n", s.deadlock_count, s.deadlocks_per_min);

    pthread_mutex_lock(&mc->mtx);

    // her iş parçacığı için bir satır
    printf("\n%-8s %-10s %9s %9s %10s %12s %12s %10s %9s\n",
           "Ad", "Tur", "Uretim", "Tuketim", "Kilit al.", "Kilit bek.", "Tampon blk.", "En uzun", "Kurtarma");
    printf("%-8s %-10s %9s %9s %10s %12s %12s %10s %9s\n",
           "", "", "", "", "", "(ms)", "(ms)", "(ms)", "");
    for (i = 0; i < mc->thread_count; i++) {
        const ThreadMetrics *t = &mc->threads[i];

        if (t->thread_id < 0)
            continue;
        printf("%-8s %-10s %9lu %9lu %10lu %12.2f %12.2f %10.2f %9lu\n",
               t->name, thread_role_str(t->role), t->produced_count, t->consumed_count,
               t->lock_acquires, t->total_lock_wait_ms, t->total_buffer_block_ms,
               t->max_block_ms, t->deadlock_recoveries);
    }

    // her kilit için bir satır: kaç kez alındı, kaçında beklemek gerekti
    if (mc->resource_count > 0) {
        printf("\n%-8s %10s %10s %14s %14s\n", "Kaynak", "Alinma", "Cekisme", "Bekleme (ms)", "En cok bekl.");
        for (i = 0; i < mc->resource_count; i++) {
            const ResourceMetrics *r = &mc->resources[i];

            if (r->resource_id < 0)
                continue;
            printf("%-8s %10lu %10lu %14.2f %14u\n", r->name, r->total_acquires,
                   r->contention_events, r->total_wait_ms, r->peak_waiters);
        }
    }

    pthread_mutex_unlock(&mc->mtx);
    printf("\n");
    fflush(stdout);
}

// Sonuçları CSV'nin sonuna bir satır olarak ekler
// Aynı dosyada birden çok deney alt alta durabiliyor.
OsStatus metrics_export_csv(MetricsCollector *mc, const char *csv_path, const char *experiment_name)
{
    SystemMetricsSnapshot s;
    FILE *fp;
    bool need_header = true;
    OsStatus st;

    if (mc == NULL || csv_path == NULL)
        return OS_ERR_INVALID_ARG;

    st = metrics_compute_snapshot(mc, &s);
    if (st != OS_OK)
        return st;

    // dosyada zaten satır varsa başlığı tekrar yazma
    fp = fopen(csv_path, "r");
    if (fp != NULL) {
        if (fseek(fp, 0, SEEK_END) == 0 && ftell(fp) > 0)
            need_header = false;
        fclose(fp);
    }

    fp = fopen(csv_path, "a");
    if (fp == NULL) {
        fprintf(stderr, "[HATA] CSV dosyasi acilamadi: %s\n", csv_path);
        return OS_ERR_IO;
    }

    // sütunların sırası SystemMetricsSnapshot'taki sırayla aynı
    if (need_header) {
        fprintf(fp, "experiment,elapsed_sec,cpu_time_ms,cpu_usage_percent,"
                    "total_produced,total_consumed,produce_throughput,consume_throughput,"
                    "total_throughput,avg_producer_wait_ms,avg_consumer_wait_ms,avg_lock_wait_ms,"
                    "total_thread_block_ms,avg_thread_block_ms,max_thread_block_ms,"
                    "total_contention_events,deadlock_count,deadlocks_per_min\n");
    }
    fprintf(fp, "\"%s\",%.3f,%.3f,%.3f,%lu,%lu,%.3f,%.3f,%.3f,%.3f,%.3f,%.4f,%.3f,%.3f,%.3f,%lu,%lu,%.3f\n",
            experiment_name != NULL ? experiment_name : "deney",
            s.elapsed_sec, s.cpu_time_ms, s.cpu_usage_percent,
            s.total_produced, s.total_consumed,
            s.produce_throughput, s.consume_throughput, s.total_throughput,
            s.avg_producer_wait_ms, s.avg_consumer_wait_ms, s.avg_lock_wait_ms,
            s.total_thread_block_ms, s.avg_thread_block_ms, s.max_thread_block_ms,
            s.total_contention_events, s.deadlock_count, s.deadlocks_per_min);

    // yazılanlar dosyaya burada geçiyor, disk doluysa hata burada çıkar
    if (fclose(fp) != 0) {
        fprintf(stderr, "[HATA] CSV dosyasina yazilamadi: %s\n", csv_path);
        return OS_ERR_IO;
    }
    return OS_OK;
}
