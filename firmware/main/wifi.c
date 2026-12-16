#include "wifi.h"

#include "esp_bit_defs.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_netif_types.h"
#include "esp_wifi.h"
#include "event_mgr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "sdkconfig.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define ESP_WIFI_SAE_MODE WPA3_SAE_PWE_BOTH
#define ESP_WIFI_SCAN_AUTH_MODE_THRESHOLD WIFI_AUTH_WPA2_PSK

/* Module variables
 * by wifi_module_init/wifi_module_destroy
 */
static const char *TAG = "WIFI_MODULE";
static SemaphoreHandle_t mutex = NULL;

/* WI-FI variables */
static bool s_initialized = false;
static int s_retry_num = 0;
static bool s_got_ip = false;
static uint8_t s_ip4[4];
static esp_event_handler_instance_t s_instance_any_id = NULL;
static esp_event_handler_instance_t s_instance_got_ip = NULL;
static esp_netif_t *s_netif_hndl = NULL;
static uint8_t s_mac[6] = {0};

/* Functions */

static void wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id,
                               void *event_data) {
    if (event_base != WIFI_EVENT) {
        ESP_LOGE(TAG, "Incorrect event_base=%s", event_base);
        return;
    }

    switch (event_id) {
        case WIFI_EVENT_STA_START:
            ESP_LOGI(TAG, "WiFi STA started, connecting...");
            esp_wifi_connect();
            break;
        case WIFI_EVENT_STA_DISCONNECTED: {
            wifi_event_sta_disconnected_t *disc = (wifi_event_sta_disconnected_t *)event_data;
            ESP_LOGW(TAG, "WiFi disconnected. Reason: %d", disc->reason);

            if (s_retry_num < CONFIG_WIFI_MAXIMUM_RETRY) {
                esp_wifi_connect();
                s_retry_num++;
                ESP_LOGW(TAG, "retry to connect to the AP %d/%d", s_retry_num,
                         CONFIG_WIFI_MAXIMUM_RETRY);
            } else {
                event_mgr_send_event(EV_WIFI_INIT_ERROR);
            }
            ESP_LOGI(TAG, "connect to the AP fail");
            break;
        }
        case WIFI_EVENT_STA_CONNECTED: {
            wifi_event_sta_connected_t *conn = (wifi_event_sta_connected_t *)event_data;
            ESP_LOGI(TAG, "Connected to AP: %s (channel: %d)", conn->ssid, conn->channel);
            break;
        }
        default:
            break;
    }
}

static void ip_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id,
                             void *event_data) {
    if (event_base != IP_EVENT) {
        ESP_LOGE(TAG, "Incorrect event_base=%s", event_base);
        return;
    }

    ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;

    switch (event_id) {
        case IP_EVENT_STA_GOT_IP: {
            s_ip4[0] = esp_ip4_addr1(&event->ip_info.ip);
            s_ip4[1] = esp_ip4_addr2(&event->ip_info.ip);
            s_ip4[2] = esp_ip4_addr3(&event->ip_info.ip);
            s_ip4[3] = esp_ip4_addr4(&event->ip_info.ip);
            ESP_LOGI(TAG, "got ip: %d.%d.%d.%d", s_ip4[0], s_ip4[1], s_ip4[2], s_ip4[3]);
            s_retry_num = 0;
            s_got_ip = true;
            event_mgr_send_event(EV_WIFI_INIT_SUCCESS);
            break;
        }
        default:
            break;
    }
}

bool wifi_init(void) {
    if (xSemaphoreTake(mutex, pdMS_TO_TICKS(100)) != pdTRUE) {
        ESP_LOGE(TAG, "%s: failed to take mutex", __func__);
        return false;
    }
    if (s_initialized) {
        ESP_LOGW(TAG, "%s: WI-FI already initialized");
        xSemaphoreGive(mutex);
        return true;
    }
    esp_err_t err;

    s_netif_hndl = esp_netif_create_default_wifi_sta();
    if (s_netif_hndl == NULL) {
        ESP_LOGE(TAG, "%s: esp_netif_create_default_wifi_sta failed", __func__);
        goto error;
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_wifi_init failed: %s", esp_err_to_name(err));
        goto error;
    }

    err = esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler,
                                              NULL, &s_instance_any_id);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_event_handler_instance_register failed: %s", esp_err_to_name(err));
        goto error;
    }
    err = esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &ip_event_handler,
                                              NULL, &s_instance_got_ip);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_event_handler_instance_register failed: %s", esp_err_to_name(err));
        goto error;
    }

    wifi_config_t wifi_config = {
        .sta =
            {
                .ssid = CONFIG_WIFI_SSID,
                .password = CONFIG_WIFI_PASSWORD,
                .threshold.authmode = ESP_WIFI_SCAN_AUTH_MODE_THRESHOLD,
                .sae_pwe_h2e = ESP_WIFI_SAE_MODE,
                .sae_h2e_identifier = CONFIG_WIFI_PW_ID,
            },
    };
    err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_wifi_set_mode failed: %s", esp_err_to_name(err));
        goto error;
    }
    err = esp_wifi_set_config(WIFI_IF_STA, &wifi_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_wifi_set_config failed: %s", esp_err_to_name(err));
        goto error;
    }
    err = esp_wifi_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_wifi_start failed: %s", esp_err_to_name(err));
        goto error;
    }

    ESP_LOGI(TAG, "wifi_init_sta finished");

    s_initialized = true;
    s_got_ip = false;
    s_retry_num = 0;
    xSemaphoreGive(mutex);
    return true;

error:
    xSemaphoreGive(mutex);
    wifi_destroy();
    return false;
}

const uint8_t *get_ip4(void) {
    if (!s_got_ip) {
        return NULL;
    }
    return s_ip4;
}

bool wifi_destroy(void) {
    if (xSemaphoreTake(mutex, pdMS_TO_TICKS(100)) != pdTRUE) {
        ESP_LOGE(TAG, "%s: failed to take mutex", __func__);
        return false;
    }
    if (!s_initialized) {
        ESP_LOGW(TAG, "%s: WI-FI not initialized");
        xSemaphoreGive(mutex);
        return false;
    }

    wifi_mode_t mode;
    esp_err_t err;

    s_got_ip = false;

    err = esp_wifi_get_mode(&mode);
    if (err == ESP_ERR_WIFI_NOT_INIT) {
        ESP_LOGW(TAG, "WiFi did not initialize");
        if (s_netif_hndl != NULL) {
            esp_netif_destroy_default_wifi(s_netif_hndl);
            s_netif_hndl = NULL;
        }
        xSemaphoreGive(mutex);
        return false;
    } else if (err != ESP_OK) {
        ESP_LOGE(TAG, "WiFi error: %s", esp_err_to_name(err));
        xSemaphoreGive(mutex);
        return false;
    }
    s_initialized = false;

    err = esp_wifi_disconnect();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_disconnect: %s", esp_err_to_name(err));
    }
    vTaskDelay(pdMS_TO_TICKS(100));

    err = esp_wifi_stop();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_stop: %s", esp_err_to_name(err));
    }

    if (s_instance_any_id != NULL) {
        esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, s_instance_any_id);
        s_instance_any_id = NULL;
    }
    if (s_instance_got_ip != NULL) {
        esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, s_instance_got_ip);
        s_instance_got_ip = NULL;
    }

    esp_wifi_deinit();

    if (s_netif_hndl != NULL) {
        esp_netif_destroy_default_wifi(s_netif_hndl);
        s_netif_hndl = NULL;
    }

    xSemaphoreGive(mutex);
    ESP_LOGI(TAG, "esp wifi deinitialized");
    return true;
}

static void mac_init(void) {
    esp_err_t err = esp_read_mac(s_mac, ESP_MAC_WIFI_STA);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_read_mac failed: %s. Generating random mac address",
                 esp_err_to_name(err), __func__);
    }
}

bool wifi_module_init(void) {
    esp_err_t err;

    err = esp_read_mac(s_mac, ESP_MAC_WIFI_STA);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_read_mac failed: %s", __func__, esp_err_to_name(err));
        return false;
    }

    mutex = xSemaphoreCreateMutex();
    if (mutex == NULL) {
        return false;
    }

    err = esp_netif_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_netif_init failed: %s", esp_err_to_name(err));
        return false;
    }

    err = esp_event_loop_create_default();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%s: esp_event_loop_create_default failed: %s", esp_err_to_name(err));
        return false;
    }

    ESP_LOGI(TAG, "Wifi module initialized");
    return true;
}

void wifi_module_destroy(void) {
    if (mutex != NULL) {
        vSemaphoreDelete(mutex);
        mutex = NULL;
    }

    /*esp_netif_deinit();*/
}

const uint8_t *get_mac(void) {
    return s_mac;
}
