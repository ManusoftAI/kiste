idf_component_register(
    SRCS "box_service.c" "box_crash.c" "box_sdlog.c" "box_log.c" "box_setup.c" "local_name.c"
    INCLUDE_DIRS "include"
    EMBED_TXTFILES "setup.html"
    PRIV_REQUIRES app_update box_config esp_driver_usb_serial_jtag esp_event esp_http_client esp_http_server esp_https_ota esp_netif esp_partition
                  esp_timer esp_wifi espressif__cjson freertos lwip esphome__wireguard nvs_flash storage_service espressif__esp_lvgl_adapter
)

# The crash recorder (box_crash.c) hooks in before the panic handler
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler" "-Wl,--wrap=udp_sendto_if" "-Wl,--wrap=ip_input")
