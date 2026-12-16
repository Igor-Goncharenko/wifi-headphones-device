idf_component_register(
    SRCS
        "audio.c"
        "bluetooth.c"
        "discovery.c"
        "event_mgr.c"
        "main.c"
        "wifi.c"

    INCLUDE_DIRS
        "./../include/"

    REQUIRES
        bt
        esp_wifi
        esp_netif
        esp_driver_i2s
        esp_ringbuf
        nvs_flash
)
