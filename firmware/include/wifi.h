#ifndef WIFI_H
#define WIFI_H

#include <stdbool.h>
#include <stdint.h>

/* Initializes wifi station */
bool wifi_init(void);

/* Destroys wifi station */
bool wifi_destroy(void);

/* Returns mounter to internal uint8_t[4] array that containes ip4.
 * Must be called after event EV_WIFI_INIT_SUCCESS.
 * Returns NULL if an IP has not yet been obtained.
 */
const uint8_t *wifi_get_ip4(void);

/* Initializes internal mutexes used during Wi-Fi initialization and netif stack.
 * Must be called once at the beginning of the program in the app_main.
 * Not thread-safe.
 */
bool wifi_module_init(void);

/* Destroys internal mutexes used during Wi-Fi initialization and netif stack.
 * Must be called once at the end of the program in the app_main.
 * Not thread-safe.
 */
void wifi_module_destroy(void);

const uint8_t *get_mac(void);
const uint8_t *get_ip4(void);

#endif /* WIFI_H */
