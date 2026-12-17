/**
 * @file producer.c
 * @brief Üretici (Producer) iş parçacığı gerçeklemesi.
 *
 * Sorumlu: Kişi 1 (Adım 3)
 *
 * Her üretici iş parçacığı, yapılandırma dosyasında belirtilen aralıkta
 * (interval_ms) benzersiz/rastgele tamsayılar üretir ve bağlı olduğu
 * paylaşılan sınırlı tampona (out_buffer) ekler.
 *
 * Eşzamanlılık Güvenliği:
 *  - Küresel rand() yerine her iş parçacığına özel yerel xorshift32
 *    üreteci kullanılır (veri yarışı / data race riski sıfır).
 *  - Uzun bekleme aralıklarında (örn: Deney 5'te 100 ms) kapanış sinyaline
 *    hızlı yanıt verebilmek için dilimli uyuma (sleep_interruptible) uygulanır.
 *  - Tampon doluysa üretici buffer_push() içinde otomatik bloke olur;
 *    simülasyon süresi dolduğunda OS_ERR_SHUTDOWN ile zarifçe sonlanır.
 */

#include "producer.h"
#include "logger.h"

#include <stdio.h>

/** Kapanış bayrağının denetleneceği en büyük tek uyku dilimi (ms) */
#define PRODUCER_SLEEP_SLICE_MS 25U

/**
 * @brief İş parçacığına özel, veri yarışmasız xorshift32 rastgele sayı üreteci.
 *
 * Windows MinGW-w64 ve Linux ortamlarında standart rand_r() farkı olmadan
 * %100 taşınabilir çalışır.
 *
 * @param state İş parçacığının yerel tohum değişkeni.
 * @return Yeni 32-bit sözde rastgele tamsayı.
 */
static unsigned int next_local_rand(unsigned int *state) {
    unsigned int x = (*state == 0U) ? 2463534242U : *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

/**
 * @brief Simülasyon sonlandırma bayrağına duyarlı milisaniye uyku yardımcısı.
 *
 * Kısa sürelerde (<= 25 ms) doğrudan sleep_ms() çağırarak ek yük oluşturmaz;
 * uzun sürelerde 25 ms'lik dilimlerle stop_flag'ı kontrol ederek kapanışta
 * gereksiz beklemeyi önler.
 */
static void sleep_interruptible(unsigned int total_ms, atomic_bool *stop_flag) {
    unsigned int remaining = total_ms;
    while (remaining > 0U && !atomic_load(stop_flag)) {
        unsigned int step = (remaining > PRODUCER_SLEEP_SLICE_MS)
                                ? PRODUCER_SLEEP_SLICE_MS
                                : remaining;
        sleep_ms(step);
        remaining -= step;
    }
}

void *producer_thread_func(void *arg) {
    ProducerArgs *args = (ProducerArgs *)arg;

    /* Temel argüman geçerliliği kontrolü */
    if (args == NULL || args->config == NULL ||
        args->out_buffer == NULL || args->stop_flag == NULL) {
        logger_log(LOG_HATA, "producer_thread_func: Gecersiz arguman (NULL).");
        return NULL;
    }

    const ThreadConfig *cfg = args->config;
    BoundedBuffer *out_buf  = args->out_buffer;

    /* Her üreticinin farklı sayı dizisi üretmesi için benzersiz yerel tohum */
    unsigned int rng_state = args->seed ^ ((unsigned int)(cfg->id + 1) * 2654435761U);
    if (rng_state == 0U) {
        rng_state = (unsigned int)(cfg->id + 17) * 1013904223U;
    }

    logger_log(LOG_BILGI,
               "Uretici %s baslatildi (hedef tampon: %s, aralik: %u ms).",
               cfg->name, out_buf->name, cfg->interval_ms);

    /* Ana üretim döngüsü: simülasyon süresi bitene kadar çalış */
    while (!atomic_load(args->stop_flag)) {
        /* 1000..9999 aralığında okunabilir bir tamsayı öğe üret */
        int item = (int)(next_local_rand(&rng_state) % 9000U) + 1000;

        /* Öğeyi paylaşılan sınırlı tampona ekle (tampon doluysa burada bloke olur) */
        OsStatus st = buffer_push(out_buf, item, cfg->id, cfg->name);

        if (st == OS_ERR_SHUTDOWN) {
            /* Simülasyon süresi doldu, döngüden temiz şekilde çık */
            break;
        }
        if (st == OS_ERR_ABORTED) {
            /* Kurtarma nedeniyle bekleme iptal edildiyse kısa geri çekilme yap */
            sleep_interruptible(5U, args->stop_flag);
            continue;
        }
        if (st != OS_OK) {
            logger_log(LOG_HATA,
                       "Uretici %s tampona ekleme hatasi (%s): %s",
                       cfg->name, out_buf->name, os_status_str(st));
            break;
        }

        /* Yapılandırılan üretim aralığı kadar uyu (PDF: sleep() zamanlaması) */
        sleep_interruptible(cfg->interval_ms, args->stop_flag);
    }

    logger_log(LOG_BILGI, "Uretici %s sonlandirildi.", cfg->name);
    return NULL;
}
