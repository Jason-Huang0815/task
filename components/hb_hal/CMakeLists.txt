idf_component_register(
    SRCS "src/i2c_bus.cpp" "src/soft_i2c.cpp"
    INCLUDE_DIRS "include"
    REQUIRES hb_common driver
)
