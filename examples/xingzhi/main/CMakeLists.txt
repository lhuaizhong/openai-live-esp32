idf_component_register(SRCS "main.cpp" "Memory.cpp" "Alarm.cpp" "Proxy.cpp" "Mcp.cpp" "Console.cpp" "Audio.cpp" "Display.cpp" "../../common/StandaloneWifi.cpp"
    EMBED_TXTFILES "console.html"
    INCLUDE_DIRS "." "../../common"
    PRIV_INCLUDE_DIRS "$ENV{LIVE_VOICE_PRIVATE_DIR}"
    REQUIRES spiffs esp-tls esp_http_client mbedtls esp_http_server json spi_flash live_esp32 esp_wifi esp_event esp_netif nvs_flash
        esp_lcd esp_driver_rmt esp_driver_i2c esp_driver_gpio esp_driver_i2s esp_driver_usb_serial_jtag esp_app_format)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
