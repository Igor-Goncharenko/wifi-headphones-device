#include "bluetooth.h"

#include "audio.h"
#include "esp_a2dp_api.h"
#include "esp_avrc_api.h"
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_gap_bt_api.h"
#include "esp_log.h"
#include "event_mgr.h"
#include "sdkconfig.h"

#include <inttypes.h>
#include <stdatomic.h>
#include <stdbool.h>

static _Atomic uint16_t s_sample_rate = ATOMIC_VAR_INIT(CONFIG_DEFAULT_SAMPLE_RATE);
static _Atomic uint8_t s_current_volume = ATOMIC_VAR_INIT(0x7f);
static _Atomic uint8_t s_tl_counter = ATOMIC_VAR_INIT(0);

static const char *TAG = "BT_APP";

static void a2dp_data_cb(const uint8_t *buf, uint32_t len) {
    audio_data_cb(buf, len);
}

static void a2dp_event_cb(esp_a2d_cb_event_t event, esp_a2d_cb_param_t *param) {
    switch (event) {
        case ESP_A2D_CONNECTION_STATE_EVT: {
            if (param->conn_stat.state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
                ESP_LOGI(TAG, "A2DP disconnected");
                event_mgr_send_event(EV_BTH_DISCONNECTED);
            } else if (param->conn_stat.state == ESP_A2D_CONNECTION_STATE_CONNECTED) {
                ESP_LOGI(TAG, "A2DP connected");
            }
            break;
        }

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
            ESP_LOGI(TAG, "%s: event: %d", __func__, event);
            break;
    }
}

static void bt_app_avrc_tg_cb(esp_avrc_tg_cb_event_t event, esp_avrc_tg_cb_param_t *param) {
    switch (event) {
        case ESP_AVRC_TG_CONNECTION_STATE_EVT:
            ESP_LOGI(TAG, "AVRC TG connected: %d", param->conn_stat.connected);
            break;

        /* The host requests notification registration, typically for volume events. */
        case ESP_AVRC_TG_REGISTER_NOTIFICATION_EVT: {
            if (param->reg_ntf.event_id == ESP_AVRC_RN_VOLUME_CHANGE) {
                ESP_LOGI(TAG, "Host requests volume notification registration");
                /* Respond with INTERIM, indicating that the notification has been received but the
                 * value has not yet changed. */
                esp_avrc_rn_param_t rn_param;
                rn_param.volume = atomic_load(&s_current_volume);
                esp_avrc_tg_send_rn_rsp(ESP_AVRC_RN_VOLUME_CHANGE, ESP_AVRC_RN_RSP_INTERIM,
                                        &rn_param);
            }
            break;
        }
        /* The host has set the absolute volume */
        case ESP_AVRC_TG_SET_ABSOLUTE_VOLUME_CMD_EVT: {
            ESP_LOGI(TAG, "Host set volume to %d (0-127)", param->set_abs_vol.volume);
            atomic_store(&s_current_volume, param->set_abs_vol.volume);
            esp_avrc_rn_param_t rn_param;
            rn_param.volume = param->set_abs_vol.volume;
            esp_avrc_tg_send_rn_rsp(ESP_AVRC_RN_VOLUME_CHANGE, ESP_AVRC_RN_RSP_CHANGED, &rn_param);
            /* You can call the sound adjustment function here. */
            break;
        }
        default:
            ESP_LOGI(TAG, "%s: event: %d", __func__, event);
            break;
    }
}

static void bt_app_avrc_ct_cb(esp_avrc_ct_cb_event_t event, esp_avrc_ct_cb_param_t *param) {
    switch (event) {
        case ESP_AVRC_CT_CONNECTION_STATE_EVT:
            ESP_LOGI(TAG, "AVRC CT connected: %d", param->conn_stat.connected);
            break;

        case ESP_AVRC_CT_PASSTHROUGH_RSP_EVT:
            ESP_LOGI(TAG, "Passthrough response: key=0x%02x, state=%d, rsp=%d",
                     param->psth_rsp.key_code, param->psth_rsp.key_state, param->psth_rsp.rsp_code);
            break;
        default:
            break;
    }
}

static void bt_app_gap_cb(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param) {
    switch (event) {
        case ESP_BT_GAP_AUTH_CMPL_EVT: {
            if (param->auth_cmpl.stat == ESP_BT_STATUS_SUCCESS) {
                ESP_LOGI(TAG, "%s: authentication success: %s", __func__,
                         param->auth_cmpl.device_name);
                ESP_LOG_BUFFER_HEX(TAG, param->auth_cmpl.bda, ESP_BD_ADDR_LEN);
            } else {
                ESP_LOGE(TAG, "%s: authentication failed, status: %d", __func__,
                         param->auth_cmpl.stat);
            }
            ESP_LOGI(TAG, "%s: link key type of current link is: %d", __func__,
                     param->auth_cmpl.lk_type);
            break;
        }
        case ESP_BT_GAP_CFM_REQ_EVT: {
            ESP_LOGI(TAG, "ESP_BT_GAP_CFM_REQ_EVT Please compare the numeric value: %06" PRIu32,
                     param->cfm_req.num_val);
            esp_bt_gap_ssp_confirm_reply(param->cfm_req.bda, true);
            break;
        }
        default:
            ESP_LOGI(TAG, "%s: event: %d", __func__, event);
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

    ret = esp_avrc_tg_register_callback(bt_app_avrc_tg_cb);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_avrc_tg_register_callback failed: %s", __func__,
                 esp_err_to_name(ret));
        goto error;
    }
    ret = esp_avrc_tg_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_avrc_tg_init failed: %s", __func__, esp_err_to_name(ret));
        goto error;
    }

    ret = esp_avrc_ct_register_callback(bt_app_avrc_ct_cb);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_avrc_ct_register_callback failed: %s", __func__,
                 esp_err_to_name(ret));
        goto error;
    }
    ret = esp_avrc_ct_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_avrc_ct_init failed: %s", __func__, esp_err_to_name(ret));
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

    ret = esp_bt_gap_set_device_name(CONFIG_DEVICE_NAME);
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

    ESP_LOGI(TAG, "%s: Bluetooth A2DP Sink ready. Device name: %s", __func__, CONFIG_DEVICE_NAME);
    event_mgr_send_event(EV_BTH_INIT_SUCCESS);
    return true;

error:
    bth_destroy();
    event_mgr_send_event(EV_BTH_INIT_ERROR);
    return false;
}

bool bth_destroy(void) {
    esp_err_t ret;

    ESP_LOGI(TAG, "%s: Starting Bluetooth destroy sequence...", __func__);

    ret = esp_avrc_tg_deinit();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "%s: esp_avrc_tg_deinit failed: %s", __func__, esp_err_to_name(ret));
    }

    ret = esp_avrc_ct_deinit();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "%s: esp_avrc_ct_deinit failed: %s", __func__, esp_err_to_name(ret));
    }

    ret = esp_a2d_sink_deinit();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "%s: esp_a2d_sink_deinit failed: %s", __func__, esp_err_to_name(ret));
    }

    ret = esp_bluedroid_disable();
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

    ESP_LOGI(TAG, "%s: Bluetooth destroy sequence completed.", __func__);

    return true;
}

uint16_t bth_get_sample_rate(void) {
    return atomic_load(&s_sample_rate);
}

void bth_set_abs_volume(uint8_t volume) {
    uint8_t res_volume = (uint8_t)((uint32_t)0x7F * volume / 100);

    atomic_store(&s_current_volume, res_volume);

    uint8_t tl = atomic_fetch_add(&s_tl_counter, 1) & 0x0F; /* 0..15 */

    esp_err_t ret = esp_avrc_ct_send_set_absolute_volume_cmd(tl, res_volume);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to send absolute volume command: %s", esp_err_to_name(ret));
    }
}
