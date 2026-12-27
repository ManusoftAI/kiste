idf_component_register(
    SRCS "box_power.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp32_s3_touch_amoled_2_16 bsp_extra espressif__esp_lvgl_adapter box_config box_service storage_service
                  esp_driver_gpio esp_driver_i2c esp_hw_support esp_lcd esp_timer esp_wifi freertos
)
