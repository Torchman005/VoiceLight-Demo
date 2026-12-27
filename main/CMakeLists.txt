idf_component_register(SRCS "app_main.cpp" "servo_test.cpp" "ble_control.cpp"
                       INCLUDE_DIRS "."
                       REQUIRES espressif__esp-sr esp_driver_i2s esp_driver_gpio esp_driver_ledc bt)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
