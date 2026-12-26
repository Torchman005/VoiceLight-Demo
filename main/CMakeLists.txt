idf_component_register(SRCS "app_main.cpp" "servo_test.cpp"
                       INCLUDE_DIRS "."
                       REQUIRES espressif__esp-sr esp_driver_i2s esp_driver_gpio esp_driver_ledc)

