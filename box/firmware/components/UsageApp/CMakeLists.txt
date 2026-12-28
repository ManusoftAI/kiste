idf_component_register(
    SRCS "UsageApp.cpp" "StartScreen.cpp" "idle_view.c" "tiles_view.c" "modes_view.c" "assets/img_app_usage.c"
    INCLUDE_DIRS "."
    REQUIRES brookesia_core box_ui
    PRIV_REQUIRES box_config esp_wifi VoiceApp box_power esp_event esp_netif system_status box_service esp_http_client esp_timer espressif__esp_lvgl_adapter espressif__cjson nvs_flash
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
