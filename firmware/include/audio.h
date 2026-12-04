#ifndef AUDIO_H
#define AUDIO_H

#include "driver/i2s_std.h"
#include "freertos/FreeRTOS.h"
#include "freertos/ringbuf.h"

#include <stdatomic.h>
#include <stdbool.h>

#define RINGBUF_SIZE (32 * 1024) /* 32 kb */

#define I2S_BCK_IO GPIO_NUM_26
#define I2S_WS_IO GPIO_NUM_25
#define I2S_DO_IO GPIO_NUM_22

typedef struct Audio {
    bool initialized;

    atomic_bool running;

    RingbufHandle_t ringbuf;
    i2s_chan_handle_t i2s_chan;
    TaskHandle_t i2s_task;

    uint64_t packets_lost;
} Audio;

bool audio_init(void);
bool audio_destroy(void);
void audio_data_cb(const uint8_t *buf, size_t len);
bool audio_update_sample_rate(uint16_t sample_rate);

#endif /* AUDIO_H */
