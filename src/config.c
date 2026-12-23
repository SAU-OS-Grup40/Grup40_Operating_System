// Yapılandırma dosyasını okur (A[22], t:20, P1>A, B>C3>A, P1:2 gibi satırlar).
// Dosya iki kez taranıyor: ilkinde tamponlar, ikincisinde bağlantılar ve süreler.
// Bir satırın üretici mi tüketici mi olduğu tampon adlarından anlaşıldığı için
// önce bütün tamponların okunmuş olması gerekiyor.

#include "config.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

// süresi yazılmamışsa kullanılan değer (ms)
#define DEFAULT_INTERVAL_MS 10
// kilitlenme izleyicisi kaç ms'de bir tarasın (dosyadan ayarlanmıyor)
#define DEFAULT_MONITOR_MS  50

// hatayı dosya adı ve satır numarasıyla yazar
static void parse_error(const AppConfig *cfg, int lineno, const char *fmt, ...)
{
    va_list ap;

    fprintf(stderr, "[HATA] %s, satir %d: ", cfg->config_path, lineno);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
}

// "P1 > A" diye boşluklu yazılırsa da çalışsın
static void remove_spaces(char *s)
{
    char *w = s;

    // s okuduğumuz yer, w yazdığımız yer; boşluklar atlanınca yazı sola kayıyor
    for (; *s != '\0'; s++) {
        if (!isspace((unsigned char)*s))
            *w++ = *s;
    }
    *w = '\0';
}

// adlarda harf, rakam ve '_' olabilir
static bool valid_name(const char *s)
{
    size_t len = strlen(s);
    size_t i;

    // uzun ad yapılardaki name dizisine sığmaz
    if (len == 0 || len >= MAX_NAME_LEN)
        return false;
    for (i = 0; i < len; i++) {
        if (!isalnum((unsigned char)s[i]) && s[i] != '_')
            return false;
    }
    return true;
}

// yazıyı pozitif tam sayıya çevirir, "12abc" ya da 0 gelirse false döner
static bool parse_positive(const char *s, long *out)
{
    char *end;
    long v;

    if (*s == '\0')
        return false;
    // end sayının bittiği yeri gösterir, yazı orada bitmiyorsa fazladan karakter var
    v = strtol(s, &end, 10);
    // üst sınır, sonradan int'e çevirirken taşma olmasın diye
    if (*end != '\0' || v <= 0 || v > 100000000L)
        return false;
    *out = v;
    return true;
}

// Adı verilen iş parçacığını bulur, yoksa yeni kayıt açar
// (süre satırı bağlantıdan önce yazılmış olabilir).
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

    // id dizideki sıra numarası, metrik ve kilitlenme modülleri de bunu kullanıyor
    t = &cfg->threads[cfg->thread_count];
    memset(t, 0, sizeof(*t));
    t->id = cfg->thread_count;
    str_copy_safe(t->name, sizeof(t->name), name);
    // tampon indeksleri sonra config_validate'te bulunuyor
    t->in_buffer_idx = -1;
    t->out_buffer_idx = -1;
    cfg->thread_count++;
    return t;
}

// A[22] satırı
static OsStatus parse_buffer(AppConfig *cfg, char *line, int lineno)
{
    char *open = strchr(line, '[');
    char *close = strchr(line, ']');
    long cap;

    // ']' yoksa, ters sıradaysa ya da arkasında başka bir şey varsa satır bozuk
    if (close == NULL || close < open || close[1] != '\0') {
        parse_error(cfg, lineno, "tampon satiri A[22] biciminde olmali");
        return OS_ERR_CONFIG;
    }
    // parantezlerin yerine '\0' koyunca ad ve boyut ayrı iki yazı oluyor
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

// P1>A üretici, A>C1 tüketici, B>C3>A zincirli tüketici
// İkinci taramada çağrılıyor, o sırada bütün tampon adları belli.
static OsStatus parse_link(AppConfig *cfg, char *line, int lineno)
{
    char *parts[3];
    int n = 0;
    int i;
    char *p = line;
    const char *name, *in = "", *out = "";
    ThreadRole role;
    ThreadConfig *t;

    // satırı '>' işaretlerinden böl
    parts[n++] = p;
    while ((p = strchr(p, '>')) != NULL) {
        if (n == 3) {
            parse_error(cfg, lineno, "bir satirda en fazla iki '>' olabilir");
            return OS_ERR_CONFIG;
        }
        *p++ = '\0';
        parts[n++] = p;
    }

    // "P1>" gibi yarım satırda parçalardan biri boş kalıyor, burada yakalanıyor
    for (i = 0; i < n; i++) {
        if (!valid_name(parts[i])) {
            parse_error(cfg, lineno, "gecersiz ad '%s'", parts[i]);
            return OS_ERR_CONFIG;
        }
    }

    if (n == 2) {
        bool left_is_buf = config_find_buffer_index(cfg, parts[0]) >= 0;
        bool right_is_buf = config_find_buffer_index(cfg, parts[1]) >= 0;

        // tampon sağdaysa üretici, soldaysa tüketici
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
        // iki uç tampon, ortadaki iş parçacığı olmalı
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

    // süre satırı dosyada daha yukarıdaysa kaydı zaten açılmıştır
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

// İçinde ':' olan satırlar: t:20, deadlock_mode:on, recover:on ve P1:2 gibi süreler
// pass kaçıncı tarama olduğu: genel ayarlar ilkinde, süreler ikincisinde okunuyor.
static OsStatus parse_setting(AppConfig *cfg, char *line, int pass, int lineno)
{
    char *colon = strchr(line, ':');
    char *key = line;
    char *value = colon + 1;
    long num;
    ThreadConfig *t;

    *colon = '\0';

    // t:20 -> deney 20 saniye sürecek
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

    // Deney 3'ün ayarları, on/off yerine 1/0 da yazılabilir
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
        // ikisinden yalnız deadlock_mode 'd' ile başlıyor
        if (key[0] == 'd')
            cfg->deadlock_sim_mode = on;
        else
            cfg->recover_on_deadlock = on;
        return OS_OK;
    }

    // geriye P1:2 gibi süreler kalıyor, onları ikinci geçişte okuyoruz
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

    // bağlantı satırı daha aşağıda olabilir, kayıt yoksa burada açılıyor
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

// Satırdaki yorumu ve boşlukları atıp içindeki işarete göre ilgili fonksiyona yollar
static OsStatus parse_line(AppConfig *cfg, char *line, int pass, int lineno)
{
    char *comment;

    // Not Defteri UTF-8 dosyanın başına BOM koyabiliyor
    if (lineno == 1 && strncmp(line, "\xEF\xBB\xBF", 3) == 0)
        memmove(line, line + 3, strlen(line + 3) + 1);

    // dosyadaki // ve sonrası açıklama, satırı orada kesiyoruz
    comment = strstr(line, "//");
    if (comment != NULL)
        *comment = '\0';

    // Windows'tan kalan \r de burada gidiyor
    remove_spaces(line);
    if (line[0] == '\0')
        return OS_OK;

    // '[' tampon satırı, '>' bağlantı, ':' ayar ya da süre
    if (strchr(line, '[') != NULL)
        return pass == 1 ? parse_buffer(cfg, line, lineno) : OS_OK;
    if (strchr(line, '>') != NULL)
        return pass == 2 ? parse_link(cfg, line, lineno) : OS_OK;
    if (strchr(line, ':') != NULL)
        return parse_setting(cfg, line, pass, lineno);

    // üçü de yoksa satır hatalı, ilk taramada söylemek yeterli
    if (pass == 1) {
        parse_error(cfg, lineno, "anlasilmayan satir: '%s'", line);
        return OS_ERR_CONFIG;
    }
    return OS_OK;
}

// her şeyi sıfırlar, izleyici aralığına varsayılan değeri koyar
OsStatus config_init(AppConfig *cfg)
{
    if (cfg == NULL)
        return OS_ERR_INVALID_ARG;

    memset(cfg, 0, sizeof(*cfg));
    cfg->monitor_interval_ms = DEFAULT_MONITOR_MS;
    return OS_OK;
}

// Dosyayı okuyup cfg'yi doldurur, ilk hatalı satırda durur
// Bütün satırlar sorunsuz okunursa en sonda config_validate çağrılıyor.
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

        // her tarama dosyanın başından başlasın
        rewind(fp);
        while (st == OS_OK && fgets(line, sizeof(line), fp) != NULL) {
            lineno++;
            // '\n' gelmediyse satır diziye sığmamış demektir
            if (strchr(line, '\n') == NULL && !feof(fp)) {
                parse_error(cfg, lineno, "satir cok uzun (en fazla %d karakter)", MAX_LINE_LEN - 2);
                st = OS_ERR_CONFIG;
                break;
            }
            st = parse_line(cfg, line, pass, lineno);
        }
        // fgets dosya bitince de okuma hatasında da NULL döner, farkı ferror söylüyor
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

// Eksik ya da yanlış tanım var mı bakar, bulduğu hataların hepsini yazar.
// Tampon adlarını indekse çevirme işi de burada yapılıyor.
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

    // ödevde en az 3 iş parçacığı isteniyor
    if (cfg->thread_count < MIN_REQUIRED_THREADS) {
        fprintf(stderr, "[HATA] En az %d is parcacigi gerekli, dosyada %d tane var\n",
                MIN_REQUIRED_THREADS, cfg->thread_count);
        errors++;
    }

    for (i = 0; i < cfg->thread_count; i++) {
        ThreadConfig *t = &cfg->threads[i];
        // zincirli tüketicide ikisi de true olur
        bool need_in = t->role != THREAD_ROLE_PRODUCER;
        bool need_out = t->role != THREAD_ROLE_CONSUMER;

        t->id = i;
        // indeksi şimdiden buluyoruz ki deney sırasında ada göre arama yapılmasın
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

        // ödevdeki örnekte C3'ün süresi yok, o yüzden hata vermiyoruz
        if (!t->has_timing || t->interval_ms == 0) {
            printf("[UYARI] %s icin sure verilmemis, %d ms kullanilacak\n", t->name, DEFAULT_INTERVAL_MS);
            t->interval_ms = DEFAULT_INTERVAL_MS;
        }
    }

    // hiç üreticisi ya da tüketicisi olmayan tampon varsa uyar
    // (hata saymıyoruz, deney çalışır ama karşı taraf sonunda hep bekler)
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

// tamponun dizideki sırası, yoksa -1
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

// aynısı iş parçacıkları için (P1, C3 ...)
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

// okunan ayarları ekrana yazar
// (deneyin hangi ayarla yapıldığı terminal çıktısının başında görünsün)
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
