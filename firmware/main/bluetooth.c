#include "bluetooth.h"

#include "audio.h"
#include "esp_a2dp_api.h"
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_gap_bt_api.h"
#include "esp_log.h"
#include "event_mgr.h"
#include "sdkconfig.h"

#include <stdatomic.h>
#include <stdbool.h>

static _Atomic uint16_t s_sample_rate = ATOMIC_VAR_INIT(CONFIG_DEFAULT_SAMPLE_RATE);

static const char *TAG = "BT_APP";

static void a2dp_data_cb(const uint8_t *buf, uint32_t len) {
    audio_data_cb(buf, len);
}

static void a2dp_event_cb(esp_a2d_cb_event_t event, esp_a2d_cb_param_t *param) {
    switch (event) {
        case ESP_A2D_CONNECTION_STATE_EVT:
            ESP_LOGI(TAG, "%s: A2DP connection state: %d", __func__, param->conn_stat.state);
            break;

        case ESP_A2D_AUDIO_CFG_EVT: {
            esp_a2d_cb_param_t *a2d = param;
            if (a2d->audio_cfg.mcc.type == ESP_A2D_MCT_SBC) {
                uint8_t f = a2d->audio_cfg.mcc.cie.sbc_info.samp_freq;
                uint16_t new_sample_rate = CONFIG_DEFAULT_SAMPLE_RATE;
                if ((f & 0x10) != 0) {
                    new_sample_rate = 48000;
                } else if ((f & 0x20) != 0) {
                    new_sample_rate = 44100;
                } else if ((f & 0x40) != 0) {
                    new_sample_rate = 32000;
                }

                ESP_LOGI(TAG, "%s: SBC configured, setting I2S sample rate to %d Hz", __func__,
                         new_sample_rate);
                event_mgr_send_event(EV_BTH_SAMPLE_RATE_CHANGED);
                atomic_store(&s_sample_rate, new_sample_rate);
            }
            break;
        }

        case ESP_A2D_AUDIO_STATE_EVT:
            ESP_LOGI(TAG, "%s: A2DP audio state: %d", __func__, param->audio_stat.state);
            break;

        default:
            break;
    }
}

static void bt_app_gap_cb(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param) {
    switch (event) {
        case ESP_BT_GAP_AUTH_CMPL_EVT:
            if (param->auth_cmpl.stat == ESP_BT_STATUS_SUCCESS) {
                ESP_LOGI(TAG, "Authentication success: %s", param->auth_cmpl.device_name);
            } else {
                ESP_LOGE(TAG, "Authentication failed, status: %d", param->auth_cmpl.stat);
            }
            break;
        case ESP_BT_GAP_CFM_REQ_EVT:
            esp_bt_gap_ssp_confirm_reply(param->cfm_req.bda, true);
            break;
        default:
            break;
    }
}

bool bth_init(void) {
    esp_err_t ret;
    esp_bt_controller_config_t bt_cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();

    ret = esp_bt_controller_init(&bt_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_bt_controller_init failed: %s", __func__, esp_err_to_name(ret));
        goto error;
    }

    ret = esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_bt_controller_enable failed: %s", __func__, esp_err_to_name(ret));
        goto error;
    }

    ret = esp_bluedroid_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_bluedroid_init failed: %s", __func__, esp_err_to_name(ret));
        goto error;
    }

    ret = esp_bluedroid_enable();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_bluedroid_enable failed: %s", __func__, esp_err_to_name(ret));
        goto error;
    }

    ret = esp_a2d_register_callback(a2dp_event_cb);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_a2d_register_callback failed: %s", __func__, esp_err_to_name(ret));
        goto error;
    }

    ret = esp_a2d_sink_register_data_callback(a2dp_data_cb);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_a2d_sink_register_data_callback failed: %s", __func__,
                 esp_err_to_name(ret));
        goto error;
    }

    ret = esp_a2d_sink_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_a2d_sink_init failed: %s", __func__, esp_err_to_name(ret));
        goto error;
    }

    ret = esp_bt_gap_set_device_name("ESP_SPEAKER");
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_bt_gap_set_device_name failed: %s", __func__, esp_err_to_name(ret));
        goto error;
    }

    ret = esp_bt_gap_register_callback(bt_app_gap_cb);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_bt_gap_register_callback failed: %s", __func__,
                 esp_err_to_name(ret));
        goto error;
    }

    ret = esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_bt_gap_set_scan_mode failed: %s", __func__, esp_err_to_name(ret));
        goto error;
    }

    ESP_LOGI(TAG, "%s: Bluetooth A2DP Sink ready. Device name: ESP_SPEAKER", __func__);
    event_mgr_send_event(EV_BTH_INIT_SUCCESS);
    return true;

error:
    bth_destroy();
    event_mgr_send_event(EV_BTH_INIT_ERROR);
    return false;
}

bool bth_destroy(void) {
    ESP_LOGI(TAG, "%s: Starting Bluetooth destroy sequence...", __func__);

    esp_err_t ret = esp_bluedroid_disable();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "%s: esp_bluedroid_disable failed: %s", __func__, esp_err_to_name(ret));
    }

    ret = esp_bluedroid_deinit();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "%s: esp_bluedroid_deinit failed: %s", __func__, esp_err_to_name(ret));
    }

    ret = esp_bt_controller_disable();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "%s: esp_bt_controller_disable failed: %s", __func__, esp_err_to_name(ret));
    }

    ret = esp_bt_controller_deinit();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "%s: esp_bt_controller_deinit failed: %s", __func__, esp_err_to_name(ret));
    }

    ret = esp_a2d_sink_deinit();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "%s: esp_a2d_sink_deinit failed: %s", __func__, esp_err_to_name(ret));
    }

    ESP_LOGI(TAG, "%s: Bluetooth destroy sequence completed.", __func__);

    return true;
}

uint16_t bth_get_sample_rate(void) {
    return atomic_load(&s_sample_rate);
}
