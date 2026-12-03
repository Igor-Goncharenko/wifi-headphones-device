#include "event_mgr.h"

#include "audio.h"
#include "bluetooth.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

#include <stdatomic.h>
#include <stddef.h>
#include <string.h>

static const char *TAG = "EVENT_MGR";

static SystemEventMgr mgr = {
    .initialized = false,
    .state = ST_UNINITIALIZED,
    .event_mtx = NULL,
    .event_queue = NULL,
    .actions_queue = NULL,
    .event_hndl = NULL,
    .actions_hndl = NULL,
    .running = ATOMIC_VAR_INIT(false),
};

/***** Actions *****/

static bool act_basic_init_cb(void) {
    ESP_LOGD(TAG, "%s: callback reached", __func__);

    bool ret = true;
    if (!(ret = audio_init())) {
        ESP_LOGE(TAG, "%s: audio_init failed", __func__);
    }

    SystemEvent res_event = (ret) ? EV_BASIC_INIT_SUCCESS : EV_BASIC_INIT_ERROR;
    if (!event_mgr_send_event(res_event)) {
        ESP_LOGE(TAG, "%s: event_mgr_send_event failed", __func__);
        return false;
    }
    return true;
}

static bool act_basic_destroy_cb(void) {
    ESP_LOGD(TAG, "%s: callback reached", __func__);
    audio_destroy();
    /* No event */
    return true;
}

static bool act_init_conn_mode_cb(void) {
    ESP_LOGD(TAG, "%s: callback reached", __func__);

    bool cond = true; /* NOTE: Here must be implementation */
    SystemEvent res_event = (cond) ? EV_BTH_INIT_REQ : EV_WIFI_INIT_REQ;
    if (!event_mgr_send_event(res_event)) {
        ESP_LOGE(TAG, "%s: event_mgr_send_event failed", __func__);
        return false;
    }
    return true;
}

static bool act_init_bth_cb(void) {
    ESP_LOGD(TAG, "%s: callback reached", __func__);
    bool ret;

    if (!(ret = bluetooth_init())) {
        ESP_LOGE(TAG, "%s: bluetooth_init failed", __func__);
    }
    SystemEvent event = (ret) ? EV_BTH_INIT_SUCCESS : EV_BTH_INIT_ERROR;
    if (!event_mgr_send_event(event)) {
        ESP_LOGE(TAG, "%s: event_mgr_send_event failed", __func__);
        return false;
    }
    return true;
}

static bool act_destroy_bth_cb(void) {
    ESP_LOGD(TAG, "%s: callback reached", __func__);
    bluetooth_destroy();
    /* No event */
    return true;
}

static bool act_init_wifi_cb(void) {
    ESP_LOGD(TAG, "%s: callback reached", __func__);
    /* NOTE: Here must be implementation */
    if (!event_mgr_send_event(EV_WIFI_INIT_SUCCESS)) {
        ESP_LOGE(TAG, "%s: event_mgr_send_event failed", __func__);
        return false;
    }
    return true;
}

static bool act_destroy_wifi_cb(void) {
    ESP_LOGD(TAG, "%s: callback reached", __func__);
    /* NOTE: Here must be implementation */

    /* No event */
    return true;
}

static bool act_start_discovery_cb(void) {
    ESP_LOGD(TAG, "%s: callback reached", __func__);
    /* NOTE: Here must be implementation */
    if (!event_mgr_send_event(EV_DISCOVERY_INIT_SUCCESS)) {
        ESP_LOGE(TAG, "%s: event_mgr_send_event failed", __func__);
        return false;
    }
    return true;
}

static bool act_stop_discovery_cb(void) {
    ESP_LOGD(TAG, "%s: callback reached", __func__);
    /* NOTE: Here must be implementation */

    /* No event */
    return true;
}

static bool act_cl_conn_init_cb(void) {
    ESP_LOGD(TAG, "%s: callback reached", __func__);
    /* NOTE: Here must be implementation */
    if (!event_mgr_send_event(EV_CL_CONN_INIT_SUCCESS)) {
        ESP_LOGE(TAG, "%s: event_mgr_send_event failed", __func__);
        return false;
    }
    return true;
}

static bool act_cl_conn_close_cb(void) {
    ESP_LOGD(TAG, "%s: callback reached", __func__);
    /* NOTE: Here must be implementation */

    /* No event */
    return true;
}

static bool act_restart_cb(void) {
    ESP_LOGD(TAG, "%s: callback reached", __func__);
    /* NOTE: Here must be implementation */
    if (!event_mgr_send_event(EV_RESTART_REQ)) {
        ESP_LOGE(TAG, "%s: event_mgr_send_event failed", __func__);
        return false;
    }
    return true;
}

static const SystemActionHandler ACTIONS[] = {
    {
        .action = ACT_NOP,
        .callback = NULL,
    },
    {
        .action = ACT_BASIC_INIT,
        .callback = act_basic_init_cb,
    },
    {
        .action = ACT_BASIC_DESTROY,
        .callback = act_basic_destroy_cb,
    },
    {
        .action = ACT_INIT_CONN_MODE,
        .callback = act_init_conn_mode_cb,
    },
    {
        .action = ACT_INIT_BTH,
        .callback = act_init_bth_cb,
    },
    {
        .action = ACT_DESTROY_BTH,
        .callback = act_destroy_bth_cb,
    },
    {
        .action = ACT_INIT_WIFI,
        .callback = act_init_wifi_cb,
    },
    {
        .action = ACT_DESTROY_WIFI,
        .callback = act_destroy_wifi_cb,
    },
    {
        .action = ACT_START_DISCOVERY,
        .callback = act_start_discovery_cb,
    },
    {
        .action = ACT_STOP_DISCOVERY,
        .callback = act_stop_discovery_cb,
    },
    {
        .action = ACT_CL_CONN_INIT,
        .callback = act_cl_conn_init_cb,
    },

    {
        .action = ACT_CL_CONN_CLOSE,
        .callback = act_cl_conn_close_cb,
    },
    {
        .action = ACT_RESTART_REQUEST,
        .callback = act_restart_cb,
    },
};
static const size_t N_ACTIONS = sizeof(ACTIONS) / sizeof(SystemActionHandler);

static bool handle_action(uint32_t actions) {
    bool ret = true;
    for (size_t i = 0; i < N_ACTIONS; i++) {
        if ((actions & ACTIONS[i].action) != 0) {
            if (ACTIONS[i].callback != NULL && !ACTIONS[i].callback()) {
                ESP_LOGD(TAG, "%s: Action 0x%02x callback failed", __func__, actions);
                ret = false;
            }
        }
    }
    return ret;
}

/***** Transitions *****/

static const SystemEventMgrTransition TRANSITIONS[] = {
    {
        .from = ST_ERROR,
        .event = EV_RESTART_REQ,
        .to = ST_UNINITIALIZED,
        .actions = ACT_CL_CONN_CLOSE | ACT_DESTROY_WIFI | ACT_DESTROY_BTH | ACT_BASIC_DESTROY,
    },

    /* Basic initialization */
    {
        .from = ST_UNINITIALIZED,
        .event = EV_BASIC_INIT_REQ,
        .to = ST_BASIC_INIT,
        .actions = ACT_BASIC_INIT,
    },
    {
        .from = ST_BASIC_INIT,
        .event = EV_BASIC_INIT_SUCCESS,
        .to = ST_BASIC_INIT_SUCCESS,
        .actions = ACT_INIT_CONN_MODE,
    },
    {
        .from = ST_BASIC_INIT,
        .event = EV_BASIC_INIT_ERROR,
        .to = ST_ERROR,
        .actions = ACT_RESTART_REQUEST,
    },

    /* Bluetooth transitions */
    {
        .from = ST_BTH_MOD_INIT,
        .event = EV_BTH_DISCONNECTED,
        .to = ST_BTH_MOD_INIT,
        .actions = ACT_INIT_BTH,
    },
    {
        .from = ST_BTH_MOD_INIT_SUCCESS,
        .event = EV_BTH_DISCONNECTED,
        .to = ST_BTH_MOD_INIT,
        .actions = ACT_INIT_BTH,
    },

    {
        .from = ST_BASIC_INIT_SUCCESS,
        .event = EV_BTH_INIT_REQ,
        .to = ST_BTH_MOD_INIT,
        .actions = ACT_INIT_BTH,
    },
    {
        .from = ST_BTH_MOD_INIT,
        .event = EV_BTH_INIT_SUCCESS,
        .to = ST_BTH_MOD_INIT_SUCCESS,
        .actions = ACT_NOP,
    },
    {
        .from = ST_BTH_MOD_INIT,
        .event = EV_BTH_INIT_ERROR,
        .to = ST_ERROR,
        .actions = ACT_DESTROY_BTH | ACT_RESTART_REQUEST,
    },

    /* WiFi transitions */
    {
        .from = ST_WIFI_MOD_INIT,
        .event = EV_WIFI_DISCONNECTED,
        .to = ST_WIFI_MOD_INIT,
        .actions = ACT_INIT_WIFI,
    },
    {
        .from = ST_WIFI_MOD_INIT_SUCCESS,
        .event = EV_WIFI_DISCONNECTED,
        .to = ST_WIFI_MOD_INIT,
        .actions = ACT_INIT_WIFI,
    },

    {
        .from = ST_BASIC_INIT_SUCCESS,
        .event = EV_WIFI_INIT_REQ,
        .to = ST_WIFI_MOD_INIT,
        .actions = ACT_INIT_WIFI,
    },
    {
        .from = ST_WIFI_MOD_INIT,
        .event = EV_WIFI_INIT_SUCCESS,
        .to = ST_WIFI_MOD_INIT_SUCCESS,
        .actions = ACT_NOP,
    },
    {
        .from = ST_WIFI_MOD_INIT,
        .event = EV_WIFI_INIT_ERROR,
        .to = ST_ERROR,
        .actions = ACT_RESTART_REQUEST,
    },

    /* discovery */
    {
        .from = ST_DISCOVERY_INIT,
        .event = EV_WIFI_DISCONNECTED,
        .to = ST_WIFI_MOD_INIT,
        .actions = ACT_INIT_WIFI,
    },
    {
        .from = ST_DISCOVERY_INIT_SUCCESS,
        .event = EV_WIFI_DISCONNECTED,
        .to = ST_WIFI_MOD_INIT,
        .actions = ACT_INIT_WIFI,
    },

    {
        .from = ST_WIFI_MOD_INIT_SUCCESS,
        .event = EV_WIFI_GOT_IP,
        .to = ST_DISCOVERY_INIT,
        .actions = ACT_START_DISCOVERY,
    },
    {
        .from = ST_DISCOVERY_INIT,
        .event = EV_DISCOVERY_INIT_SUCCESS,
        .to = ST_DISCOVERY_INIT_SUCCESS,
        .actions = ACT_NOP,
    },
    {
        .from = ST_DISCOVERY_INIT,
        .event = EV_DISCOVERY_INIT_ERROR,
        .to = ST_ERROR,
        .actions = ACT_RESTART_REQUEST,
    },

    /* client connection */
    {
        .from = ST_CL_CONN_INIT_SUCCESS,
        .event = EV_WIFI_DISCONNECTED,
        .to = ST_WIFI_MOD_INIT,
        .actions = ACT_INIT_WIFI,
    },
    {
        .from = ST_CL_CONN_INIT,
        .event = EV_WIFI_DISCONNECTED,
        .to = ST_WIFI_MOD_INIT,
        .actions = ACT_INIT_WIFI,
    },

    {
        .from = ST_DISCOVERY_INIT_SUCCESS,
        .event = EV_CLIENT_CONNECTED,
        .to = ST_CL_CONN_INIT,
        .actions = ACT_STOP_DISCOVERY | ACT_CL_CONN_INIT,
    },
    {
        .from = ST_CL_CONN_INIT,
        .event = EV_CL_CONN_INIT_SUCCESS,
        .to = ST_CL_CONN_INIT_SUCCESS,
        .actions = ACT_NOP,
    },
    {
        .from = ST_CL_CONN_INIT,
        .event = EV_CL_CONN_INIT_ERROR,
        .to = ST_DISCOVERY_INIT,
        .actions = ACT_START_DISCOVERY,
    },
    {
        .from = ST_CL_CONN_INIT_SUCCESS,
        .event = EV_CL_CONN_DISCONNECT,
        .to = ST_DISCOVERY_INIT,
        .actions = ACT_CL_CONN_CLOSE | ACT_START_DISCOVERY,
    },
    {
        .from = ST_CL_CONN_INIT_SUCCESS,
        .event = EV_CL_CONN_LOST_CONNECTION,
        .to = ST_DISCOVERY_INIT,
        .actions = ACT_CL_CONN_CLOSE | ACT_START_DISCOVERY,
    },
};
static const size_t N_TRANSITIONS = sizeof(TRANSITIONS) / sizeof(SystemEventMgrTransition);

static const SystemEventMgrTransition *find_transition(SystemState state, SystemEvent event) {
    for (size_t i = 0; i < N_TRANSITIONS; i++) {
        if (TRANSITIONS[i].from == state && TRANSITIONS[i].event == event) {
            return &TRANSITIONS[i];
        }
    }
    return NULL;
}

static void handle_event(SystemEvent event) {
    ESP_LOGI(TAG, "%s: Handling event=0x%02x, state=0x%02x", __func__, event, mgr.state);

    if (mgr.state == ST_ERROR) {
        ESP_LOGW(TAG, "%s: In 'ST_ERROR' state, ignoring event 0x%02x", __func__, event);
        return;
    }

    const SystemEventMgrTransition *t = find_transition(mgr.state, event);

    if (t != NULL) {
        if (!xQueueSend(mgr.actions_queue, &t->actions, pdMS_TO_TICKS(100))) {
            ESP_LOGW(TAG, "%s: Event queue full, dropping event 0x%X", __func__, event);
        } else {
            mgr.state = t->to;
        }
    } else {
        ESP_LOGE(TAG, "%s: Incorrect transition: state(0x%02x) -> event(0x%02x)", __func__,
                 mgr.state, event);
    }
}

/***** other static functions *****/

static void event_mgr_event_task(void *arg) {
    SystemEvent event;

    ESP_LOGI(TAG, "%s: Event Manager Actions task started", __func__);

    while (atomic_load(&mgr.running)) {
        if (xQueueReceive(mgr.event_queue, &event, pdMS_TO_TICKS(1000)) == pdTRUE) {
            handle_event(event);
        }
    }

    mgr.event_hndl = NULL;
    vTaskDelete(NULL);
}

static void event_mgr_actions_task(void *arg) {
    SystemAction action;

    ESP_LOGI(TAG, "%s: Event Manager Actions task started", __func__);

    while (atomic_load(&mgr.running)) {
        if (xQueueReceive(mgr.actions_queue, &action, pdMS_TO_TICKS(1000)) == pdTRUE) {
            handle_action(action);
        }
    }

    mgr.actions_hndl = NULL;
    vTaskDelete(NULL);
}

/***** api functions *****/

bool event_mgr_init(void) {
    if (mgr.initialized) {
        ESP_LOGW(TAG, "%s: Event manager already initialized", __func__);
        return false;
    }

    mgr.event_queue = xQueueCreate(EVENT_MGR_EVENT_QUEUE_LEN, sizeof(SystemEvent));
    if (mgr.event_queue == NULL) {
        ESP_LOGE(TAG, "%s: failed to init event_queue", __func__);
        event_mgr_destroy();
        return false;
    }

    mgr.actions_queue = xQueueCreate(EVENT_MGR_ACTIONS_QUEUE_LEN, sizeof(uint32_t));
    if (mgr.actions_queue == NULL) {
        ESP_LOGE(TAG, "%s: failed to init action_queue", __func__);
        event_mgr_destroy();
        return false;
    }

    mgr.event_mtx = xSemaphoreCreateMutex();
    if (mgr.event_mtx == NULL) {
        ESP_LOGE(TAG, "%s: failed to init mtx", __func__);
        event_mgr_destroy();
        return false;
    }

    atomic_store(&mgr.running, true);

    if (xTaskCreate(event_mgr_event_task, "event_mgr_event_task", 4096, NULL, 5, &mgr.event_hndl) !=
        pdTRUE) {
        ESP_LOGE(TAG, "%s: Failed to create task \", __func__event_mgr_event_task\"");
        event_mgr_destroy();
        return false;
    }
    if (xTaskCreate(event_mgr_actions_task, "event_mgr_actions_task", 4096, NULL, 5,
                    &mgr.actions_hndl) != pdTRUE) {
        ESP_LOGE(TAG, "%s: Failed to create task \", __func__event_mgr_event_task\"");
        event_mgr_destroy();
        return false;
    }

    ESP_LOGI(TAG, "%s: event manager created successfully", __func__);
    mgr.initialized = true;
    return true;
}

void event_mgr_destroy(void) {
    atomic_store(&mgr.running, false);
    /* Wait for tasks to exit (they set handle to NULL before vTaskDelete). */
    for (int i = 0; i < 200 && (mgr.event_hndl || mgr.actions_hndl); i++) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    if (mgr.event_hndl || mgr.actions_hndl) {
        ESP_LOGW(TAG, "%s: Tasks did not finish in time, force stop", __func__);
        if (mgr.event_hndl) {
            vTaskDelete(mgr.event_hndl);
            mgr.event_hndl = NULL;
        }
        if (mgr.actions_hndl) {
            vTaskDelete(mgr.actions_hndl);
            mgr.actions_hndl = NULL;
        }
    }

    if (mgr.event_queue != NULL) {
        vQueueDelete(mgr.event_queue);
        mgr.event_queue = NULL;
    }
    if (mgr.actions_queue != NULL) {
        vQueueDelete(mgr.actions_queue);
        mgr.actions_queue = NULL;
    }
    if (mgr.event_mtx != NULL) {
        vSemaphoreDelete(mgr.event_mtx);
        mgr.event_mtx = NULL;
    }

    ESP_LOGI(TAG, "%s: event manager destroyed", __func__);
    mgr.initialized = false;
}

bool event_mgr_send_event(SystemEvent event) {
    if (!atomic_load(&mgr.running)) {
        ESP_LOGW(TAG, "%s: Event manager is not running", __func__);
        return false;
    }

    bool ret = true;

    if (xSemaphoreTake(mgr.event_mtx, pdMS_TO_TICKS(100)) == pdTRUE) {
        if (!xQueueSend(mgr.event_queue, &event, pdMS_TO_TICKS(100))) {
            ESP_LOGW(TAG, "%s: Event queue full, dropping event 0x%X", __func__, event);
            ret = false;
        }
        xSemaphoreGive(mgr.event_mtx);
    } else {
        ESP_LOGW(TAG, "%s: Failed to take mutex, dropping event 0x%X", __func__, event);
        ret = false;
    }
    return ret;
}
