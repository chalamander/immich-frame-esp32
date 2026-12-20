idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES
        driver
        esp_event
        esp_hosted
        esp_http_client
        esp_jpeg
        esp_lcd_ek79007
        esp_lvgl_port
        esp_netif
        esp_wifi
        esp_wifi_remote
        lvgl
        nvs_flash
)
