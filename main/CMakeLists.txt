idf_component_register(SRCS "main.cpp" "board.cpp" "player.cpp" "acoustic.cpp" "device_config.cpp"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_event esp_netif esp_wifi nvs_flash esp_partition esp_driver_i2c esp_driver_i2s
                  esp_timer esp_http_client mbedtls esp_driver_gpio lwip)

# 只对高频的三路重采样和采集循环启用速度优化，保留其余组件的调试配置。
set_source_files_properties(acoustic.cpp PROPERTIES COMPILE_OPTIONS "-O3")
