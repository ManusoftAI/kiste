idf_component_register(
    SRCS "MeetingApp.cpp" "meeting.c" "meeting_file.c" "meeting_upload.c" "meeting_view.c" "meeting_list.c" "meeting_list_view.c" "meeting_page_view.c"
    INCLUDE_DIRS "."
    REQUIRES brookesia_core
    PRIV_REQUIRES box_ui box_config box_power box_service bsp_extra storage_service system_status VoiceApp
                  espressif__esp_audio_codec esp_timer esp_http_client esp_wifi espressif__cjson
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
