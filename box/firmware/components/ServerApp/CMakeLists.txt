idf_component_register(
    SRCS "ServerApp.cpp" "server_view.c"
    INCLUDE_DIRS "."
    REQUIRES brookesia_core
    PRIV_REQUIRES box_ui box_config box_service VoiceApp system_status esp_http_client esp_timer esp_wifi
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
