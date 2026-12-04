#include "audio.h"

#include "driver/i2s_std.h"
#include "esp_err.h"
#include "esp_log.h"
#include "event_mgr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/ringbuf.h"
#include "sdkconfig.h"

#include <stdatomic.h>
#include <stdbool.h>

static const char *TAG = "AUDIO";

static Audio s_audio = {
    .initialized = false,
    .running = ATOMIC_VAR_INIT(false),

    .ringbuf = NULL,
    .i2s_chan = NULL,
    .i2s_task = NULL,

    .sample_rate = ATOMIC_VAR_INIT(CONFIG_DEFAULT_SAMPLE_RATE),

    .packets_lost = 0,
};

static void i2s_destroy(void) {
    if (s_audio.i2s_chan != NULL) {
        i2s_del_channel(s_audio.i2s_chan);
        s_audio.i2s_chan = NULL;
        ESP_LOGD(TAG, "%s: i2s channel destroyed", __func__);
    }
}

static bool i2s_init(void) {
    esp_err_t ret;
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    ret = i2s_new_channel(&chan_cfg, &s_audio.i2s_chan, NULL);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "%s: i2s_new_channel failed: %s", __func__, esp_err_to_name(ret));
        i2s_destroy();
        return false;
    }

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(atomic_load(&s_audio.sample_rate)),
        .slot_cfg =
            I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg =
            {
                .mclk = I2S_GPIO_UNUSED,
                .bclk = CONFIG_I2S_BCLK_GPIO,
                .ws = CONFIG_I2S_WS_GPIO,
                .dout = CONFIG_I2S_DOUT_GPIO,
                .din = I2S_GPIO_UNUSED,
                .invert_flags =
                    {
                        .mclk_inv = false,
                        .bclk_inv = false,
                        .ws_inv = false,
                    },
            },
    };

    ret = i2s_channel_init_std_mode(s_audio.i2s_chan, &std_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "%s: i2s_channel_init_std_mode failed: %s", __func__, esp_err_to_name(ret));
        i2s_destroy();
        return false;
    }

    ret = i2s_channel_enable(s_audio.i2s_chan);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "%s: i2s_channel_enable failed: %s", __func__, esp_err_to_name(ret));
        i2s_destroy();
        return false;
    }

    ESP_LOGI(TAG, "%s: I2S initialized (BCK=%d, WS=%d, DOUT=%d)", __func__, CONFIG_I2S_BCLK_GPIO,
             CONFIG_I2S_WS_GPIO, CONFIG_I2S_DOUT_GPIO);
    return true;
}

static void i2s_output_task(void *arg) {
    size_t item_size;
    uint8_t *data;

    while (atomic_load(&s_audio.running)) {
        data = (uint8_t *)xRingbufferReceive(s_audio.ringbuf, &item_size, portMAX_DELAY);
        if (data != NULL && item_size > 0) {
            size_t bytes_written = 0;
            i2s_channel_write(s_audio.i2s_chan, data, item_size, &bytes_written, portMAX_DELAY);
            vRingbufferReturnItem(s_audio.ringbuf, (void *)data);
        }
    }

    vTaskDelete(NULL);
    s_audio.i2s_task = NULL;
    ESP_LOGI(TAG, "%s: i2s output task stopped", __func__);
}

bool audio_init(void) {
    if (s_audio.initialized) {
        /* This should not be reachable; it is a program error. */
        ESP_LOGE(TAG, "%s: Audio already initialized", __func__);
        event_mgr_send_event(EV_RUNTIME_ERROR);
        return false;
    }

    s_audio.ringbuf = xRingbufferCreate(RINGBUF_SIZE, RINGBUF_TYPE_BYTEBUF);
    if (s_audio.ringbuf == NULL) {
        ESP_LOGE(TAG, "%s: Ringbuf init failed", __func__);
        goto error;
    }

    atomic_store(&s_audio.running, true);
    if (xTaskCreate(i2s_output_task, "i2s_out", 4096, NULL, 5, &s_audio.i2s_task) != pdTRUE) {
        ESP_LOGE(TAG, "%s: Failed to create i2s task", __func__);
        goto error;
    }

    if (!i2s_init()) {
        ESP_LOGE(TAG, "%s: i2s_init failed");
        goto error;
    }

    ESP_LOGI(TAG, "%s: audio initialized successfully", __func__);
    event_mgr_send_event(EV_AUDIO_INIT_SUCCESS);
    s_audio.initialized = true;
    return true;

error:
    ESP_LOGE(TAG, "%s: audio initialization failed");
    audio_destroy();
    event_mgr_send_event(EV_AUDIO_INIT_ERROR);
    return false;
}

bool audio_destroy(void) {
    atomic_store(&s_audio.running, false);
    if (s_audio.i2s_task != NULL) {
        ESP_LOGW(TAG, "%s: Force i2s task stop", __func__);
        vTaskDelete(s_audio.i2s_task);
        s_audio.i2s_task = NULL;
    }

    if (s_audio.ringbuf != NULL) {
        vRingbufferDelete(s_audio.ringbuf);
        s_audio.ringbuf = NULL;
    }

    i2s_destroy();

    s_audio.initialized = false;
    ESP_LOGI(TAG, "%s: audio destroyed successfully");

    return true;
}

void audio_data_cb(const uint8_t *buf, size_t len) {
    if (s_audio.ringbuf != NULL && len > 0) {
        if (xRingbufferSend(s_audio.ringbuf, buf, len, 0) != pdTRUE) {
            s_audio.packets_lost++;
        }
    }
}

bool audio_update_sample_rate(uint16_t sample_rate) {
    if (s_audio.i2s_chan == NULL) return false;
    if (atomic_load(&s_audio.sample_rate) == sample_rate) return true;

    i2s_channel_disable(s_audio.i2s_chan);
    i2s_std_clk_config_t clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(sample_rate);
    esp_err_t ret = i2s_channel_reconfig_std_clock(s_audio.i2s_chan, &clk_cfg);
    i2s_channel_enable(s_audio.i2s_chan);

    if (ret == ESP_OK) {
        atomic_store(&s_audio.sample_rate, sample_rate);
        return true;
    }
    return false;
}
