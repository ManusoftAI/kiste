idf_component_register(
    SRCS "box_config.c" "setup_api.c" "box_lang.c"
    INCLUDE_DIRS "include"
    REQUIRES espressif__cjson
    PRIV_REQUIRES nvs_flash log
)
