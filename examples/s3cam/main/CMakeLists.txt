option(S3CAM_OFFLINE "Build local hardware diagnostics without credentials" OFF)
if(S3CAM_OFFLINE)
    set(app_sources "Offline.cpp")
else()
    set(app_sources "main.cpp" "../../common/StandaloneWifi.cpp")
endif()
idf_component_register(SRCS ${app_sources} "Audio.cpp" "Camera.cpp" "Display.cpp"
    "../../common/fonts/live_font_22.c"
    INCLUDE_DIRS "." "../../common" "../../common/fonts"
    PRIV_INCLUDE_DIRS "$ENV{LIVE_VOICE_PRIVATE_DIR}"
    REQUIRES live_esp32 esp_wifi esp_event esp_netif nvs_flash esp_app_format
        esp_driver_gpio esp_driver_i2s esp_driver_spi esp_driver_rmt esp_lcd esp_timer)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
if(S3CAM_OFFLINE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE S3CAM_OFFLINE=1)
endif()
set(cjk_size 24)
set(cjk_bits 2)
include("../../common/fonts/Cjk.cmake")
