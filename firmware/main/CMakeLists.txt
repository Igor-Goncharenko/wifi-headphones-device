idf_component_register(
    SRCS
        "main.c"
        "event_mgr.c"
        "audio.c"
        "bluetooth.c"

    INCLUDE_DIRS
        "./../include/"

    REQUIRES
        bt
        esp_driver_i2s
        esp_ringbuf
        nvs_flash
)
