#include "event_mgr.h"

#include "audio.h"
#include "bluetooth.h"
#include "discovery.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "wifi.h"

#include <stdatomic.h>
#include <stddef.h>
#include <string.h>

static const char *TAG = "EVENT_MGR";

static SystemEventMgr s_mgr = {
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

static bool act_init_conn_mode_cb(void) {
    ESP_LOGD(TAG, "%s: callback reached", __func__);

    bool cond = false; /* NOTE: Here must be implementation */
    SystemEvent res_event = (cond) ? EV_BTH_INIT_REQ : EV_WIFI_INIT_REQ;
    if (!event_mgr_send_event(res_event)) {
        ESP_LOGE(TAG, "%s: event_mgr_send_event failed", __func__);
        return false;
    }
    return true;
}

static bool act_bth_update_sample_rate_cb(void) {
    uint16_t sample_rate = bth_get_sample_rate();
    if (!audio_update_sample_rate(sample_rate)) {
        ESP_LOGE(TAG, "%s: failed to update sample rate");
        return false;
    }
    return true;
}

static bool act_restart_cb(void) {
    ESP_LOGD(TAG, "%s: callback reached", __func__);
    if (s_mgr.state == ST_ERROR) {
        event_mgr_send_event(EV_RESTART_REQ);
        return true;
    } else {
        ESP_LOGE(TAG, "%s: incorrect state for EV_RESTART_REQ: 0x%02x", s_mgr.state);
        return false;
    }
}

static const SystemActionHandler ACTIONS[] = {
    {
        .action = ACT_NOP,
        .callback = NULL,
    },
    {
        .action = ACT_AUDIO_INIT,
        .callback = audio_init,
    },
    {
        .action = ACT_AUDIO_DESTROY,
        .callback = audio_destroy,
    },
    {
        .action = ACT_INIT_CONN_MODE,
        .callback = act_init_conn_mode_cb,
    },
    {
        .action = ACT_BTH_INIT,
        .callback = bth_init,
    },
    {
        .action = ACT_BTH_DESTROY,
        .callback = bth_destroy,
    },
    {
        .action = ACT_BTH_UPDATE_SAMPLE_RATE,
        .callback = act_bth_update_sample_rate_cb,
    },
    {
        .action = ACT_WIFI_INIT,
        .callback = wifi_init,
    },
    {
        .action = ACT_WIFI_DESTROY,
        .callback = wifi_destroy,
    },
    {
        .action = ACT_DISCOVERY_START,
        .callback = discovery_start,
    },
    {
        .action = ACT_DISCOVERY_STOP,
        .callback = discovery_stop,
    },
    {
        .action = ACT_CL_CONN_INIT,
        .callback = NULL,
    },

    {
        .action = ACT_CL_CONN_CLOSE,
        .callback = NULL,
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
        .actions = ACT_CL_CONN_CLOSE | ACT_WIFI_DESTROY | ACT_BTH_DESTROY | ACT_AUDIO_DESTROY,
    },

    /* Basic initialization */
    {
        .from = ST_UNINITIALIZED,
        .event = EV_AUDIO_INIT_REQ,
        .to = ST_AUDIO_INIT,
        .actions = ACT_AUDIO_INIT,
    },
    {
        .from = ST_AUDIO_INIT,
        .event = EV_AUDIO_INIT_SUCCESS,
        .to = ST_AUDIO_INIT_SUCCESS,
        .actions = ACT_INIT_CONN_MODE,
    },
    {
        .from = ST_AUDIO_INIT,
        .event = EV_AUDIO_INIT_ERROR,
        .to = ST_ERROR,
        .actions = ACT_RESTART_REQUEST,
    },

    /* Bluetooth transitions */
    {
        .from = ST_BTH_MOD_ACTIVE,
        .event = EV_BTH_DISCONNECTED,
        .to = ST_BTH_MOD_ACTIVE,
        .actions = ACT_NOP,
    },

    {
        .from = ST_AUDIO_INIT_SUCCESS,
        .event = EV_BTH_INIT_REQ,
        .to = ST_BTH_MOD_INIT,
        .actions = ACT_BTH_INIT,
    },
    {
        .from = ST_BTH_MOD_INIT,
        .event = EV_BTH_INIT_SUCCESS,
        .to = ST_BTH_MOD_ACTIVE,
        .actions = ACT_NOP,
    },
    {
        .from = ST_BTH_MOD_INIT,
        .event = EV_BTH_INIT_ERROR,
        .to = ST_ERROR,
        .actions = ACT_RESTART_REQUEST,
    },
    {
        .from = ST_BTH_MOD_ACTIVE,
        .event = EV_BTH_SAMPLE_RATE_CHANGED,
        .to = ST_BTH_MOD_ACTIVE,
        .actions = ACT_BTH_UPDATE_SAMPLE_RATE,
    },

    /* WiFi transitions */
    {
        .from = ST_WIFI_MOD_INIT,
        .event = EV_WIFI_DISCONNECTED,
        .to = ST_WIFI_MOD_INIT,
        .actions = ACT_WIFI_INIT,
    },
    /*{
        .from = ST_WIFI_MOD_ACTIVE,
        .event = EV_WIFI_DISCONNECTED,
        .to = ST_WIFI_MOD_INIT,
        .actions = ACT_WIFI_INIT,
    },*/

    {
        .from = ST_AUDIO_INIT_SUCCESS,
        .event = EV_WIFI_INIT_REQ,
        .to = ST_WIFI_MOD_INIT,
        .actions = ACT_WIFI_INIT,
    },
    {
        .from = ST_WIFI_MOD_INIT,
        .event = EV_WIFI_INIT_SUCCESS,
        .to = ST_DISCOVERY_INIT,
        .actions = ACT_DISCOVERY_START,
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
        .actions = ACT_WIFI_INIT,
    },
    {
        .from = ST_DISCOVERY_ACTIVE,
        .event = EV_WIFI_DISCONNECTED,
        .to = ST_WIFI_MOD_INIT,
        .actions = ACT_WIFI_INIT,
    },

    /*{
        .from = ST_WIFI_MOD_ACTIVE,
        .event = EV_WIFI_GOT_IP,
        .to = ST_DISCOVERY_INIT,
        .actions = ACT_DISCOVERY_START,
    },*/
    {
        .from = ST_DISCOVERY_INIT,
        .event = EV_DISCOVERY_INIT_SUCCESS,
        .to = ST_DISCOVERY_ACTIVE,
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
        .from = ST_CL_CONN_ACTIVE,
        .event = EV_WIFI_DISCONNECTED,
        .to = ST_WIFI_MOD_INIT,
        .actions = ACT_WIFI_INIT,
    },
    {
        .from = ST_CL_CONN_INIT,
        .event = EV_WIFI_DISCONNECTED,
        .to = ST_WIFI_MOD_INIT,
        .actions = ACT_WIFI_INIT,
    },

    {
        .from = ST_DISCOVERY_ACTIVE,
        .event = EV_CLIENT_CONNECTED,
        .to = ST_CL_CONN_INIT,
        .actions = ACT_DISCOVERY_STOP | ACT_CL_CONN_INIT,
    },
    {
        .from = ST_CL_CONN_INIT,
        .event = EV_CL_CONN_INIT_SUCCESS,
        .to = ST_CL_CONN_ACTIVE,
        .actions = ACT_NOP,
    },
    {
        .from = ST_CL_CONN_INIT,
        .event = EV_CL_CONN_INIT_ERROR,
        .to = ST_DISCOVERY_INIT,
        .actions = ACT_DISCOVERY_START,
    },
    {
        .from = ST_CL_CONN_ACTIVE,
        .event = EV_CL_CONN_DISCONNECT,
        .to = ST_DISCOVERY_INIT,
        .actions = ACT_CL_CONN_CLOSE | ACT_DISCOVERY_START,
    },
    {
        .from = ST_CL_CONN_ACTIVE,
        .event = EV_CL_CONN_LOST_CONNECTION,
        .to = ST_DISCOVERY_INIT,
        .actions = ACT_CL_CONN_CLOSE | ACT_DISCOVERY_START,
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
    ESP_LOGI(TAG, "%s: Handling event=0x%02x, state=0x%02x", __func__, event, s_mgr.state);

    if (s_mgr.state == ST_ERROR) {
        ESP_LOGW(TAG, "%s: In 'ST_ERROR' state, ignoring event 0x%02x", __func__, event);
        return;
    }

    const SystemEventMgrTransition *t = find_transition(s_mgr.state, event);

    if (t != NULL) {
        if (!xQueueSend(s_mgr.actions_queue, &t->actions, pdMS_TO_TICKS(100))) {
            ESP_LOGW(TAG, "%s: Event queue full, dropping action 0x%X", __func__, event);
        } else {
            ESP_LOGI(TAG, "%s: TRANSITION from_state=0x%02x event=0x%02x, to_state=0x%02x",
                     __func__, s_mgr.state, event, t->to);
            s_mgr.state = t->to;
        }
    } else {
        ESP_LOGE(TAG, "%s: Incorrect transition: state(0x%02x) -> event(0x%02x)", __func__,
                 s_mgr.state, event);
    }
}

/***** other static functions *****/

static void event_mgr_event_task(void *arg) {
    SystemEvent event;

    ESP_LOGI(TAG, "%s: Event Manager Actions task started", __func__);

    while (atomic_load(&s_mgr.running)) {
        if (xQueueReceive(s_mgr.event_queue, &event, pdMS_TO_TICKS(1000)) == pdTRUE) {
            handle_event(event);
        }
    }

    s_mgr.event_hndl = NULL;
    vTaskDelete(NULL);
}

static void event_mgr_actions_task(void *arg) {
    SystemAction action;

    ESP_LOGI(TAG, "%s: Event Manager Actions task started", __func__);

    while (atomic_load(&s_mgr.running)) {
        if (xQueueReceive(s_mgr.actions_queue, &action, pdMS_TO_TICKS(1000)) == pdTRUE) {
            handle_action(action);
        }
    }

    s_mgr.actions_hndl = NULL;
    vTaskDelete(NULL);
}

/***** api functions *****/

bool event_mgr_init(void) {
    if (s_mgr.initialized) {
        ESP_LOGW(TAG, "%s: Event manager already initialized", __func__);
        return false;
    }

    s_mgr.event_queue = xQueueCreate(EVENT_MGR_EVENT_QUEUE_LEN, sizeof(SystemEvent));
    if (s_mgr.event_queue == NULL) {
        ESP_LOGE(TAG, "%s: failed to init event_queue", __func__);
        event_mgr_destroy();
        return false;
    }

    s_mgr.actions_queue = xQueueCreate(EVENT_MGR_ACTIONS_QUEUE_LEN, sizeof(uint32_t));
    if (s_mgr.actions_queue == NULL) {
        ESP_LOGE(TAG, "%s: failed to init action_queue", __func__);
        event_mgr_destroy();
        return false;
    }

    s_mgr.event_mtx = xSemaphoreCreateMutex();
    if (s_mgr.event_mtx == NULL) {
        ESP_LOGE(TAG, "%s: failed to init mtx", __func__);
        event_mgr_destroy();
        return false;
    }

    atomic_store(&s_mgr.running, true);

    if (xTaskCreate(event_mgr_event_task, "event_mgr_event_task", 4096, NULL, 5,
                    &s_mgr.event_hndl) != pdTRUE) {
        ESP_LOGE(TAG, "%s: Failed to create task \", event_mgr_event_task\"", __func__);
        event_mgr_destroy();
        return false;
    }
    if (xTaskCreate(event_mgr_actions_task, "event_mgr_actions_task", 4096, NULL, 5,
                    &s_mgr.actions_hndl) != pdTRUE) {
        ESP_LOGE(TAG, "%s: Failed to create task \", event_mgr_event_task\"", __func__);
        event_mgr_destroy();
        return false;
    }

    ESP_LOGI(TAG, "%s: event manager created successfully", __func__);
    s_mgr.initialized = true;

    /* Send first event */
    event_mgr_send_event(EV_AUDIO_INIT_REQ);

    return true;
}

void event_mgr_destroy(void) {
    atomic_store(&s_mgr.running, false);
    /* Wait for tasks to exit (they set handle to NULL before vTaskDelete). */
    for (int i = 0; i < 200 && (s_mgr.event_hndl || s_mgr.actions_hndl); i++) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    if (s_mgr.event_hndl || s_mgr.actions_hndl) {
        ESP_LOGW(TAG, "%s: Tasks did not finish in time, force stop", __func__);
        if (s_mgr.event_hndl) {
            vTaskDelete(s_mgr.event_hndl);
            s_mgr.event_hndl = NULL;
        }
        if (s_mgr.actions_hndl) {
            vTaskDelete(s_mgr.actions_hndl);
            s_mgr.actions_hndl = NULL;
        }
    }

    if (s_mgr.event_queue != NULL) {
        vQueueDelete(s_mgr.event_queue);
        s_mgr.event_queue = NULL;
    }
    if (s_mgr.actions_queue != NULL) {
        vQueueDelete(s_mgr.actions_queue);
        s_mgr.actions_queue = NULL;
    }
    if (s_mgr.event_mtx != NULL) {
        vSemaphoreDelete(s_mgr.event_mtx);
        s_mgr.event_mtx = NULL;
    }

    ESP_LOGI(TAG, "%s: event manager destroyed", __func__);
    s_mgr.initialized = false;
}

bool event_mgr_send_event(SystemEvent event) {
    if (!atomic_load(&s_mgr.running)) {
        ESP_LOGW(TAG, "%s: Event manager is not running", __func__);
        return false;
    }

    bool ret = true;

    if (xSemaphoreTake(s_mgr.event_mtx, pdMS_TO_TICKS(100)) == pdTRUE) {
        if (!xQueueSend(s_mgr.event_queue, &event, pdMS_TO_TICKS(100))) {
            ESP_LOGW(TAG, "%s: Event queue full, dropping event 0x%X", __func__, event);
            ret = false;
        }
        xSemaphoreGive(s_mgr.event_mtx);
    } else {
        ESP_LOGW(TAG, "%s: Failed to take mutex, dropping event 0x%X", __func__, event);
        ret = false;
    }
    return ret;
}
