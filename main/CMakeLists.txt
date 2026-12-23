idf_component_register(SRCS "main.cpp" "board.cpp" "player.cpp" "acoustic.cpp" "device_config.cpp"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_event esp_netif esp_wifi nvs_flash esp_partition esp_driver_i2c esp_driver_i2s
                  esp_timer esp_http_client mbedtls esp_driver_gpio lwip)
