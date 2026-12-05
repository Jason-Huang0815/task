idf_component_register(
    SRCS "app_main.cpp" "bringup_i2c.cpp" "imu_sample.cpp" "temp_sample.cpp" "bsp_glue.c"
         "ui_port.cpp"
    INCLUDE_DIRS "."
    REQUIRES hb_app hb_bsp hb_ui lvgl esp_lvgl_port hb_hal hb_driver hb_service
)