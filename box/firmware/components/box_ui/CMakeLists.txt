file(GLOB LOOKS "fonts/*.c" "assets/*.c")
idf_component_register(
    SRCS "box_ui.c" "ui_parts.c" "ui_theme.c" ${LOOKS}
    INCLUDE_DIRS "include"
    REQUIRES lvgl__lvgl
    PRIV_REQUIRES espressif__cjson VoiceApp   # VoiceApp: its fonts
)
