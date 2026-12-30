option(S3CAM_OFFLINE "Build local hardware diagnostics without credentials" OFF)
if(S3CAM_OFFLINE)
    set(app_sources "Offline.cpp" "Audio.cpp")
else()
    set(shared "${CMAKE_CURRENT_LIST_DIR}/../../xingzhi/main")
    set(app_sources "main.cpp" "../../common/StandaloneWifi.cpp"
        "${shared}/main.cpp" "${shared}/Audio.cpp" "${shared}/Alarm.cpp"
        "${shared}/Proxy.cpp" "${shared}/Mcp.cpp" "${shared}/Console.cpp")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${shared}/console.html")
    file(READ "${shared}/console.html" page)
    string(REPLACE "星智魔方" "S3CAM" page "${page}")
    string(REPLACE "xiaozhi.local" "s3cam.local" page "${page}")
    string(REPLACE "同时按下设备的两个音量键" "长按 BOOT 两秒" page "${page}")
    set(console_page "${CMAKE_CURRENT_BINARY_DIR}/console.html")
    file(WRITE "${console_page}" "${page}")
endif()
idf_component_register(SRCS ${app_sources} "Camera.cpp" "Display.cpp"
    "../../common/fonts/live_font_22.c"
    EMBED_TXTFILES ${console_page}
    INCLUDE_DIRS "." "../../common" "../../common/fonts"
    PRIV_INCLUDE_DIRS ${shared} "$ENV{LIVE_VOICE_PRIVATE_DIR}"
    REQUIRES esp-tls esp_http_client mbedtls esp_http_server json spi_flash live_esp32 esp_wifi esp_event esp_netif nvs_flash esp_app_format
        esp_driver_gpio esp_driver_i2s esp_driver_spi esp_driver_rmt esp_lcd esp_timer)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
if(S3CAM_OFFLINE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE S3CAM_OFFLINE=1)
else()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE LIVE_S3CAM=1)
endif()
set(cjk_size 24)
set(cjk_bits 2)
include("../../common/fonts/Cjk.cmake")
