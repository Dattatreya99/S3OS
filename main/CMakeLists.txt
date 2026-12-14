idf_component_register(
    SRCS "main.c" "gfx.c" "font.c" "vdisp.c" "hal_disp.c" "fs.c" "net.c" "ble.c" "vm.c" "js.c" "elf_ldr.c" "theme.c" "hw_extras.c" "sensors.c" "web_srv.c" "apps_extra.c" "apps.c" "wm.c"
    INCLUDE_DIRS "."
    REQUIRES driver esp_timer esp_psram spiffs nvs_flash esp_wifi esp_netif esp_event esp_http_client esp_http_server esp_https_ota app_update mbedtls bt esp_driver_i2c esp_driver_rmt esp_driver_uart esp_adc spi_flash esp_lcd
)
