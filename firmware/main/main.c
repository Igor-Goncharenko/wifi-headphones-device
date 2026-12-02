#include "esp_err.h"
#include "esp_log.h"
#include "nvs_flash.h"

#define TAG (__func__)

#include "event_mgr.h"

void app_main(void) {
    esp_err_t ret;

    ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    if (!event_mgr_init()) {
        ESP_LOGE(TAG, "Failed to start Event Manager");
        return;
    }
}
