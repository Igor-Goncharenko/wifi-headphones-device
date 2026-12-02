#include "esp_log.h"

#define TAG (__func__)

#include "event_mgr.h"

void app_main(void) {
    if (!event_mgr_init()) {
        ESP_LOGE(TAG, "Failed to start Event Manager");
        return;
    }
}
