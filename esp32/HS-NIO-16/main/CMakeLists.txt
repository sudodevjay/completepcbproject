idf_component_register(
    SRCS "main.c" "eth.c" "sock.c" "io.c" "rs485.c" "eeprom.c"
         "settings.c" "util.c" "cmd.c" "net.c" "http.c" "mqtt.c" "modbus.c"
         "bacnet.c" "bacnet_enc.c" "bacnet_obj.c" "tuya.c"
    INCLUDE_DIRS "."
    EMBED_TXTFILES "../web/index.html"
    REQUIRES esp_eth esp_netif esp_event nvs_flash esp_driver_i2c esp_driver_uart
             esp_driver_spi esp_driver_gpio esp_adc esp_timer lwip mbedtls)

# AO_COUNT is 0 on the A16 v3: the shared AO loops are always empty
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-type-limits)
