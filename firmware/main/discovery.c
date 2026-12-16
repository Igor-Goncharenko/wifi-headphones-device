#include "discovery.h"

#include "device_protocol.h"
#include "esp_log.h"
#include "event_mgr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "sdkconfig.h"
#include "wifi.h"

#include <errno.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>

#define DISCOVERY_SOCK_TIMEOUT_MS 1000
#define DELAY_BEFORE_FORCE_TASK_DEL_MS (DISCOVERY_SOCK_TIMEOUT_MS + 200)

static const char *TAG = "DISCOVERY_MODULE";

static TaskHandle_t s_discovery_hndl = NULL;
static atomic_bool s_running = ATOMIC_VAR_INIT(false);
static int s_discovery_sockfd = -1;

static int discovery_server_init(void) {
    struct sockaddr_in server_addr;

    if ((s_discovery_sockfd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP)) < 0) {
        ESP_LOGE(TAG, "Failed to create socket: %s", strerror(errno));
        s_discovery_sockfd = -1;
        return -1;
    }

    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    server_addr.sin_port = htons(DISCOVERY_PORT);

    if (bind(s_discovery_sockfd, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        ESP_LOGE(TAG, "Bind failed: %s", strerror(errno));
        close(s_discovery_sockfd);
        s_discovery_sockfd = -1;
        return -1;
    }

    struct ip_mreq mreq;
    mreq.imr_multiaddr.s_addr = inet_addr(MULTICAST_GROUP);
    mreq.imr_interface.s_addr = htonl(INADDR_ANY);

    if (setsockopt(s_discovery_sockfd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq)) < 0) {
        ESP_LOGE(TAG, "Multicast group join failed: %s", strerror(errno));
        close(s_discovery_sockfd);
        s_discovery_sockfd = -1;
        return -1;
    }

    struct timeval tv = {
        .tv_sec = DISCOVERY_SOCK_TIMEOUT_MS / 1000,
        .tv_usec = DISCOVERY_SOCK_TIMEOUT_MS % 1000,
    };
    if (setsockopt(s_discovery_sockfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) < 0) {
        ESP_LOGW(TAG, "setsockopt SO_RCVTIMEO failed: %s", strerror(errno));
    }

    ESP_LOGI(TAG, "Discovery server initialized successfully");
    return 0;
}

static void discovery_server_destroy(void) {
    if (s_discovery_sockfd > 0) {
        shutdown(s_discovery_sockfd, SHUT_RDWR);
        vTaskDelay(pdMS_TO_TICKS(50));
        close(s_discovery_sockfd);
        s_discovery_sockfd = -1;
    }
}

static void discovery_response_init(discovery_response_t *resp) {
    resp->header.magic = PROTOCOL_MAGIC;
    resp->header.version = PROTOCOL_VERSION;
    resp->header.length = sizeof(discovery_response_t);

    size_t s = (sizeof(CONFIG_DEVICE_NAME) <= sizeof(resp->name) - 1) ? sizeof(CONFIG_DEVICE_NAME)
                                                                      : sizeof(resp->name) - 1;
    memcpy(resp->name, CONFIG_DEVICE_NAME, s);

    const uint8_t *mac_ptr = get_mac();
    snprintf(resp->mac, sizeof(resp->mac), "%02X:%02X:%02X:%02X:%02X:%02X", mac_ptr[0],
              mac_ptr[1], mac_ptr[2], mac_ptr[3], mac_ptr[4], mac_ptr[5]);
    resp->is_ipv6 = false;
    resp->handshake_port = CONFIG_HANDSHAKE_PORT;
    const uint8_t *ip4_ptr = get_ip4();
    if (ip4_ptr != NULL) {
        memcpy(resp->ip, ip4_ptr, 4);
    } else {
        memset(resp->ip, 0, 4);
    }

    discovery_response_t_pack(resp);
}

static void discovery_server_task(void *arg) {
    struct sockaddr_in client_addr;
    socklen_t client_len = sizeof(client_addr);
    int recv_len;
    discovery_response_t resp = {0};

    discovery_response_init(&resp);

    ESP_LOGI(TAG, "Discovery server started on port %d", DISCOVERY_PORT);

    while (atomic_load(&s_running)) {
        discovery_request_t req;
        recv_len = recvfrom(s_discovery_sockfd, &req, sizeof(discovery_request_t), 0,
                            (struct sockaddr *)&client_addr, &client_len);

        if (recv_len < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
                continue;
            }
            ESP_LOGE(TAG, "recvfrom failed: errno=%d, %s", errno, strerror(errno));
            continue;
        }
        if ((size_t)recv_len != sizeof(discovery_request_t)) {
            ESP_LOGE(TAG, "Short packet: %zd (exp=%zu)", recv_len, sizeof(discovery_response_t));
            continue;
        }

        discovery_request_t_unpack(&req);

        if (req.header.magic != PROTOCOL_MAGIC || req.header.version != PROTOCOL_VERSION ||
            req.header.length != sizeof(discovery_request_t)) {
            ESP_LOGW(TAG, "Invalid discovery request: magic=0x%08X version=%02X length=%u",
                     req.header.magic, req.header.version, req.header.length);
            continue;
        }

        ESP_LOGI(TAG, "%s: Got discovery request", __func__);

        if (sendto(s_discovery_sockfd, &resp, sizeof(discovery_response_t), 0,
                   (struct sockaddr *)&client_addr, sizeof(client_addr)) < 0) {
            ESP_LOGE(TAG, "%s: sendto failed", __func__);
        }
    }

    ESP_LOGI(TAG, "Discovery server stopped");
    s_discovery_hndl = NULL;
    vTaskDelete(NULL);
}

bool discovery_start(void) {
    if (discovery_server_init() != 0) {
        ESP_LOGE(TAG, "Failed to init discovery server");
        event_mgr_send_event(EV_DISCOVERY_INIT_ERROR);
        return false;
    }
    atomic_store(&s_running, true);
    xTaskCreate(discovery_server_task, "discovery_server_task", 4096, NULL, 5, &s_discovery_hndl);
    event_mgr_send_event(EV_DISCOVERY_INIT_SUCCESS);
    return true;
}

bool discovery_stop(void) {
    atomic_store(&s_running, false);
    if (s_discovery_hndl != NULL) {
        vTaskDelete(s_discovery_hndl);
        s_discovery_hndl = NULL;
        ESP_LOGW(TAG, "Discovery task did not stop properly, forcing stop");
    }

    discovery_server_destroy();
    return true;
}
