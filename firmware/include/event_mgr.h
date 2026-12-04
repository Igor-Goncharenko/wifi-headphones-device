#ifndef EVENT_MGR_H
#define EVENT_MGR_H

#include "esp_bit_defs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

#include <stdatomic.h>
#include <stdbool.h>

#define EVENT_MGR_EVENT_QUEUE_LEN (32U)
#define EVENT_MGR_ACTIONS_QUEUE_LEN (32U)

typedef enum SystemState {
    ST_UNINITIALIZED = 0x00, /* Default state after event manager initialization */
    ST_ERROR = 0x01,         /* This state shows that is restart required */

    /* Audio, ringbuf etc initialization */
    ST_AUDIO_INIT = 0x10,         /* Init request accepted */
    ST_AUDIO_INIT_SUCCESS = 0x11, /* Successfully initialized */

    /* Two independent operating modes.
     * Only one of them can be active at any given time. */

    /* 1. Bluetooth mode */
    ST_BTH_MOD_INIT = 0x20,
    ST_BTH_MOD_ACTIVE = 0x21,

    /* 2. WiFi mode */
    ST_WIFI_MOD_INIT = 0x30,
    ST_WIFI_MOD_ACTIVE = 0x31,

    /* discovery */
    ST_DISCOVERY_INIT = 0x40,
    ST_DISCOVERY_ACTIVE = 0x41,

    /* client connection */
    ST_CL_CONN_INIT = 0x50,
    ST_CL_CONN_ACTIVE = 0x51,
} SystemState;

typedef enum SystemEvent {
    EV_RUNTIME_ERROR = 0x01,

    /* Basic initialization events */
    EV_AUDIO_INIT_REQ = 0x10,
    EV_AUDIO_INIT_SUCCESS = 0x11,
    EV_AUDIO_INIT_ERROR = 0x12,

    /* Bluetooth mode events */
    EV_BTH_INIT_REQ = 0x20,
    EV_BTH_INIT_SUCCESS = 0x21,
    EV_BTH_INIT_ERROR = 0x22,
    EV_BTH_DISCONNECTED = 0x23,
    EV_BTH_SAMPLE_RATE_CHANGED = 0x24,

    /* WiFi mode events */
    EV_WIFI_INIT_REQ = 0x30,
    EV_WIFI_INIT_SUCCESS = 0x31,
    EV_WIFI_INIT_ERROR = 0x32,
    EV_WIFI_GOT_IP = 0x33,
    EV_WIFI_DISCONNECTED = 0x34,

    /* discovery */
    EV_DISCOVERY_INIT_SUCCESS = 0x40,
    EV_DISCOVERY_INIT_ERROR = 0x41,

    /* client connection */
    EV_CLIENT_CONNECTED = 0x50,
    EV_CL_CONN_INIT_SUCCESS = 0x51,
    EV_CL_CONN_INIT_ERROR = 0x52,
    EV_CL_CONN_DISCONNECT = 0x53,
    EV_CL_CONN_LOST_CONNECTION = 0x54,
    EV_CL_CONN_CLOSED = 0x55,

    /* other */
    EV_RESTART_REQ = 0xFF,
} SystemEvent;

typedef enum SystemAction {
    ACT_NOP = 0,

    ACT_AUDIO_INIT = BIT0,
    ACT_AUDIO_DESTROY = BIT1,
    /* Choose between bluetooth and wifi.
     * Must call either EV_BTH_INIT_REQ or EV_WIFI_INIT_REQ */
    ACT_INIT_CONN_MODE = BIT2,

    /* bluetooth */
    ACT_BTH_INIT = BIT3,
    ACT_BTH_DESTROY = BIT4,
    ACT_BTH_UPDATE_SAMPLE_RATE = BIT5,

    /* wifi */
    ACT_WIFI_INIT = BIT6,
    ACT_WIFI_DESTROY = BIT7,

    /* discovery */
    ACT_DISCOVERY_START = BIT8,
    ACT_DISCOVERY_STOP = BIT9,

    /* client connection */
    ACT_CL_CONN_INIT = BIT10,
    ACT_CL_CONN_CLOSE = BIT11,

    /* other */
    ACT_RESTART_REQUEST = BIT31,
} SystemAction;

typedef struct SystemEventMgrTransition {
    SystemState from;
    SystemEvent event;
    SystemState to;
    uint32_t actions;
} SystemEventMgrTransition;

typedef struct SystemActionHandler {
    SystemAction action;
    bool (*callback)(void);
} SystemActionHandler;

typedef struct SystemEventMgr {
    bool initialized;

    SystemState state;
    atomic_bool running;

    SemaphoreHandle_t event_mtx;
    QueueHandle_t event_queue;
    TaskHandle_t event_hndl;

    QueueHandle_t actions_queue;
    TaskHandle_t actions_hndl;
} SystemEventMgr;

bool event_mgr_init(void);
void event_mgr_destroy(void);
bool event_mgr_send_event(SystemEvent event);

#endif /* EVENT_MGR_H */
