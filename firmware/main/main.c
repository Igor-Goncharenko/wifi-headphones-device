#include "esp_err.h"
#include "esp_log.h"
#include "event_mgr.h"
#include "nvs_flash.h"

static const char *TAG = "MAIN";

void app_main(void) {
    esp_err_t ret;

    ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    if (!event_mgr_init()) {
        ESP_LOGE(TAG, "%s: Failed to start Event Manager", __func__);
        return;
    }

    ESP_LOGI(TAG, "%s: Main finished", __func__);
}
