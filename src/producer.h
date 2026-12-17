/**
 * @file producer.h
 * @brief Üretici (Producer) iş parçacığı arayüz sözleşmesi.
 *
 * Sorumlu Gerçekleme: Kişi 1 (Adım 3 — src/producer.c)
 *
 * Her üretici iş parçacığı, yapılandırma dosyasında belirtilen milisaniye
 * aralığında (sleep_ms) tamsayı üretir ve hedef paylaşılan sınırlı tampona ekler.
 */

#ifndef OS_PRODUCER_H
#define OS_PRODUCER_H

#include "common/utils.h"
#include "config.h"
#include "buffer.h"
#include "metrics.h"
#include "deadlock.h"
#include <stdatomic.h>

/**
 * @struct ProducerArgs
 * @brief pthread_create() ile üretici iş parçacığına aktarılan çalışma bağlamı.
 */
typedef struct {
    const ThreadConfig *config;            /**< Bu üreticinin yapılandırma bilgileri (ad, aralık vb.) */
    BoundedBuffer      *out_buffer;        /**< Üretilen tamsayıların ekleneceği hedef tampon */
    MetricsCollector   *metrics;           /**< Üretim ve bekleme metriklerinin kaydedileceği toplayıcı */
    DeadlockDetector   *deadlock_detector; /**< Kilitlenme izleme motoru referansı */
    atomic_bool        *stop_flag;         /**< Simülasyon sonlandırıldığında true olan atomik bayrak */
    unsigned int        seed;              /**< İş parçacığına özel rastgele sayı üreteci tohumu */
} ProducerArgs;

/**
 * @brief Üretici iş parçacığı giriş noktası (pthread_create callback).
 *
 * stop_flag true olana kadar yapılandırılan aralıkta tamsayı üretip
 * out_buffer üzerine ekler; her üretimi loglar ve metrikleri günceller.
 *
 * @param arg ProducerArgs* türünde iş parçacığı argümanı.
 * @return NULL.
 */
void *producer_thread_func(void *arg);

#endif /* OS_PRODUCER_H */
