idf_component_register(
    SRCS "app_main.cpp" "bringup_i2c.cpp" "imu_sample.cpp"
    INCLUDE_DIRS "."
    REQUIRES hb_app
)
