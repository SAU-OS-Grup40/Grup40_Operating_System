// Yapılandırma dosyası ayrıştırıcısı (A[22], t:20, P1>A, A>C1, B>C3>A, P1:2 ...).
// Dosya iki kez okunur: önce tamponlar ve ayarlar, sonra bağlantılar ve süreler.
// Böylece satırların sırası önemli olmuyor.

#include "config.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

// Süresi yazılmamış iş parçacıkları için kullanılan aralık (ms)
#define DEFAULT_INTERVAL_MS 10
#define DEFAULT_MONITOR_MS  50

// Ayrıştırma hatasını dosya adı ve satır numarasıyla stderr'e yazar,
// böylece kullanıcı hatalı satırı doğrudan bulabilir.
static void parse_error(const AppConfig *cfg, int lineno, const char *fmt, ...)
{
    va_list ap;

    fprintf(stderr, "[HATA] %s, satir %d: ", cfg->config_path, lineno);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
}

// "P1 > A" gibi boşluklu yazımlar da kabul edilsin diye bütün boşlukları siler
static void remove_spaces(char *s)
{
    char *w = s;

    for (; *s != '\0'; s++) {
        if (!isspace((unsigned char)*s))
            *w++ = *s;
    }
    *w = '\0';
}

// Ad yalnızca harf, rakam ve '_' içerebilir
static bool valid_name(const char *s)
{
    size_t len = strlen(s);
    size_t i;

    if (len == 0 || len >= MAX_NAME_LEN)
        return false;
    for (i = 0; i < len; i++) {
        if (!isalnum((unsigned char)s[i]) && s[i] != '_')
            return false;
    }
    return true;
}

// Metni pozitif tam sayıya çevirir. Boş metin, sayıdan sonra kalan karakter,
// sıfır, negatif ve aşırı büyük (100 milyondan fazla) değerler reddedilir.
static bool parse_positive(const char *s, long *out)
{
    char *end;
    long v;

    if (*s == '\0')
        return false;
    v = strtol(s, &end, 10);
    if (*end != '\0' || v <= 0 || v > 100000000L)
        return false;
    *out = v;
    return true;
}

// İş parçacığını adıyla bulur, yoksa boş bir kayıt açar.
// Süre satırı bağlantı satırından önce gelebileceği için gerekli.
static ThreadConfig *get_thread(AppConfig *cfg, const char *name, int lineno)
{
    int idx = config_find_thread_index(cfg, name);
    ThreadConfig *t;

    if (idx >= 0)
        return &cfg->threads[idx];

    if (cfg->thread_count >= MAX_THREADS) {
        parse_error(cfg, lineno, "en fazla %d is parcacigi tanimlanabilir", MAX_THREADS);
        return NULL;
    }

    t = &cfg->threads[cfg->thread_count];
    memset(t, 0, sizeof(*t));
    t->id = cfg->thread_count;
    str_copy_safe(t->name, sizeof(t->name), name);
    // -1: henüz bir tampona bağlanmadı; gerçek indeksler config_validate içinde bulunur
    t->in_buffer_idx = -1;
    t->out_buffer_idx = -1;
    cfg->thread_count++;
    return t;
}

// A[22] biçimindeki tampon satırı
static OsStatus parse_buffer(AppConfig *cfg, char *line, int lineno)
{
    char *open = strchr(line, '[');
    char *close = strchr(line, ']');
    long cap;

    // ']' yoksa, '[' işaretinden önceyse ya da arkasında fazladan yazı varsa satır bozuktur
    if (close == NULL || close < open || close[1] != '\0') {
        parse_error(cfg, lineno, "tampon satiri A[22] biciminde olmali");
        return OS_ERR_CONFIG;
    }
    // köşeli parantezleri sonlandırıcıya çevirince satır "ad" ve "boyut" olarak ikiye ayrılır
    *open = '\0';
    *close = '\0';

    if (!valid_name(line)) {
        parse_error(cfg, lineno, "gecersiz tampon adi '%s'", line);
        return OS_ERR_CONFIG;
    }
    if (!parse_positive(open + 1, &cap)) {
        parse_error(cfg, lineno, "%s tamponunun boyutu pozitif bir tam sayi olmali", line);
        return OS_ERR_CONFIG;
    }
    if (config_find_buffer_index(cfg, line) >= 0) {
        parse_error(cfg, lineno, "%s tamponu iki kez tanimlanmis", line);
        return OS_ERR_CONFIG;
    }
    if (cfg->buffer_count >= MAX_BUFFERS) {
        parse_error(cfg, lineno, "en fazla %d tampon tanimlanabilir", MAX_BUFFERS);
        return OS_ERR_LIMIT;
    }

    str_copy_safe(cfg->buffers[cfg->buffer_count].name, MAX_NAME_LEN, line);
    cfg->buffers[cfg->buffer_count].capacity = (int)cap;
    cfg->buffer_count++;
    return OS_OK;
}

// P1>A (üretici), A>C1 (tüketici) ve B>C3>A (zincirli) satırları
static OsStatus parse_link(AppConfig *cfg, char *line, int lineno)
{
    char *parts[3];
    int n = 0;
    int i;
    char *p = line;
    const char *name, *in = "", *out = "";
    ThreadRole role;
    ThreadConfig *t;

    // satırı '>' işaretlerinden en çok üç parçaya böl
    parts[n++] = p;
    while ((p = strchr(p, '>')) != NULL) {
        if (n == 3) {
            parse_error(cfg, lineno, "bir satirda en fazla iki '>' olabilir");
            return OS_ERR_CONFIG;
        }
        *p++ = '\0';
        parts[n++] = p;
    }

    for (i = 0; i < n; i++) {
        if (!valid_name(parts[i])) {
            parse_error(cfg, lineno, "gecersiz ad '%s'", parts[i]);
            return OS_ERR_CONFIG;
        }
    }

    if (n == 2) {
        bool left_is_buf = config_find_buffer_index(cfg, parts[0]) >= 0;
        bool right_is_buf = config_find_buffer_index(cfg, parts[1]) >= 0;

        // hangi tarafın tampon olduğuna bakarak üretici mi tüketici mi anlıyoruz
        if (!left_is_buf && right_is_buf) {
            name = parts[0];
            out = parts[1];
            role = THREAD_ROLE_PRODUCER;
        } else if (left_is_buf && !right_is_buf) {
            name = parts[1];
            in = parts[0];
            role = THREAD_ROLE_CONSUMER;
        } else if (left_is_buf && right_is_buf) {
            parse_error(cfg, lineno, "iki taraf da tampon, is parcacigi adi yok");
            return OS_ERR_CONFIG;
        } else {
            parse_error(cfg, lineno, "'%s' ya da '%s' tanimli bir tampon olmali", parts[0], parts[1]);
            return OS_ERR_CONFIG;
        }
    } else if (n == 3) {
        // üç parçalı satır zincirli tüketicidir: iki uç tampon, orta parça iş parçacığı olmalı
        if (config_find_buffer_index(cfg, parts[0]) < 0 ||
            config_find_buffer_index(cfg, parts[2]) < 0) {
            parse_error(cfg, lineno, "zincirli tanimda iki uc da tanimli tampon olmali (B>C3>A)");
            return OS_ERR_CONFIG;
        }
        if (config_find_buffer_index(cfg, parts[1]) >= 0) {
            parse_error(cfg, lineno, "'%s' bir tampon adi, is parcacigi adi olamaz", parts[1]);
            return OS_ERR_CONFIG;
        }
        name = parts[1];
        in = parts[0];
        out = parts[2];
        role = THREAD_ROLE_CHAINED;
    } else {
        parse_error(cfg, lineno, "'>' isaretinden sonra ad eksik");
        return OS_ERR_CONFIG;
    }

    // kayıt süre satırıyla önceden açılmış olabilir; bağlantısı doluysa satır tekrar edilmiştir
    t = get_thread(cfg, name, lineno);
    if (t == NULL)
        return OS_ERR_LIMIT;
    if (t->in_buffer[0] != '\0' || t->out_buffer[0] != '\0') {
        parse_error(cfg, lineno, "%s icin baglanti iki kez yazilmis", name);
        return OS_ERR_CONFIG;
    }

    t->role = role;
    str_copy_safe(t->in_buffer, sizeof(t->in_buffer), in);
    str_copy_safe(t->out_buffer, sizeof(t->out_buffer), out);
    return OS_OK;
}

// anahtar:deger satırları: t:20, deadlock_mode:on, recover:on ve P1:2 gibi süreler
static OsStatus parse_setting(AppConfig *cfg, char *line, int pass, int lineno)
{
    char *colon = strchr(line, ':');
    char *key = line;
    char *value = colon + 1;
    long num;
    ThreadConfig *t;

    *colon = '\0';

    // t:<saniye> satırı: toplam çalışma süresi, ilk geçişte bir kez okunur
    if (strcmp(key, "t") == 0) {
        if (pass == 2)
            return OS_OK;
        if (cfg->has_duration) {
            parse_error(cfg, lineno, "t satiri iki kez yazilmis");
            return OS_ERR_CONFIG;
        }
        if (!parse_positive(value, &num)) {
            parse_error(cfg, lineno, "t degeri pozitif bir tam sayi (saniye) olmali");
            return OS_ERR_CONFIG;
        }
        cfg->duration_sec = (unsigned int)num;
        cfg->has_duration = true;
        return OS_OK;
    }

    // aç/kapa ayarları: on/1 ve off/0 kabul edilir
    if (strcmp(key, "deadlock_mode") == 0 || strcmp(key, "recover") == 0) {
        bool on;

        if (pass == 2)
            return OS_OK;
        if (strcmp(value, "on") == 0 || strcmp(value, "1") == 0) {
            on = true;
        } else if (strcmp(value, "off") == 0 || strcmp(value, "0") == 0) {
            on = false;
        } else {
            parse_error(cfg, lineno, "%s icin on ya da off yazilmali", key);
            return OS_ERR_CONFIG;
        }
        if (key[0] == 'd')
            cfg->deadlock_sim_mode = on;
        else
            cfg->recover_on_deadlock = on;
        return OS_OK;
    }

    // geriye kalan tek durum iş parçacığı süresi, onu ikinci geçişte okuyoruz
    if (pass == 1)
        return OS_OK;

    if (!valid_name(key)) {
        parse_error(cfg, lineno, "gecersiz ad '%s'", key);
        return OS_ERR_CONFIG;
    }
    if (config_find_buffer_index(cfg, key) >= 0) {
        parse_error(cfg, lineno, "'%s' bir tampon, ona sure verilemez", key);
        return OS_ERR_CONFIG;
    }
    if (!parse_positive(value, &num)) {
        parse_error(cfg, lineno, "%s icin sure pozitif bir tam sayi (ms) olmali", key);
        return OS_ERR_CONFIG;
    }

    // P1:2 satırı: iş parçacığının çalışma aralığını (ms) kaydet, ikinci kez yazılmasına izin verme
    t = get_thread(cfg, key, lineno);
    if (t == NULL)
        return OS_ERR_LIMIT;
    if (t->has_timing) {
        parse_error(cfg, lineno, "%s icin sure iki kez yazilmis", key);
        return OS_ERR_CONFIG;
    }
    t->interval_ms = (unsigned int)num;
    t->has_timing = true;
    return OS_OK;
}

// Tek satırı temizler (BOM, yorum, boşluk) ve içindeki ayırıcı işarete göre
// doğru ayrıştırıcıya yollar: '[' tampon, '>' bağlantı, ':' ayar ya da süre.
// Tamponlar ilk geçişte, bağlantılar ikinci geçişte işlenir.
static OsStatus parse_line(AppConfig *cfg, char *line, int pass, int lineno)
{
    char *comment;

    // Not Defteri UTF-8 dosyanın başına BOM koyabiliyor
    if (lineno == 1 && strncmp(line, "\xEF\xBB\xBF", 3) == 0)
        memmove(line, line + 3, strlen(line + 3) + 1);

    // // işaretinden sonrası yorumdur, satırı orada kes
    comment = strstr(line, "//");
    if (comment != NULL)
        *comment = '\0';

    // \r de boşluk sayıldığı için Windows satır sonları burada temizleniyor
    remove_spaces(line);
    if (line[0] == '\0')
        return OS_OK;

    if (strchr(line, '[') != NULL)
        return pass == 1 ? parse_buffer(cfg, line, lineno) : OS_OK;
    if (strchr(line, '>') != NULL)
        return pass == 2 ? parse_link(cfg, line, lineno) : OS_OK;
    if (strchr(line, ':') != NULL)
        return parse_setting(cfg, line, pass, lineno);

    if (pass == 1) {
        parse_error(cfg, lineno, "anlasilmayan satir: '%s'", line);
        return OS_ERR_CONFIG;
    }
    return OS_OK;
}

// Yapılandırmayı sıfırlar ve izleyici tarama aralığına varsayılan değeri verir.
OsStatus config_init(AppConfig *cfg)
{
    if (cfg == NULL)
        return OS_ERR_INVALID_ARG;

    memset(cfg, 0, sizeof(*cfg));
    cfg->monitor_interval_ms = DEFAULT_MONITOR_MS;
    return OS_OK;
}

// Dosyayı açar, iki geçişte satır satır ayrıştırır ve sonucu doğrular.
// İlk hatada durur; dosya her durumda kapatılır.
OsStatus config_load(const char *filepath, AppConfig *cfg)
{
    FILE *fp;
    char line[MAX_LINE_LEN];
    OsStatus st = OS_OK;
    int pass;

    if (filepath == NULL || cfg == NULL)
        return OS_ERR_INVALID_ARG;

    config_init(cfg);
    str_copy_safe(cfg->config_path, sizeof(cfg->config_path), filepath);

    fp = fopen(filepath, "r");
    if (fp == NULL) {
        fprintf(stderr, "[HATA] Yapilandirma dosyasi acilamadi: %s\n", filepath);
        return OS_ERR_IO;
    }

    for (pass = 1; pass <= 2 && st == OS_OK; pass++) {
        int lineno = 0;

        rewind(fp);
        while (st == OS_OK && fgets(line, sizeof(line), fp) != NULL) {
            lineno++;
            // satır sonu okunmadıysa satır diziye sığmamıştır; yarım satırı işlemek yerine hata ver
            if (strchr(line, '\n') == NULL && !feof(fp)) {
                parse_error(cfg, lineno, "satir cok uzun (en fazla %d karakter)", MAX_LINE_LEN - 2);
                st = OS_ERR_CONFIG;
                break;
            }
            st = parse_line(cfg, line, pass, lineno);
        }
        if (st == OS_OK && ferror(fp)) {
            fprintf(stderr, "[HATA] %s okunurken hata olustu\n", filepath);
            st = OS_ERR_IO;
        }
    }
    fclose(fp);

    if (st != OS_OK)
        return st;
    return config_validate(cfg);
}

// Yapılandırmanın bütününü denetler. İlk hatada durmaz, bulduğu bütün hataları
// yazar ki kullanıcı dosyayı tek seferde düzeltebilsin. Bu sırada tampon adlarını
// indekse çevirir ve eksik sürelere varsayılan değeri verir.
OsStatus config_validate(AppConfig *cfg)
{
    int errors = 0;
    int i;

    if (cfg == NULL)
        return OS_ERR_INVALID_ARG;

    if (cfg->buffer_count == 0) {
        fprintf(stderr, "[HATA] Yapilandirmada hic tampon yok (ornek: A[22])\n");
        errors++;
    }
    for (i = 0; i < cfg->buffer_count; i++) {
        if (cfg->buffers[i].capacity <= 0) {
            fprintf(stderr, "[HATA] %s tamponunun boyutu 0'dan buyuk olmali\n", cfg->buffers[i].name);
            errors++;
        }
    }

    if (!cfg->has_duration || cfg->duration_sec == 0) {
        fprintf(stderr, "[HATA] Calisma suresi yok, dosyaya t:<saniye> satiri eklenmeli\n");
        errors++;
    }

    if (cfg->thread_count < MIN_REQUIRED_THREADS) {
        fprintf(stderr, "[HATA] En az %d is parcacigi gerekli, dosyada %d tane var\n",
                MIN_REQUIRED_THREADS, cfg->thread_count);
        errors++;
    }

    for (i = 0; i < cfg->thread_count; i++) {
        ThreadConfig *t = &cfg->threads[i];
        // üretici yalnızca çıkış, tüketici yalnızca giriş, zincirli tüketici ikisini de ister
        bool need_in = t->role != THREAD_ROLE_PRODUCER;
        bool need_out = t->role != THREAD_ROLE_CONSUMER;

        t->id = i;
        t->in_buffer_idx = t->in_buffer[0] ? config_find_buffer_index(cfg, t->in_buffer) : -1;
        t->out_buffer_idx = t->out_buffer[0] ? config_find_buffer_index(cfg, t->out_buffer) : -1;

        if (t->in_buffer[0] == '\0' && t->out_buffer[0] == '\0') {
            fprintf(stderr, "[HATA] %s icin sure var ama baglanti satiri (P1>A, A>C1 gibi) yok\n", t->name);
            errors++;
            continue;
        }
        if ((need_in && t->in_buffer_idx < 0) || (need_out && t->out_buffer_idx < 0)) {
            fprintf(stderr, "[HATA] %s tanimsiz bir tampona bagli\n", t->name);
            errors++;
            continue;
        }

        // ödevdeki örnekte C3'ün süresi yok, o yüzden bunu hata değil uyarı sayıyoruz
        if (!t->has_timing || t->interval_ms == 0) {
            printf("[UYARI] %s icin sure verilmemis, %d ms kullanilacak\n", t->name, DEFAULT_INTERVAL_MS);
            t->interval_ms = DEFAULT_INTERVAL_MS;
        }
    }

    // üreticisi ya da tüketicisi olmayan tampon kilitlenmeye yol açar, kullanıcıyı uyaralım
    if (errors == 0) {
        for (i = 0; i < cfg->buffer_count; i++) {
            int writers = 0, readers = 0, j;

            for (j = 0; j < cfg->thread_count; j++) {
                if (cfg->threads[j].out_buffer_idx == i)
                    writers++;
                if (cfg->threads[j].in_buffer_idx == i)
                    readers++;
            }
            if (writers == 0)
                printf("[UYARI] %s tamponuna uretim yapan yok, tuketicileri hep bekleyecek\n", cfg->buffers[i].name);
            if (readers == 0)
                printf("[UYARI] %s tamponundan tuketen yok, dolunca ureticileri bekleyecek\n", cfg->buffers[i].name);
        }
    }

    return errors == 0 ? OS_OK : OS_ERR_CONFIG;
}

// Tamponu adıyla arar; dizideki sırasını, bulamazsa -1 döndürür.
int config_find_buffer_index(const AppConfig *cfg, const char *buf_name)
{
    int i;

    if (cfg == NULL || buf_name == NULL)
        return -1;
    for (i = 0; i < cfg->buffer_count; i++) {
        if (strcmp(cfg->buffers[i].name, buf_name) == 0)
            return i;
    }
    return -1;
}

// İş parçacığını adıyla arar; dizideki sırasını, bulamazsa -1 döndürür.
int config_find_thread_index(const AppConfig *cfg, const char *thread_name)
{
    int i;

    if (cfg == NULL || thread_name == NULL)
        return -1;
    for (i = 0; i < cfg->thread_count; i++) {
        if (strcmp(cfg->threads[i].name, thread_name) == 0)
            return i;
    }
    return -1;
}

// Okunan yapılandırmayı deney başlamadan önce tablo olarak terminale yazar.
void config_print(const AppConfig *cfg)
{
    int i;

    if (cfg == NULL)
        return;

    printf("Yapilandirma dosyasi : %s\n", cfg->config_path);
    printf("Calisma suresi       : %u sn\n", cfg->duration_sec);
    printf("Tamponlar            :");
    for (i = 0; i < cfg->buffer_count; i++)
        printf(" %s[%d]", cfg->buffers[i].name, cfg->buffers[i].capacity);
    printf("\n");
    printf("Kilitlenme deneyi    : %s, kurtarma: %s\n",
           cfg->deadlock_sim_mode ? "acik" : "kapali",
           cfg->recover_on_deadlock ? "acik" : "kapali");

    printf("Is parcaciklari (%d):\n", cfg->thread_count);
    printf("  %-8s %-10s %-6s %-6s %s\n", "Ad", "Tur", "Girdi", "Cikti", "Aralik");
    for (i = 0; i < cfg->thread_count; i++) {
        const ThreadConfig *t = &cfg->threads[i];

        printf("  %-8s %-10s %-6s %-6s %u ms%s\n",
               t->name,
               thread_role_str(t->role),
               t->in_buffer[0] ? t->in_buffer : "-",
               t->out_buffer[0] ? t->out_buffer : "-",
               t->interval_ms,
               t->has_timing ? "" : " (varsayilan)");
    }
    printf("\n");
}
