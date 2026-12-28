idf_component_register(
    SRCS "HistoryApp.cpp" "history_load.c" "history_parse.c" "history_view.c"
    INCLUDE_DIRS "."
    REQUIRES brookesia_core box_ui
    PRIV_REQUIRES box_config box_power box_service VoiceApp UsageApp esp_http_client esp_timer esp_wifi espressif__cjson
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
