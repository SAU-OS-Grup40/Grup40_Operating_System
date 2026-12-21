/**
 * @file deadlock.c
 * @brief Kilitlenme (deadlock) tespiti, RAG/WFG grafiği ve kaynak izleme gerçeklemesi.
 *
 * Sorumlu: Kişi 2 (Adım 5)
 *
 * Veri Modeli:
 *  - RAG (Kaynak Tahsis Grafiği): İş parçacığı (TrackedThread) ve kaynak
 *    (TrackedResource) düğümlerinden oluşur.
 *      * Talep (WAIT) kenarı  : T --bekliyor--> R  (TrackedThread.waiting_resource_id)
 *      * Tahsis (HOLD) kenarı : R --sahibi-->   T  (TrackedResource.owner_thread_id)
 *  - WFG (Bekleme Grafiği): RAG'daki kilit düğümleri daraltılarak elde edilir:
 *      T1 -> T2  <=>  T1, T2'nin tuttuğu bir kilidi bekliyor.
 *    Deney 5 için tampon beklemeleri de WFG'ye eklenir:
 *      T dolu tamponu bekliyorsa -> o tampondan tüketen tüm iş parçacıklarına,
 *      T boş tamponu bekliyorsa  -> o tampona üreten tüm iş parçacıklarına kenar.
 *    Tampon beklemesi "VEYA" (OR) türündedir: adaylardan herhangi biri
 *    ilerlerse bekleme biter. Bu nedenle yalnızca döngü varlığı yetmez.
 *
 * Tespit Algoritması (deadlock_check_now):
 *  1. Anlık görüntü dd->mtx altında incelenir (tüm kancalar aynı mutex'i kullanır).
 *  2. Grafik indirgeme (graph reduction): Bloke olmayan (çalışan/uyuyan) iş
 *     parçacıkları "aktif" sayılır. Bekleme koşulunu aktif bir iş parçacığının
 *     karşılayabileceği her bloke iş parçacığı da aktif kabul edilir; küme
 *     değişmeyene kadar tekrarlanır. Geriye kalanlar hiçbir zaman kendiliğinden
 *     uyanamayacak iş parçacıklarıdır.
 *  3. Kalan kümede yinelemeli DFS (beyaz/gri/siyah renkleme) ile geri kenar
 *     aranır. Geri kenar döngüsel beklemeyi (circular wait) verir ve şu
 *     biçimde raporlanır: "C1 -> R_B -> C2 -> R_A -> C1".
 *  4. Yalnızca kilit kenarlarından oluşan döngüler kesindir: sync_wrapper.c
 *     kancaları kilidin iç mutex'i altında çağırdığından RAG her an tutarlıdır.
 *     Tampon kenarı içeren aday döngüler ise kısa bir doğrulama beklemesinden
 *     sonra aynı bekleme dönemleriyle (block_start_ms) yeniden görülürse
 *     raporlanır; sinyal almış ama henüz uyanmamış iş parçacıkları yanlış alarm
 *     üretmez.
 *  5. Yeni kilitlenme [KILITLENME] olarak loglanır ve metrics.h'ye bildirilir.
 *     Aynı kilitlenme sürdükçe tekrar yazılmaz (last_cycle_active); kurban geri
 *     çekildiğinde bayrak sıfırlanır, böylece Deney 3'te yeniden oluşan her
 *     kilitlenme ayrı sayılır.
 *  6. Kurtarma (--recover) açıksa döngüdeki kilit bekleyenlerinden en az kilit
 *     tutan (eşitlikte en son beklemeye başlayan) iş parçacığı kurban seçilir:
 *     is_victim = true yapılır, beklediği kilit dd->mtx bırakıldıktan sonra
 *     sync_lock_wake_all() ile uyandırılır ve sync_lock_acquire() OS_ERR_ABORTED
 *     döner. Tampon beklemeleri koşul değişkeninde olduğundan bu modül onları
 *     uyandıramaz; tampon düzeyindeki kilitlenmeler yalnızca raporlanır.
 *
 * Kilit Sıralaması:
 *  - Kancalar dışarıdan (internal_mtx / cond_mtx tutulurken) çağrılabilir; bu
 *    modül dd->mtx'i tutarken başka hiçbir modülün kilidini almaz. Log, metrik
 *    ve kurtarma uyandırması daima dd->mtx bırakıldıktan sonra yapılır.
 */

#include "deadlock.h"
#include "sync_wrapper.h"
#include "metrics.h"
#include "logger.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ============================================================================
 * Sabitler ve Dahili Veri Yapıları
 * ============================================================================ */

/** scan_interval_ms = 0 verildiğinde kullanılan varsayılan tarama periyodu (ms) */
#define DL_DEFAULT_SCAN_MS          50U
/** İzleyici uykusunun bölündüğü dilim: durdurma isteğine hızlı tepki için (ms) */
#define DL_SLEEP_SLICE_MS           10U
/** Tampon kenarı içeren aday döngü için doğrulama beklemesi (ms) */
#define DL_BUFFER_CONFIRM_MS        100U
/** Tampon bloke analizinin en sık loglanma aralığı (ms) */
#define DL_ANALYSIS_LOG_PERIOD_MS   1000.0
/** Tampon bloke analizine girmek için gereken en kısa bloke süresi (ms) */
#define DL_ANALYSIS_MIN_BLOCK_MS    100.0
/** Geçersiz / boş indeks değeri */
#define DL_NONE                     (-1)

/** DFS düğüm renkleri: beyaz = ziyaret edilmedi, gri = yığında, siyah = bitti */
enum { DL_WHITE = 0, DL_GRAY = 1, DL_BLACK = 2 };

/**
 * @struct DlAnalysis
 * @brief Tek bir anlık görüntü üzerinde yapılan indirgeme + DFS analizinin sonucu.
 */
typedef struct {
    bool in_set[MAX_THREADS];   /**< İndirgeme sonrası kendiliğinden uyanamayan bloke iş parçacıkları */
    int  set_size;              /**< Bu kümedeki iş parçacığı sayısı */
    int  cycle[MAX_THREADS];    /**< Döngüdeki iş parçacıklarının dizi indeksleri (sıralı) */
    int  cycle_len;             /**< Döngü uzunluğu (0: döngü yok) */
    bool cycle_has_buffer;      /**< Döngüde en az bir tampon beklemesi var mı */
} DlAnalysis;

/**
 * @struct DlEpisode
 * @brief Doğrulama için bir iş parçacığının bekleme döneminin özeti.
 */
typedef struct {
    int              idx;         /**< threads[] dizi indeksi */
    ThreadWaitStatus state;       /**< Bekleme durumu */
    int              resource_id; /**< Beklenen kilit (yoksa -1) */
    int              buffer_id;   /**< Beklenen tampon (yoksa -1) */
    double           start_ms;    /**< Bekleme döneminin başlangıcı */
} DlEpisode;

/* ============================================================================
 * Dahili Yardımcılar: Kayıt Tabloları
 * ============================================================================ */

/**
 * @brief Detektörün başlatılmış olup olmadığını denetler.
 *
 * initialized alanı yalnızca deadlock_init() / deadlock_destroy() içinde
 * değiştirilir; bu çağrılar iş parçacıkları çalışırken yapılmamalıdır.
 */
static bool dl_usable(const DeadlockDetector *dd) {
    return dd != NULL && dd->initialized;
}

/**
 * @brief İş parçacığı düğümünü varsayılan (bloke değil, kaynaksız) duruma getirir.
 */
static void dl_reset_thread(TrackedThread *t, int thread_id) {
    memset(t, 0, sizeof(*t));
    t->id                  = thread_id;
    t->role                = THREAD_ROLE_CONSUMER; /* Bilinmiyorsa tüketici varsayılır */
    t->state               = TSTATE_RUNNING;
    t->waiting_resource_id = DL_NONE;
    t->waiting_buffer_id   = DL_NONE;
    t->in_buffer_id        = DL_NONE;
    t->out_buffer_id       = DL_NONE;
    t->block_start_ms      = 0.0;
    t->is_victim           = false;
    (void)snprintf(t->name, sizeof(t->name), "T%d", thread_id);
}

/**
 * @brief İş parçacığının threads[] dizisindeki indeksini bulur. dd->mtx tutulmalı.
 *
 * İş parçacıkları genellikle 0..n-1 sırasıyla kaydedildiğinden önce doğrudan
 * indeks denenir; olmazsa doğrusal arama yapılır.
 *
 * @return Dizi indeksi veya bulunamazsa -1.
 */
static int dl_find_thread(const DeadlockDetector *dd, int thread_id) {
    if (thread_id < 0) {
        return DL_NONE;
    }
    if (thread_id < dd->thread_count && dd->threads[thread_id].id == thread_id) {
        return thread_id;
    }
    for (int i = 0; i < dd->thread_count; i++) {
        if (dd->threads[i].id == thread_id) {
            return i;
        }
    }
    return DL_NONE;
}

/**
 * @brief İş parçacığını bulur; kayıtlı değilse varsayılan adla ("T<id>") ekler.
 *        Kayıt unutulsa bile kancaların grafiği beslemeye devam etmesini sağlar.
 *        dd->mtx tutulmalı.
 *
 * @return Dizi indeksi veya tablo doluysa / indeks geçersizse -1.
 */
static int dl_thread_slot(DeadlockDetector *dd, int thread_id) {
    int idx = dl_find_thread(dd, thread_id);
    if (idx >= 0 || thread_id < 0 || dd->thread_count >= MAX_THREADS) {
        return idx;
    }
    idx = dd->thread_count++;
    dl_reset_thread(&dd->threads[idx], thread_id);
    return idx;
}

/**
 * @brief Kaynağı (indeks + tür) çiftiyle bulur. dd->mtx tutulmalı.
 *
 * Kilit ve tampon indeksleri ayrı numaralandırılabildiği için (R_A = 0 ve
 * tampon A = 0 aynı anda olabilir) arama her zaman türle birlikte yapılır.
 */
static int dl_find_resource(const DeadlockDetector *dd, int resource_id, ResourceKind kind) {
    if (resource_id < 0) {
        return DL_NONE;
    }
    for (int i = 0; i < dd->resource_count; i++) {
        if (dd->resources[i].id == resource_id && dd->resources[i].kind == kind) {
            return i;
        }
    }
    return DL_NONE;
}

/**
 * @brief Kaynağı bulur; kayıtlı değilse varsayılan adla ekler. dd->mtx tutulmalı.
 */
static int dl_resource_slot(DeadlockDetector *dd, int resource_id, ResourceKind kind) {
    int idx = dl_find_resource(dd, resource_id, kind);
    if (idx >= 0 || resource_id < 0 || dd->resource_count >= MAX_RESOURCES) {
        return idx;
    }
    idx = dd->resource_count++;
    TrackedResource *r = &dd->resources[idx];
    memset(r, 0, sizeof(*r));
    r->id              = resource_id;
    r->kind            = kind;
    r->owner_thread_id = DL_NONE;
    r->lock_ref        = NULL;
    if (kind == RES_KIND_LOCK) {
        (void)snprintf(r->name, sizeof(r->name), "R%d", resource_id);
    } else {
        (void)snprintf(r->name, sizeof(r->name), "Tampon%d", resource_id);
    }
    return idx;
}

/** @brief İş parçacığının bir kilit veya tampon nedeniyle bloke olup olmadığı */
static bool dl_is_blocked(const TrackedThread *t) {
    return t->state != TSTATE_RUNNING;
}

/**
 * @brief Kaynağın anlık bekleyen sayacını bir azaltır (sıfırın altına inmez).
 */
static void dl_dec_waiters(DeadlockDetector *dd, int resource_id, ResourceKind kind) {
    int r = dl_find_resource(dd, resource_id, kind);
    if (r >= 0 && dd->resources[r].current_waiters > 0U) {
        dd->resources[r].current_waiters--;
    }
}

/**
 * @brief İş parçacığının mevcut bekleme kenarını (kilit veya tampon) kaldırır
 *        ve onu "çalışıyor" durumuna döndürür. dd->mtx tutulmalı.
 */
static void dl_clear_wait(DeadlockDetector *dd, TrackedThread *t) {
    if (t->state == TSTATE_WAIT_LOCK) {
        dl_dec_waiters(dd, t->waiting_resource_id, RES_KIND_LOCK);
    } else if (t->state == TSTATE_WAIT_BUFFER_FULL || t->state == TSTATE_WAIT_BUFFER_EMPTY) {
        dl_dec_waiters(dd, t->waiting_buffer_id, RES_KIND_BUFFER);
    }
    t->state               = TSTATE_RUNNING;
    t->waiting_resource_id = DL_NONE;
    t->waiting_buffer_id   = DL_NONE;
    t->block_start_ms      = 0.0;
}

/** @brief Belirtilen iş parçacığının elinde tuttuğu kilit sayısı. dd->mtx tutulmalı. */
static int dl_count_held_locks(const DeadlockDetector *dd, int thread_id) {
    int held = 0;
    for (int i = 0; i < dd->resource_count; i++) {
        if (dd->resources[i].kind == RES_KIND_LOCK &&
            dd->resources[i].owner_thread_id == thread_id) {
            held++;
        }
    }
    return held;
}

/** @brief Tüm kilit kaynaklarındaki toplam çekişme sayısı. dd->mtx tutulmalı. */
static unsigned long dl_total_contention(const DeadlockDetector *dd) {
    unsigned long total = 0UL;
    for (int i = 0; i < dd->resource_count; i++) {
        if (dd->resources[i].kind == RES_KIND_LOCK) {
            total += dd->resources[i].contention_count;
        }
    }
    return total;
}

/* ============================================================================
 * Dahili Yardımcılar: Metin Oluşturma
 * ============================================================================ */

/**
 * @brief Sınırlı tampona printf biçiminde ekleme yapar; sığmazsa sonu "..." olur.
 */
static void dl_append(char *dst, size_t cap, const char *fmt, ...) {
    if (dst == NULL || cap < 4U) {
        return;
    }
    size_t len = strlen(dst);
    if (len + 1U >= cap) {
        return; /* Tampon zaten dolu (önceki eklemede kesilmiş) */
    }

    va_list ap;
    va_start(ap, fmt);
    int written = vsnprintf(dst + len, cap - len, fmt, ap);
    va_end(ap);

    if (written < 0) {
        dst[len] = '\0';
    } else if ((size_t)written >= cap - len) {
        /* Metin kesildi: okuyucuya eksik olduğunu belirtmek için "..." ile bitir */
        memcpy(dst + cap - 4U, "...", 4U);
    }
}

/**
 * @brief Tampon indeksinden okunabilir tampon adı üretir. dd->mtx tutulmalı.
 *
 * Öncelik: (1) RES_KIND_BUFFER olarak kaydedilmiş ad, (2) aynı indeksli
 * "R_<ad>" kilidinden türetilen ad (buffer.c kilidi "R_" + tampon adı olarak
 * adlandırır), (3) "Tampon<indeks>".
 */
static void dl_buffer_name(const DeadlockDetector *dd, int buffer_id, char *out, size_t cap) {
    int r = dl_find_resource(dd, buffer_id, RES_KIND_BUFFER);
    if (r >= 0) {
        (void)snprintf(out, cap, "%s", dd->resources[r].name);
        return;
    }
    r = dl_find_resource(dd, buffer_id, RES_KIND_LOCK);
    if (r >= 0 && strncmp(dd->resources[r].name, "R_", 2U) == 0 &&
        dd->resources[r].name[2] != '\0') {
        (void)snprintf(out, cap, "%s", dd->resources[r].name + 2);
        return;
    }
    (void)snprintf(out, cap, "Tampon%d", buffer_id);
}

/**
 * @brief İş parçacığının neyi beklediğini metne çevirir. dd->mtx tutulmalı.
 *
 * @param cycle_style true: döngü zinciri biçimi ("A(dolu)"),
 *                    false: bloke listesi biçimi ("A dolu").
 */
static void dl_wait_label(const DeadlockDetector *dd,
                          const TrackedThread *t,
                          bool cycle_style,
                          char *out,
                          size_t cap) {
    char bname[MAX_NAME_LEN];

    switch (t->state) {
    case TSTATE_WAIT_LOCK: {
        int r = dl_find_resource(dd, t->waiting_resource_id, RES_KIND_LOCK);
        if (r >= 0) {
            (void)snprintf(out, cap, "%s", dd->resources[r].name);
        } else {
            (void)snprintf(out, cap, "R%d", t->waiting_resource_id);
        }
        break;
    }
    case TSTATE_WAIT_BUFFER_FULL:
        dl_buffer_name(dd, t->waiting_buffer_id, bname, sizeof(bname));
        (void)snprintf(out, cap, cycle_style ? "%s(dolu)" : "%s dolu", bname);
        break;
    case TSTATE_WAIT_BUFFER_EMPTY:
        dl_buffer_name(dd, t->waiting_buffer_id, bname, sizeof(bname));
        (void)snprintf(out, cap, cycle_style ? "%s(bos)" : "%s bos", bname);
        break;
    case TSTATE_RUNNING:
    default:
        (void)snprintf(out, cap, "-");
        break;
    }
}

/**
 * @brief O an bloke olan tüm iş parçacıklarını "C1(R_B, 120 ms), P1(A dolu, 35 ms)"
 *        biçiminde özetler. dd->mtx tutulmalı.
 */
static void dl_describe_blocked(const DeadlockDetector *dd, double now_ms, char *out, size_t cap) {
    char label[2 * MAX_NAME_LEN];
    int  count = 0;

    out[0] = '\0';
    for (int i = 0; i < dd->thread_count; i++) {
        const TrackedThread *t = &dd->threads[i];
        if (!dl_is_blocked(t)) {
            continue;
        }
        double blocked_ms = now_ms - t->block_start_ms;
        if (blocked_ms < 0.0) {
            blocked_ms = 0.0;
        }
        dl_wait_label(dd, t, false, label, sizeof(label));
        dl_append(out, cap, "%s%s(%s, %.0f ms)", (count > 0) ? ", " : "",
                  t->name, label, blocked_ms);
        count++;
    }
    if (count == 0) {
        (void)snprintf(out, cap, "yok");
    }
}

/**
 * @brief Bulunan döngüyü "C1 -> R_B -> C2 -> R_A -> C1" biçiminde yazar. dd->mtx tutulmalı.
 */
static void dl_describe_cycle(const DeadlockDetector *dd, const DlAnalysis *a, char *out, size_t cap) {
    char label[2 * MAX_NAME_LEN];

    out[0] = '\0';
    if (a->cycle_len <= 0) {
        return;
    }
    for (int k = 0; k < a->cycle_len; k++) {
        const TrackedThread *t = &dd->threads[a->cycle[k]];
        dl_wait_label(dd, t, true, label, sizeof(label));
        dl_append(out, cap, "%s -> %s -> ", t->name, label);
    }
    dl_append(out, cap, "%s", dd->threads[a->cycle[0]].name);
}

/* ============================================================================
 * Dahili Yardımcılar: WFG, İndirgeme ve DFS Döngü Tespiti
 * ============================================================================ */

/**
 * @brief WFG'de u düğümünün bir sonraki ardılını (beklediği iş parçacığını) döner.
 *        dd->mtx tutulmalı.
 *
 * Ardıllar grafiğe ayrıca kopyalanmadan, RAG'dan anında türetilir:
 *  - Kilit bekleyen   -> kilidin sahibi (tek ardıl, VE beklemesi),
 *  - Dolu tampon      -> o tampondan tüketen iş parçacıkları (VEYA beklemesi),
 *  - Boş tampon       -> o tampona üreten iş parçacıkları (VEYA beklemesi).
 *
 * @param cursor Aramanın kaldığı yer (ilk çağrıda 0 olmalı).
 * @return Ardılın dizi indeksi veya ardıl kalmadıysa -1.
 */
static int dl_next_successor(const DeadlockDetector *dd, int u, int *cursor) {
    const TrackedThread *t = &dd->threads[u];

    switch (t->state) {
    case TSTATE_WAIT_LOCK: {
        if (*cursor > 0) {
            return DL_NONE;
        }
        *cursor = 1;
        int r = dl_find_resource(dd, t->waiting_resource_id, RES_KIND_LOCK);
        if (r < 0 || dd->resources[r].owner_thread_id < 0) {
            return DL_NONE; /* Kilit boş: bekleme kendiliğinden biter */
        }
        return dl_find_thread(dd, dd->resources[r].owner_thread_id);
    }
    case TSTATE_WAIT_BUFFER_FULL:
    case TSTATE_WAIT_BUFFER_EMPTY: {
        bool waits_full = (t->state == TSTATE_WAIT_BUFFER_FULL);
        while (*cursor < dd->thread_count) {
            int j = (*cursor)++;
            if (j == u) {
                continue;
            }
            const TrackedThread *c = &dd->threads[j];
            int link = waits_full ? c->in_buffer_id : c->out_buffer_id;
            if (link >= 0 && link == t->waiting_buffer_id) {
                return j;
            }
        }
        return DL_NONE;
    }
    case TSTATE_RUNNING:
    default:
        return DL_NONE;
    }
}

/**
 * @brief Bloke i düğümünün, kümede olmayan (aktif) bir iş parçacığı tarafından
 *        kurtarılıp kurtarılamayacağını belirler. dd->mtx tutulmalı.
 */
static bool dl_can_be_released(const DeadlockDetector *dd, const bool *in_set, int i) {
    int cursor = 0;
    int j;

    if (dd->threads[i].state == TSTATE_WAIT_LOCK) {
        /* VE beklemesi: tek kurtarıcı kilidin sahibidir */
        j = dl_next_successor(dd, i, &cursor);
        return (j < 0) || !in_set[j];
    }
    /* VEYA beklemesi: adaylardan biri aktifse yeter; hiç aday yoksa asla uyanamaz */
    while ((j = dl_next_successor(dd, i, &cursor)) >= 0) {
        if (!in_set[j]) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Döngüyü en küçük iş parçacığı kimliğiyle başlayacak şekilde döndürür
 *        (aynı döngü her seferinde aynı metinle raporlansın diye).
 */
static void dl_rotate_cycle(const DeadlockDetector *dd, DlAnalysis *a) {
    int start = 0;
    for (int k = 1; k < a->cycle_len; k++) {
        if (dd->threads[a->cycle[k]].id < dd->threads[a->cycle[start]].id) {
            start = k;
        }
    }
    if (start == 0) {
        return;
    }
    int rotated[MAX_THREADS];
    for (int k = 0; k < a->cycle_len; k++) {
        rotated[k] = a->cycle[(start + k) % a->cycle_len];
    }
    memcpy(a->cycle, rotated, (size_t)a->cycle_len * sizeof(int));
}

/**
 * @brief İndirgenmiş kümede yinelemeli (özyinelemesiz) DFS ile bir döngü arar.
 *        dd->mtx tutulmalı.
 *
 * Gri (yığında) bir düğüme giden kenar geri kenardır ve döngüyü kapatır;
 * döngü, yığında o düğümden en üste kadar olan yoldur.
 */
static void dl_find_cycle(const DeadlockDetector *dd, DlAnalysis *a) {
    int color[MAX_THREADS];
    int cursor[MAX_THREADS];
    int stack[MAX_THREADS];
    const int n = dd->thread_count;

    for (int i = 0; i < n; i++) {
        color[i]  = DL_WHITE;
        cursor[i] = 0;
    }
    a->cycle_len        = 0;
    a->cycle_has_buffer = false;

    for (int s = 0; s < n; s++) {
        if (!a->in_set[s] || color[s] != DL_WHITE) {
            continue;
        }
        int top = 0;
        stack[0] = s;
        color[s] = DL_GRAY;

        while (top >= 0) {
            int u = stack[top];
            int v = dl_next_successor(dd, u, &cursor[u]);
            if (v < 0) {
                color[u] = DL_BLACK; /* Tüm ardıllar işlendi: yığından çıkar */
                top--;
                continue;
            }
            if (!a->in_set[v]) {
                continue; /* Aktif düğüm döngüye giremez */
            }
            if (color[v] == DL_GRAY) {
                /* Geri kenar u -> v: döngü yığında v'den u'ya kadardır */
                int pos = top;
                while (pos > 0 && stack[pos] != v) {
                    pos--;
                }
                for (int k = pos; k <= top; k++) {
                    a->cycle[a->cycle_len++] = stack[k];
                }
                for (int k = 0; k < a->cycle_len; k++) {
                    if (dd->threads[a->cycle[k]].state != TSTATE_WAIT_LOCK) {
                        a->cycle_has_buffer = true;
                    }
                }
                dl_rotate_cycle(dd, a);
                return;
            }
            if (color[v] == DL_WHITE) {
                color[v]     = DL_GRAY;
                stack[++top] = v;
            }
        }
    }
}

/**
 * @brief Güncel RAG/WFG üzerinde indirgeme + DFS analizini yapar. dd->mtx tutulmalı.
 */
static void dl_analyze(const DeadlockDetector *dd, DlAnalysis *a) {
    const int n = dd->thread_count;

    memset(a, 0, sizeof(*a));
    for (int i = 0; i < n; i++) {
        a->in_set[i] = dl_is_blocked(&dd->threads[i]);
    }

    /* Grafik indirgeme: aktif bir iş parçacığınca kurtarılabilenleri kümeden çıkar */
    bool changed = true;
    while (changed) {
        changed = false;
        for (int i = 0; i < n; i++) {
            if (a->in_set[i] && dl_can_be_released(dd, a->in_set, i)) {
                a->in_set[i] = false;
                changed      = true;
            }
        }
    }

    for (int i = 0; i < n; i++) {
        if (a->in_set[i]) {
            a->set_size++;
        }
    }
    if (a->set_size > 0) {
        dl_find_cycle(dd, a);
    }
}

/** @brief Döngü üyelerinin bekleme dönemlerini doğrulama için saklar. dd->mtx tutulmalı. */
static int dl_capture_episodes(const DeadlockDetector *dd, const DlAnalysis *a, DlEpisode *ep) {
    for (int k = 0; k < a->cycle_len; k++) {
        const TrackedThread *t = &dd->threads[a->cycle[k]];
        ep[k].idx         = a->cycle[k];
        ep[k].state       = t->state;
        ep[k].resource_id = t->waiting_resource_id;
        ep[k].buffer_id   = t->waiting_buffer_id;
        ep[k].start_ms    = t->block_start_ms;
    }
    return a->cycle_len;
}

/**
 * @brief Önceki döngü üyelerinin hâlâ aynı bekleme döneminde ve kurtarılamaz
 *        kümede olup olmadığını denetler. dd->mtx tutulmalı.
 */
static bool dl_episodes_unchanged(const DeadlockDetector *dd,
                                  const DlAnalysis *a,
                                  const DlEpisode *ep,
                                  int count) {
    if (a->cycle_len <= 0 || count <= 0) {
        return false;
    }
    for (int k = 0; k < count; k++) {
        int i = ep[k].idx;
        if (i >= dd->thread_count || !a->in_set[i]) {
            return false;
        }
        const TrackedThread *t = &dd->threads[i];
        if (t->state != ep[k].state ||
            t->waiting_resource_id != ep[k].resource_id ||
            t->waiting_buffer_id != ep[k].buffer_id ||
            t->block_start_ms != ep[k].start_ms) {
            return false; /* İş parçacığı uyanmış ve yeniden beklemeye girmiş */
        }
    }
    return true;
}

/* ============================================================================
 * Dahili Yardımcılar: Kurtarma (Victim) Seçimi
 * ============================================================================ */

/** @brief Kilit bekleyen iş parçacığının beklediği SyncLock adresi. dd->mtx tutulmalı. */
static struct SyncLock *dl_waited_lock_ref(const DeadlockDetector *dd, int idx) {
    const TrackedThread *t = &dd->threads[idx];
    if (t->state != TSTATE_WAIT_LOCK) {
        return NULL;
    }
    int r = dl_find_resource(dd, t->waiting_resource_id, RES_KIND_LOCK);
    return (r >= 0) ? dd->resources[r].lock_ref : NULL;
}

/** @brief Kurtarılamaz kümede kurtarması süren (is_victim == true) bir kurban var mı */
static int dl_pending_victim(const DeadlockDetector *dd, const DlAnalysis *a) {
    for (int i = 0; i < dd->thread_count; i++) {
        if (a->in_set[i] && dd->threads[i].is_victim) {
            return i;
        }
    }
    return DL_NONE;
}

/**
 * @brief Döngüden kurban seçer. dd->mtx tutulmalı.
 *
 * Yalnızca bir SyncLock üzerinde bekleyen (uyandırılabilen) üyeler adaydır.
 * Ölçüt: (1) en az kilit tutan (geri alma maliyeti en düşük),
 *        (2) eşitlikte en son beklemeye başlayan (en az bekleme emeği kaybolan),
 *        (3) yine eşitlikte en büyük kimlik.
 */
static int dl_choose_victim(const DeadlockDetector *dd, const DlAnalysis *a) {
    int    best       = DL_NONE;
    int    best_held  = 0;
    double best_start = 0.0;

    for (int k = 0; k < a->cycle_len; k++) {
        int idx = a->cycle[k];
        const TrackedThread *t = &dd->threads[idx];
        if (dl_waited_lock_ref(dd, idx) == NULL) {
            continue;
        }
        int held = dl_count_held_locks(dd, t->id);
        bool better = false;
        if (best < 0 || held < best_held) {
            better = true;
        } else if (held == best_held) {
            if (t->block_start_ms > best_start) {
                better = true;
            } else if (!(t->block_start_ms < best_start) && t->id > dd->threads[best].id) {
                better = true;
            }
        }
        if (better) {
            best       = idx;
            best_held  = held;
            best_start = t->block_start_ms;
        }
    }
    return best;
}

/** @brief Raporu "kilitlenme yok" başlangıç durumuna getirir. */
static void dl_report_clear(DeadlockReport *rep) {
    memset(rep, 0, sizeof(*rep));
    rep->detected         = false;
    rep->cycle_length     = 0;
    rep->victim_thread_id = DL_NONE;
    (void)snprintf(rep->blocked_threads_desc, sizeof(rep->blocked_threads_desc), "yok");
}

/* ============================================================================
 * Dahili Yardımcılar: Tampon Düzeyi Analiz (Deney 5)
 * ============================================================================ */

/**
 * @brief Zincirli iş parçacıklarının (in -> out) oluşturduğu tampon bağımlılık
 *        grafiğinde döngü arar ("A -> B -> A"). dd->mtx tutulmalı.
 *
 * @return Döngü varsa true ve out içinde döngü metni.
 */
static bool dl_buffer_topology_cycle(const DeadlockDetector *dd, char *out, size_t cap) {
    bool adj[MAX_BUFFERS][MAX_BUFFERS];
    bool used[MAX_BUFFERS];
    int  color[MAX_BUFFERS];
    int  cursor[MAX_BUFFERS];
    int  stack[MAX_BUFFERS];
    char name[MAX_NAME_LEN];

    memset(adj, 0, sizeof(adj));
    for (int b = 0; b < MAX_BUFFERS; b++) {
        used[b]   = false;
        color[b]  = DL_WHITE;
        cursor[b] = 0;
    }
    for (int i = 0; i < dd->thread_count; i++) {
        int in  = dd->threads[i].in_buffer_id;
        int out_b = dd->threads[i].out_buffer_id;
        if (in >= 0 && in < MAX_BUFFERS && out_b >= 0 && out_b < MAX_BUFFERS && in != out_b) {
            adj[in][out_b] = true;
            used[in]       = true;
            used[out_b]    = true;
        }
    }

    out[0] = '\0';
    for (int s = 0; s < MAX_BUFFERS; s++) {
        if (!used[s] || color[s] != DL_WHITE) {
            continue;
        }
        int top = 0;
        stack[0] = s;
        color[s] = DL_GRAY;
        while (top >= 0) {
            int u = stack[top];
            int v = DL_NONE;
            while (cursor[u] < MAX_BUFFERS) {
                int c = cursor[u]++;
                if (adj[u][c]) {
                    v = c;
                    break;
                }
            }
            if (v < 0) {
                color[u] = DL_BLACK;
                top--;
                continue;
            }
            if (color[v] == DL_GRAY) {
                int pos = top;
                while (pos > 0 && stack[pos] != v) {
                    pos--;
                }
                for (int k = pos; k <= top; k++) {
                    dl_buffer_name(dd, stack[k], name, sizeof(name));
                    dl_append(out, cap, "%s -> ", name);
                }
                dl_buffer_name(dd, v, name, sizeof(name));
                dl_append(out, cap, "%s", name);
                return true;
            }
            if (color[v] == DL_WHITE) {
                color[v]     = DL_GRAY;
                stack[++top] = v;
            }
        }
    }
    return false;
}

/**
 * @brief Deney 5 için tampon düzeyinde bloke analizini loglar (yalnızca izleyici).
 *
 * Tampon bağımlılık grafiğinde döngü varsa ve en az bir iş parçacığı bir
 * tamponda DL_ANALYSIS_MIN_BLOCK_MS'den uzun süredir bloke ise her tampon için
 * dolu/boş bekleyen sayısını ve en uzun bloke süresini tek satırda yazar.
 *
 * @return Satır loglandıysa true.
 */
static bool dl_log_buffer_analysis(DeadlockDetector *dd, bool deadlock_active) {
    char         topo[MAX_LINE_LEN];
    char         line[MAX_LINE_LEN];
    char         bname[MAX_NAME_LEN];
    unsigned int full_cnt[MAX_BUFFERS];
    unsigned int empty_cnt[MAX_BUFFERS];
    double       full_max[MAX_BUFFERS];
    double       empty_max[MAX_BUFFERS];
    bool         any_long = false;
    double       now_ms   = get_monotonic_ms();

    for (int b = 0; b < MAX_BUFFERS; b++) {
        full_cnt[b]  = 0U;
        empty_cnt[b] = 0U;
        full_max[b]  = 0.0;
        empty_max[b] = 0.0;
    }

    pthread_mutex_lock(&dd->mtx);
    if (!dl_buffer_topology_cycle(dd, topo, sizeof(topo))) {
        pthread_mutex_unlock(&dd->mtx);
        return false;
    }
    for (int i = 0; i < dd->thread_count; i++) {
        const TrackedThread *t = &dd->threads[i];
        int b = t->waiting_buffer_id;
        if ((t->state != TSTATE_WAIT_BUFFER_FULL && t->state != TSTATE_WAIT_BUFFER_EMPTY) ||
            b < 0 || b >= MAX_BUFFERS) {
            continue;
        }
        double blocked_ms = now_ms - t->block_start_ms;
        if (blocked_ms < 0.0) {
            blocked_ms = 0.0;
        }
        if (blocked_ms >= DL_ANALYSIS_MIN_BLOCK_MS) {
            any_long = true;
        }
        if (t->state == TSTATE_WAIT_BUFFER_FULL) {
            full_cnt[b]++;
            if (blocked_ms > full_max[b]) {
                full_max[b] = blocked_ms;
            }
        } else {
            empty_cnt[b]++;
            if (blocked_ms > empty_max[b]) {
                empty_max[b] = blocked_ms;
            }
        }
    }
    if (!any_long) {
        pthread_mutex_unlock(&dd->mtx);
        return false;
    }

    /* Yalnızca bekleyeni olan tampon/yön çiftleri yazılır: "A dolu bekleyen=2 (en uzun 410 ms)" */
    int items = 0;
    line[0] = '\0';
    dl_append(line, sizeof(line), "Tampon bloke analizi (dongusel bagimlilik: %s):", topo);
    for (int b = 0; b < MAX_BUFFERS; b++) {
        if (full_cnt[b] == 0U && empty_cnt[b] == 0U) {
            continue;
        }
        dl_buffer_name(dd, b, bname, sizeof(bname));
        if (full_cnt[b] > 0U) {
            dl_append(line, sizeof(line), "%s %s dolu bekleyen=%u (en uzun %.0f ms)",
                      (items > 0) ? "," : "", bname, full_cnt[b], full_max[b]);
            items++;
        }
        if (empty_cnt[b] > 0U) {
            dl_append(line, sizeof(line), "%s %s bos bekleyen=%u (en uzun %.0f ms)",
                      (items > 0) ? "," : "", bname, empty_cnt[b], empty_max[b]);
            items++;
        }
    }
    dl_append(line, sizeof(line), "; kilitlenme: %s",
              deadlock_active ? "VAR" : "yok (aktif is parcaciklari zinciri kirabiliyor)");
    pthread_mutex_unlock(&dd->mtx);

    logger_log(LOG_BILGI, "%s", line);
    return true;
}

/* ============================================================================
 * Modül Yaşam Döngüsü ve Kayıt
 * ============================================================================ */

OsStatus deadlock_init(DeadlockDetector *dd,
                       struct MetricsCollector *mc,
                       bool recover_enabled,
                       unsigned int scan_interval_ms) {
    OS_CHECK_NULL(dd);

    /* Yapının tüm alanlarını temiz başlangıç durumuna sıfırla */
    memset(dd, 0, sizeof(*dd));

    int rc = pthread_mutex_init(&dd->mtx, NULL);
    if (rc != 0) {
        fprintf(stderr,
                "[HATA] deadlock_init: Grafik mutex'i olusturulamadi (hata kodu: %d).\n",
                rc);
        return OS_ERR_SYNC;
    }

    dd->monitor_running          = false;
    dd->stop_requested           = false;
    dd->recover_enabled          = recover_enabled;
    dd->scan_interval_ms         = (scan_interval_ms == 0U) ? DL_DEFAULT_SCAN_MS : scan_interval_ms;
    dd->thread_count             = 0;
    dd->resource_count           = 0;
    dd->total_deadlocks_detected = 0UL;
    dd->last_cycle_active        = false;
    dd->metrics                  = mc;
    dd->initialized              = true;
    return OS_OK;
}

void deadlock_destroy(DeadlockDetector *dd) {
    if (!dl_usable(dd)) {
        return;
    }

    /* Önce arka plan izleyicisini durdur (çalışıyorsa) */
    deadlock_stop_monitor(dd);

    pthread_mutex_lock(&dd->mtx);
    dd->initialized = false;
    pthread_mutex_unlock(&dd->mtx);

    /* Tablolar sabit boyutlu diziler olduğundan serbest bırakılacak heap belleği yoktur */
    pthread_mutex_destroy(&dd->mtx);
    dd->thread_count   = 0;
    dd->resource_count = 0;
    dd->metrics        = NULL;
}

OsStatus deadlock_register_thread(DeadlockDetector *dd,
                                  int thread_id,
                                  const char *name,
                                  ThreadRole role,
                                  int in_buf_id,
                                  int out_buf_id) {
    OS_CHECK_NULL(dd);
    if (!dd->initialized || thread_id < 0) {
        return OS_ERR_INVALID_ARG;
    }

    pthread_mutex_lock(&dd->mtx);
    int idx = dl_find_thread(dd, thread_id);
    if (idx < 0) {
        if (dd->thread_count >= MAX_THREADS) {
            pthread_mutex_unlock(&dd->mtx);
            fprintf(stderr,
                    "[HATA] deadlock_register_thread: En fazla %d is parcacigi izlenebilir.\n",
                    MAX_THREADS);
            return OS_ERR_LIMIT;
        }
        idx = dd->thread_count++;
        dl_reset_thread(&dd->threads[idx], thread_id);
    }

    /* Kayıt idempotenttir: var olan düğümün yalnızca tanım alanları güncellenir */
    TrackedThread *t = &dd->threads[idx];
    if (name != NULL && name[0] != '\0') {
        str_copy_safe(t->name, sizeof(t->name), name);
    }
    t->role          = role;
    t->in_buffer_id  = (in_buf_id >= 0) ? in_buf_id : DL_NONE;
    t->out_buffer_id = (out_buf_id >= 0) ? out_buf_id : DL_NONE;
    pthread_mutex_unlock(&dd->mtx);
    return OS_OK;
}

OsStatus deadlock_register_resource(DeadlockDetector *dd,
                                    int resource_id,
                                    const char *name,
                                    ResourceKind kind,
                                    struct SyncLock *lock_ref) {
    OS_CHECK_NULL(dd);
    if (!dd->initialized || resource_id < 0 ||
        (kind != RES_KIND_LOCK && kind != RES_KIND_BUFFER)) {
        return OS_ERR_INVALID_ARG;
    }

    pthread_mutex_lock(&dd->mtx);
    int idx = dl_resource_slot(dd, resource_id, kind);
    if (idx < 0) {
        pthread_mutex_unlock(&dd->mtx);
        fprintf(stderr,
                "[HATA] deadlock_register_resource: En fazla %d kaynak izlenebilir.\n",
                MAX_RESOURCES);
        return OS_ERR_LIMIT;
    }

    /* Kayıt idempotenttir: ad ve kilit adresi verildiyse güncellenir */
    TrackedResource *r = &dd->resources[idx];
    if (name != NULL && name[0] != '\0') {
        str_copy_safe(r->name, sizeof(r->name), name);
    }
    if (lock_ref != NULL) {
        r->lock_ref = lock_ref;
    }
    pthread_mutex_unlock(&dd->mtx);
    return OS_OK;
}

/* ============================================================================
 * Senkronizasyon ve Tampon Olay Kancaları (Hooks)
 * ============================================================================ */

void deadlock_on_lock_wait(DeadlockDetector *dd, int thread_id, int resource_id) {
    if (!dl_usable(dd)) {
        return;
    }
    double now_ms = get_monotonic_ms();

    pthread_mutex_lock(&dd->mtx);
    int ti = dl_thread_slot(dd, thread_id);
    int ri = dl_resource_slot(dd, resource_id, RES_KIND_LOCK);
    if (ti >= 0) {
        TrackedThread *t = &dd->threads[ti];
        bool same_wait = (t->state == TSTATE_WAIT_LOCK && t->waiting_resource_id == resource_id);
        if (!same_wait) {
            /* Önceki (tutarsız kalmış) bekleme kenarını temizle, yeni WAIT kenarını ekle */
            dl_clear_wait(dd, t);
            if (ri >= 0) {
                dd->resources[ri].current_waiters++;
            }
            t->state               = TSTATE_WAIT_LOCK;
            t->waiting_resource_id = resource_id;
            t->block_start_ms      = now_ms;
        }
    }
    pthread_mutex_unlock(&dd->mtx);
}

void deadlock_on_lock_acquired(DeadlockDetector *dd, int thread_id, int resource_id) {
    if (!dl_usable(dd)) {
        return;
    }

    pthread_mutex_lock(&dd->mtx);
    int ti = dl_thread_slot(dd, thread_id);
    int ri = dl_resource_slot(dd, resource_id, RES_KIND_LOCK);
    if (ti >= 0) {
        /* WAIT kenarı kaldırılır; kurbanlık yalnızca o bekleme dönemi için geçerlidir */
        TrackedThread *t = &dd->threads[ti];
        dl_clear_wait(dd, t);
        t->is_victim = false;
    }
    if (ri >= 0) {
        /* HOLD kenarı: kaynak -> iş parçacığı */
        dd->resources[ri].owner_thread_id = thread_id;
    }
    pthread_mutex_unlock(&dd->mtx);
}

void deadlock_on_lock_released(DeadlockDetector *dd, int thread_id, int resource_id) {
    if (!dl_usable(dd)) {
        return;
    }

    pthread_mutex_lock(&dd->mtx);
    int ri = dl_find_resource(dd, resource_id, RES_KIND_LOCK);
    /* Yalnızca gerçek sahip bırakırsa HOLD kenarı silinir */
    if (ri >= 0 && dd->resources[ri].owner_thread_id == thread_id) {
        dd->resources[ri].owner_thread_id = DL_NONE;
    }
    pthread_mutex_unlock(&dd->mtx);
}

void deadlock_on_lock_wait_cancelled(DeadlockDetector *dd, int thread_id, int resource_id) {
    if (!dl_usable(dd)) {
        return;
    }

    pthread_mutex_lock(&dd->mtx);
    int ti = dl_find_thread(dd, thread_id);
    if (ti >= 0) {
        TrackedThread *t = &dd->threads[ti];
        if (t->state == TSTATE_WAIT_LOCK && t->waiting_resource_id == resource_id) {
            dl_clear_wait(dd, t);
        }
        if (t->is_victim) {
            /* Kurban geri çekildi: döngü kırıldı, sonraki kilitlenme yeni sayılır */
            t->is_victim          = false;
            dd->last_cycle_active = false;
        }
    }
    pthread_mutex_unlock(&dd->mtx);
}

void deadlock_on_lock_contention(DeadlockDetector *dd, int resource_id) {
    if (!dl_usable(dd)) {
        return;
    }

    pthread_mutex_lock(&dd->mtx);
    int ri = dl_resource_slot(dd, resource_id, RES_KIND_LOCK);
    if (ri >= 0) {
        dd->resources[ri].contention_count++;
    }
    pthread_mutex_unlock(&dd->mtx);
}

void deadlock_on_buffer_block(DeadlockDetector *dd,
                              int thread_id,
                              int buffer_id,
                              bool waiting_full) {
    if (!dl_usable(dd)) {
        return;
    }
    double now_ms = get_monotonic_ms();

    pthread_mutex_lock(&dd->mtx);
    int ti = dl_thread_slot(dd, thread_id);
    if (ti >= 0) {
        TrackedThread *t = &dd->threads[ti];
        dl_clear_wait(dd, t);
        t->state             = waiting_full ? TSTATE_WAIT_BUFFER_FULL : TSTATE_WAIT_BUFFER_EMPTY;
        t->waiting_buffer_id = (buffer_id >= 0) ? buffer_id : DL_NONE;
        t->block_start_ms    = now_ms;
        /* Tampon kaynak olarak kaydedildiyse anlık bekleyen sayısını da güncelle */
        int ri = dl_find_resource(dd, buffer_id, RES_KIND_BUFFER);
        if (ri >= 0) {
            dd->resources[ri].current_waiters++;
        }
    }
    pthread_mutex_unlock(&dd->mtx);
}

void deadlock_on_buffer_unblock(DeadlockDetector *dd, int thread_id) {
    if (!dl_usable(dd)) {
        return;
    }

    pthread_mutex_lock(&dd->mtx);
    int ti = dl_find_thread(dd, thread_id);
    if (ti >= 0) {
        TrackedThread *t = &dd->threads[ti];
        if (t->state == TSTATE_WAIT_BUFFER_FULL || t->state == TSTATE_WAIT_BUFFER_EMPTY) {
            dl_clear_wait(dd, t);
        }
    }
    pthread_mutex_unlock(&dd->mtx);
}

/* ============================================================================
 * Kurtarma (Victim) Yardımcıları
 * ============================================================================ */

bool deadlock_is_victim(DeadlockDetector *dd, int thread_id) {
    if (!dl_usable(dd)) {
        return false;
    }

    pthread_mutex_lock(&dd->mtx);
    int  ti     = dl_find_thread(dd, thread_id);
    bool victim = (ti >= 0) && dd->threads[ti].is_victim;
    pthread_mutex_unlock(&dd->mtx);
    return victim;
}

void deadlock_clear_victim(DeadlockDetector *dd, int thread_id) {
    if (!dl_usable(dd)) {
        return;
    }

    pthread_mutex_lock(&dd->mtx);
    int ti = dl_find_thread(dd, thread_id);
    if (ti >= 0 && dd->threads[ti].is_victim) {
        dd->threads[ti].is_victim = false;
        dd->last_cycle_active     = false;
    }
    pthread_mutex_unlock(&dd->mtx);
}

/* ============================================================================
 * Tespit ve Arka Plan İzleme
 * ============================================================================ */

OsStatus deadlock_check_now(DeadlockDetector *dd, DeadlockReport *report) {
    DeadlockReport  local_report;
    DeadlockReport *rep = (report != NULL) ? report : &local_report;

    dl_report_clear(rep);
    if (!dl_usable(dd)) {
        return OS_ERR_INVALID_ARG;
    }

    DlAnalysis a;
    pthread_mutex_lock(&dd->mtx);
    dl_analyze(dd, &a);

    /*
     * Tampon kenarı içeren YENİ aday döngü: koşul değişkeninden sinyal almış
     * ama henüz deadlock_on_buffer_unblock() çağıramamış bir iş parçacığı
     * geçici olarak bloke görünebilir. Kısa bir süre bekleyip aynı bekleme
     * dönemlerinin sürdüğünü doğrulamadan raporlama yapılmaz.
     */
    if (a.cycle_len > 0 && a.cycle_has_buffer && !dd->last_cycle_active) {
        DlEpisode ep[MAX_THREADS];
        int       ep_count = dl_capture_episodes(dd, &a, ep);
        pthread_mutex_unlock(&dd->mtx);
        sleep_ms(DL_BUFFER_CONFIRM_MS);
        pthread_mutex_lock(&dd->mtx);
        dl_analyze(dd, &a);
        if (!dl_episodes_unchanged(dd, &a, ep, ep_count)) {
            a.cycle_len = 0; /* Geçici durum: bu turda kilitlenme sayılmaz */
        }
    }

    double now_ms = get_monotonic_ms();
    rep->total_contention = dl_total_contention(dd);
    dl_describe_blocked(dd, now_ms, rep->blocked_threads_desc, sizeof(rep->blocked_threads_desc));

    bool             is_new           = false;
    bool             victim_new       = false;
    bool             no_victim        = false;
    bool             buffer_level     = false;
    unsigned long    deadlock_no      = 0UL;
    int              blocked_in_set   = a.set_size;
    struct SyncLock *wake_ref         = NULL;
    char             victim_name[MAX_NAME_LEN];
    char             victim_res[2 * MAX_NAME_LEN];

    victim_name[0] = '\0';
    victim_res[0]  = '\0';

    if (a.cycle_len > 0) {
        rep->detected     = true;
        rep->cycle_length = a.cycle_len;
        for (int k = 0; k < a.cycle_len; k++) {
            rep->cycle_thread_ids[k] = dd->threads[a.cycle[k]].id;
        }
        dl_describe_cycle(dd, &a, rep->cycle_description, sizeof(rep->cycle_description));
        buffer_level = a.cycle_has_buffer;

        /* Aynı kilitlenme sürüyorsa tekrar sayma / loglama */
        if (!dd->last_cycle_active) {
            is_new                = true;
            dd->last_cycle_active = true;
            dd->total_deadlocks_detected++;
            deadlock_no = dd->total_deadlocks_detected;
        }

        if (dd->recover_enabled) {
            int victim = dl_pending_victim(dd, &a);
            if (victim < 0 && is_new) {
                victim = dl_choose_victim(dd, &a);
                if (victim >= 0) {
                    dd->threads[victim].is_victim = true;
                    victim_new = true;
                } else {
                    no_victim = true;
                }
            }
            if (victim >= 0) {
                /* Bekleyen kurban için uyandırma her taramada yinelenir (kayıp uyanmaya karşı) */
                rep->victim_thread_id = dd->threads[victim].id;
                wake_ref = dl_waited_lock_ref(dd, victim);
                str_copy_safe(victim_name, sizeof(victim_name), dd->threads[victim].name);
                dl_wait_label(dd, &dd->threads[victim], true, victim_res, sizeof(victim_res));
            }
        }
    } else {
        /* Döngü yok: bir sonraki kilitlenme yeni olay olarak sayılacak */
        dd->last_cycle_active = false;
    }
    MetricsCollector *mc      = dd->metrics;
    bool              recover = dd->recover_enabled;
    pthread_mutex_unlock(&dd->mtx);

    /* Log, metrik ve kurtarma uyandırması dd->mtx dışında yapılır (kilit sıralaması) */
    if (is_new) {
        logger_log_deadlock(rep->cycle_description, rep->blocked_threads_desc,
                            rep->total_contention);
        if (mc != NULL) {
            metrics_record_deadlock(mc);
        }
        const char *level = buffer_level ? "tampon" : "kilit";
        if (!recover) {
            logger_log(LOG_KILITLENME,
                       "Kilitlenme #%lu (%s duzeyi): kurtarma kapali, dongudeki %d ve "
                       "toplam %d is parcacigi kalici olarak bloke",
                       deadlock_no, level, rep->cycle_length, blocked_in_set);
        } else if (victim_new) {
            logger_log(LOG_KILITLENME,
                       "Kilitlenme #%lu (%s duzeyi): kurtarma -> kurban %s secildi, %s "
                       "beklemesi iptal edilip geri cekilecek",
                       deadlock_no, level, victim_name, victim_res);
        } else if (no_victim) {
            logger_log(LOG_KILITLENME,
                       "Kilitlenme #%lu (%s duzeyi): kurtarma uygulanamadi (dongude "
                       "uyandirilabilir kilit bekleyeni yok)",
                       deadlock_no, level);
        } else {
            logger_log(LOG_KILITLENME,
                       "Kilitlenme #%lu (%s duzeyi): kurban %s icin kurtarma suruyor",
                       deadlock_no, level, victim_name);
        }
    }
    if (wake_ref != NULL) {
        sync_lock_wake_all(wake_ref);
    }
    return OS_OK;
}

/**
 * @brief İzleyici iş parçacığının durdurulmasının istenip istenmediğini okur.
 */
static bool dl_stop_requested(DeadlockDetector *dd) {
    pthread_mutex_lock(&dd->mtx);
    bool stop = dd->stop_requested;
    pthread_mutex_unlock(&dd->mtx);
    return stop;
}

/**
 * @brief Arka plan izleyici iş parçacığının ana döngüsü.
 *
 * Her scan_interval_ms'de bir deadlock_check_now() çalıştırır. Uyku küçük
 * dilimlere bölündüğü için deadlock_stop_monitor() en geç bir dilim (10 ms)
 * içinde fark edilir. Tampon bloke analizi en fazla saniyede bir loglanır.
 */
static void *dl_monitor_main(void *arg) {
    DeadlockDetector *dd             = (DeadlockDetector *)arg;
    unsigned int      interval_ms    = dd->scan_interval_ms;
    double            last_report_ms = get_monotonic_ms();

    for (;;) {
        unsigned int slept_ms = 0U;
        while (slept_ms < interval_ms && !dl_stop_requested(dd)) {
            unsigned int step = interval_ms - slept_ms;
            if (step > DL_SLEEP_SLICE_MS) {
                step = DL_SLEEP_SLICE_MS;
            }
            sleep_ms(step);
            slept_ms += step;
        }
        if (dl_stop_requested(dd)) {
            break;
        }

        DeadlockReport rep;
        (void)deadlock_check_now(dd, &rep);

        /* Deney 5: tampon düzeyi bloke analizi (seyrek, yalnızca döngüsel topolojide) */
        double now_ms = get_monotonic_ms();
        if (now_ms - last_report_ms >= DL_ANALYSIS_LOG_PERIOD_MS) {
            if (dl_log_buffer_analysis(dd, rep.detected)) {
                last_report_ms = now_ms;
            }
        }
    }
    return NULL;
}

OsStatus deadlock_start_monitor(DeadlockDetector *dd) {
    OS_CHECK_NULL(dd);
    if (!dd->initialized) {
        return OS_ERR_INVALID_ARG;
    }

    pthread_mutex_lock(&dd->mtx);
    if (dd->monitor_running) {
        pthread_mutex_unlock(&dd->mtx);
        return OS_OK; /* Zaten çalışıyor */
    }
    dd->stop_requested = false;
    /*
     * İş parçacığı mutex tutulurken oluşturulur: böylece başlatma ve durdurma
     * çağrıları monitor_thread / monitor_running alanlarını tutarlı görür.
     * Yeni iş parçacığı önce uyuduğu için bu mutex'i hemen beklemez.
     */
    int rc = pthread_create(&dd->monitor_thread, NULL, dl_monitor_main, dd);
    if (rc == 0) {
        dd->monitor_running = true;
    }
    unsigned int interval = dd->scan_interval_ms;
    bool         recover  = dd->recover_enabled;
    pthread_mutex_unlock(&dd->mtx);

    if (rc != 0) {
        logger_log(LOG_HATA,
                   "Kilitlenme izleyici is parcacigi olusturulamadi (hata kodu: %d).", rc);
        return OS_ERR_SYNC;
    }
    logger_log(LOG_BILGI,
               "Kilitlenme izleyicisi baslatildi (tarama araligi: %u ms, kurtarma: %s)",
               interval, recover ? "acik" : "kapali");
    return OS_OK;
}

void deadlock_stop_monitor(DeadlockDetector *dd) {
    if (!dl_usable(dd)) {
        return;
    }

    pthread_mutex_lock(&dd->mtx);
    if (!dd->monitor_running || dd->stop_requested) {
        pthread_mutex_unlock(&dd->mtx);
        return; /* Çalışmıyor ya da başka bir çağrı zaten durduruyor */
    }
    dd->stop_requested = true;
    pthread_t thread = dd->monitor_thread;
    pthread_mutex_unlock(&dd->mtx);

    int rc = pthread_join(thread, NULL);

    pthread_mutex_lock(&dd->mtx);
    dd->monitor_running = false;
    unsigned long total = dd->total_deadlocks_detected;
    pthread_mutex_unlock(&dd->mtx);

    if (rc != 0) {
        logger_log(LOG_HATA,
                   "Kilitlenme izleyicisi beklenirken hata olustu (hata kodu: %d).", rc);
    }
    logger_log(LOG_BILGI,
               "Kilitlenme izleyicisi durduruldu (toplam tespit edilen kilitlenme: %lu)",
               total);
}
