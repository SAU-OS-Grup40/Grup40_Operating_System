/**
 * @file consumer.h
 * @brief Tüketici (Consumer) ve zincirli üretici-tüketici (B>C3>A) arayüz sözleşmesi.
 *
 * Sorumlu Gerçekleme: Kişi 1 (Adım 3 — src/consumer.c)
 *
 * İki temel çalışma biçimini destekler:
 *  1. Saf Tüketici (A>C1): in_buffer'dan öğe çeker, hesaplama simülasyonu (sleep_ms) yapar.
 *  2. Zincirli Tüketici (B>C3>A): in_buffer'dan öğe çeker, işler (sleep_ms), out_buffer'a ekler.
 *
 * Ayrıca Deney 3 için deadlock_sim_mode etkinleştirildiğinde, iki tamponlu
 * tüketiciler in_buffer kilidini tutarken out_buffer kilidini ister (zıt kilit
 * sırası: A->B ve B->A), böylece kilitlenme tespit modülünün gerçek döngüsel
 * beklemeyi yakalaması sağlanır.
 */

#ifndef OS_CONSUMER_H
#define OS_CONSUMER_H

#include "common/utils.h"
#include "config.h"
#include "buffer.h"
#include "metrics.h"
#include "deadlock.h"
#include <stdatomic.h>

/**
 * @struct ConsumerArgs
 * @brief pthread_create() ile tüketici iş parçacığına aktarılan çalışma bağlamı.
 */
typedef struct {
    const ThreadConfig *config;            /**< Bu tüketicinin yapılandırma bilgileri */
    BoundedBuffer      *in_buffer;         /**< Veri tüketilecek kaynak tampon (zorunlu) */
    BoundedBuffer      *out_buffer;        /**< Zincirli üretim yapılacaksa hedef tampon (yoksa NULL) */
    MetricsCollector   *metrics;           /**< Tüketim/üretim metriklerinin kaydedileceği toplayıcı */
    DeadlockDetector   *deadlock_detector; /**< Kilitlenme izleme ve kurban kontrol referansı */
    atomic_bool        *stop_flag;         /**< Simülasyon sonlandırıldığında true olan atomik bayrak */
    bool                deadlock_sim_mode; /**< true: Deney 3 için zıt sırada çift kilit alma modu */
    unsigned int        seed;              /**< Kurtarma geri çekilme (backoff) için yerel tohum */
} ConsumerArgs;

/**
 * @brief Tüketici / zincirli tüketici iş parçacığı giriş noktası (pthread_create callback).
 *
 * @param arg ConsumerArgs* türünde iş parçacığı argümanı.
 * @return NULL.
 */
void *consumer_thread_func(void *arg);

#endif /* OS_CONSUMER_H */
