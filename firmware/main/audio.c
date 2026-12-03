#include "audio.h"

#include "driver/i2s_std.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/ringbuf.h"

#include <stdatomic.h>
#include <stdbool.h>

static const char *TAG = "AUDIO";

static Audio audio = {
    .initialized = false,
    .running = ATOMIC_VAR_INIT(false),

    .ringbuf = NULL,
    .i2s_chan = NULL,
    .i2s_task = NULL,

    .packets_lost = 0,
};

static void i2s_destroy(void) {
    if (audio.i2s_chan != NULL) {
        i2s_del_channel(audio.i2s_chan);
        audio.i2s_chan = NULL;
        ESP_LOGD(TAG, "%s: i2s channel destroyed", __func__);
    }
}

static bool i2s_init(void) {
    esp_err_t ret;
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    ret = i2s_new_channel(&chan_cfg, &audio.i2s_chan, NULL);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "%s: i2s_new_channel failed: %s", __func__, esp_err_to_name(ret));
        i2s_destroy();
        return false;
    }

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(44100),
        .slot_cfg =
            I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg =
            {
                .mclk = I2S_GPIO_UNUSED,
                .bclk = I2S_BCK_IO,
                .ws = I2S_WS_IO,
                .dout = I2S_DO_IO,
                .din = I2S_GPIO_UNUSED,
                .invert_flags =
                    {
                        .mclk_inv = false,
                        .bclk_inv = false,
                        .ws_inv = false,
                    },
            },
    };

    ret = i2s_channel_init_std_mode(audio.i2s_chan, &std_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "%s: i2s_channel_init_std_mode failed: %s", __func__, esp_err_to_name(ret));
        i2s_destroy();
        return false;
    }

    ret = i2s_channel_enable(audio.i2s_chan);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "%s: i2s_channel_enable failed: %s", __func__, esp_err_to_name(ret));
        i2s_destroy();
        return false;
    }

    ESP_LOGI(TAG, "%s: I2S initialized (BCK=%d, WS=%d, DOUT=%d)", __func__, I2S_BCK_IO, I2S_WS_IO,
             I2S_DO_IO);
    return true;
}

static void i2s_output_task(void *arg) {
    size_t item_size;
    uint8_t *data;

    while (atomic_load(&audio.running)) {
        data = (uint8_t *)xRingbufferReceive(audio.ringbuf, &item_size, portMAX_DELAY);
        if (data != NULL && item_size > 0) {
            size_t bytes_written = 0;
            i2s_channel_write(audio.i2s_chan, data, item_size, &bytes_written, portMAX_DELAY);
            vRingbufferReturnItem(audio.ringbuf, (void *)data);
        }
    }

    vTaskDelete(NULL);
    audio.i2s_task = NULL;
    ESP_LOGI(TAG, "%s: i2s output task stopped", __func__);
}

bool audio_init(void) {
    if (audio.initialized) {
        ESP_LOGE(TAG, "%s: Audio already initialized", __func__);
        return false;
    }

    audio.ringbuf = xRingbufferCreate(RINGBUF_SIZE, RINGBUF_TYPE_BYTEBUF);
    if (audio.ringbuf == NULL) {
        ESP_LOGE(TAG, "%s: Ringbuf init failed", __func__);
        audio_destroy();
        return false;
    }

    atomic_store(&audio.running, true);
    if (xTaskCreate(i2s_output_task, "i2s_out", 4096, NULL, 5, &audio.i2s_task) != pdTRUE) {
        ESP_LOGE(TAG, "%s: Failed to create i2s task", __func__);
        audio_destroy();
        return false;
    }

    ESP_LOGI(TAG, "%s: Ringbuf initialized successfully", __func__);
    audio.initialized = true;
    return true;
}

void audio_destroy(void) {
    atomic_store(&audio.running, false);
    if (audio.i2s_task != NULL) {
        ESP_LOGW(TAG, "%s: Force i2s task stop", __func__);
        vTaskDelete(audio.i2s_task);
        audio.i2s_task = NULL;
    }

    if (audio.ringbuf != NULL) {
        vRingbufferDelete(audio.ringbuf);
        audio.ringbuf = NULL;
    }
    audio.initialized = false;
}

void audio_data_cb(const uint8_t *buf, size_t len) {
    if (audio.ringbuf != NULL && len > 0) {
        if (xRingbufferSend(audio.ringbuf, buf, len, 0) != pdTRUE) {
            audio.packets_lost++;
        }
    }
}

bool audio_update_sample_rate(uint16_t sample_rate) {
    if (audio.i2s_chan == NULL) return false;
    i2s_channel_disable(audio.i2s_chan);
    i2s_std_clk_config_t clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(sample_rate);
    esp_err_t ret = i2s_channel_reconfig_std_clock(audio.i2s_chan, &clk_cfg);
    i2s_channel_enable(audio.i2s_chan);
    return ret == ESP_OK;
}
