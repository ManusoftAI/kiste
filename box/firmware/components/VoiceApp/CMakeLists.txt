file(GLOB FONT_SRCS "fonts/*.c")
idf_component_register(
    SRCS "VoiceApp.cpp" "voice_engine.c" "cursor_target.c" "rec_queue.c" "key_logic.c" "net_probe.c" "assets/img_app_voice.c" ${FONT_SRCS}
    INCLUDE_DIRS "."
    REQUIRES brookesia_core box_ui
    PRIV_REQUIRES box_config bsp_extra box_power box_service system_status esp_driver_gpio esp_http_client esp_netif esp_timer
                  espressif__esp_lvgl_adapter espressif__cjson espressif__esp_audio_codec nvs_flash lwip esp_hw_support storage_service
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
