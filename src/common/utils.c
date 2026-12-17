/**
 * @file utils.c
 * @brief Ortak taşınabilir zamanlama, CPU ölçümü ve metin/bellek yardımcılarının gerçeklenmesi.
 *
 * Linux (POSIX) ve Windows (MinGW-w64) ortamlarında birebir aynı arayüzle
 * derlenip çalışacak şekilde koşullu derleme (#ifdef _WIN32) katmanı içerir.
 */

/* Linux ortamında POSIX clock_gettime, nanosleep ve getrusage erişimi için */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "utils.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <errno.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
#endif

/* ============================================================================
 * Taşınabilir Zamanlama Fonksiyonları
 * ============================================================================ */

void sleep_ms(unsigned int ms) {
    if (ms == 0U) {
        return;
    }

#ifdef _WIN32
    /* Windows ortamında milisaniye cinsinden iş parçacığı bekletme */
    Sleep((DWORD)ms);
#else
    /* Linux/POSIX ortamında sinyal kesintisine dayanıklı nanosleep döngüsü */
    struct timespec req;
    struct timespec rem;
    req.tv_sec  = (time_t)(ms / 1000U);
    req.tv_nsec = (long)((ms % 1000U) * 1000000UL);

    while (nanosleep(&req, &rem) == -1 && errno == EINTR) {
        req = rem;
    }
#endif
}

void sleep_sec(unsigned int seconds) {
    if (seconds == 0U) {
        return;
    }

#ifdef _WIN32
    /* Windows'ta saniyeyi milisaniyeye çevirerek beklet */
    Sleep((DWORD)(seconds * 1000U));
#else
    /* Linux/POSIX'te kalan süre 0 olana kadar standart sleep() çağrısı */
    unsigned int remaining = seconds;
    while (remaining > 0U) {
        remaining = sleep(remaining);
    }
#endif
}

double get_monotonic_ms(void) {
#ifdef _WIN32
    /* Yüksek çözünürlüklü Windows performans sayacı (QueryPerformanceCounter) */
    static LARGE_INTEGER frequency = {0};
    LARGE_INTEGER counter;

    if (frequency.QuadPart == 0) {
        QueryPerformanceFrequency(&frequency);
    }
    QueryPerformanceCounter(&counter);

    if (frequency.QuadPart == 0) {
        return 0.0;
    }
    return ((double)counter.QuadPart * 1000.0) / (double)frequency.QuadPart;
#else
    /* Linux/POSIX monotonik saat: sistem saati değişiminden etkilenmez */
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0.0;
    }
    return ((double)ts.tv_sec * 1000.0) + ((double)ts.tv_nsec / 1000000.0);
#endif
}

double get_elapsed_ms(double start_ms) {
    double now = get_monotonic_ms();
    double diff = now - start_ms;
    return (diff < 0.0) ? 0.0 : diff;
}

double get_cpu_time_ms(void) {
#ifdef _WIN32
    /* Windows sürecinin çekirdek (kernel) + kullanıcı (user) CPU süreleri */
    FILETIME create_time, exit_time, kernel_time, user_time;
    if (!GetProcessTimes(GetCurrentProcess(),
                         &create_time, &exit_time,
                         &kernel_time, &user_time)) {
        return 0.0;
    }

    /* FILETIME değerleri 100 nanosaniyelik birimler cinsindendir */
    ULARGE_INTEGER k_val, u_val;
    k_val.LowPart  = kernel_time.dwLowDateTime;
    k_val.HighPart = kernel_time.dwHighDateTime;
    u_val.LowPart  = user_time.dwLowDateTime;
    u_val.HighPart = user_time.dwHighDateTime;

    /* 100 ns -> ms dönüşümü için 10000.0'a bölünür */
    return (double)(k_val.QuadPart + u_val.QuadPart) / 10000.0;
#else
    /* Linux/POSIX sürecinin kullanıcı + sistem CPU süreleri */
    struct rusage usage;
    if (getrusage(RUSAGE_SELF, &usage) != 0) {
        return 0.0;
    }
    double user_ms = ((double)usage.ru_utime.tv_sec * 1000.0) +
                     ((double)usage.ru_utime.tv_usec / 1000.0);
    double sys_ms  = ((double)usage.ru_stime.tv_sec * 1000.0) +
                     ((double)usage.ru_stime.tv_usec / 1000.0);
    return user_ms + sys_ms;
#endif
}

/* ============================================================================
 * Güvenli Bellek, Metin ve Durum Yardımcıları
 * ============================================================================ */

void *safe_calloc(size_t count, size_t size) {
    void *ptr = calloc(count, size);
    if (ptr == NULL) {
        fprintf(stderr,
                "[HATA] Bellek ayrilamadi (istenen: %zu x %zu bayt).\n",
                count, size);
    }
    return ptr;
}

char *str_trim(char *str) {
    if (str == NULL) {
        return NULL;
    }

    /* Baştaki boşluk, sekme ve kontrol karakterlerini atla */
    while (*str != '\0' && isspace((unsigned char)*str)) {
        str++;
    }

    if (*str == '\0') {
        return str;
    }

    /* Sondaki boşluk, \r ve \n karakterlerini kes */
    char *end = str + strlen(str) - 1;
    while (end > str && isspace((unsigned char)*end)) {
        *end = '\0';
        end--;
    }

    return str;
}

void str_copy_safe(char *dst, size_t dst_size, const char *src) {
    if (dst == NULL || dst_size == 0U) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    size_t len = strlen(src);
    if (len >= dst_size) {
        len = dst_size - 1U;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

const char *os_status_str(OsStatus status) {
    switch (status) {
        case OS_OK:              return "Basarili";
        case OS_ERR_INVALID_ARG: return "Gecersiz parametre";
        case OS_ERR_MEMORY:      return "Bellek hatasi";
        case OS_ERR_IO:          return "Dosya G/C hatasi";
        case OS_ERR_CONFIG:      return "Yapilandirma hatasi";
        case OS_ERR_SYNC:        return "Senkronizasyon hatasi";
        case OS_ERR_LIMIT:       return "Maksimum sinir asildi";
        case OS_ERR_NOT_FOUND:   return "Bulunamadi";
        case OS_ERR_SHUTDOWN:    return "Simulasyon sonlandirildi";
        case OS_ERR_ABORTED:     return "Kilitlenme kurtarma nedeniyle iptal edildi";
        case OS_ERR_BUSY:        return "Kaynak mesgul";
        default:                 return "Bilinmeyen hata";
    }
}

const char *thread_role_str(ThreadRole role) {
    switch (role) {
        case THREAD_ROLE_PRODUCER: return "Uretici";
        case THREAD_ROLE_CONSUMER: return "Tuketici";
        case THREAD_ROLE_CHAINED:  return "Zincirli";
        default:                   return "Bilinmeyen";
    }
}
