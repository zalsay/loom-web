cmake_minimum_required(VERSION 3.22)

set(IDF_TARGET esp32s3 CACHE STRING "FlashDuck ESP-IDF target")
if(NOT IDF_TARGET STREQUAL "esp32s3")
    message(FATAL_ERROR "FlashDuck Direct requires the ESP32-S3 target")
endif()

# The non-CAM carrier uses different pins (notably GPIO38 is a foot servo).
# Never select the on-device display from the WROOM module marking alone.
set(FLASHDUCK_BOARD "" CACHE STRING "Explicit carrier-board pin map")
if(NOT FLASHDUCK_BOARD STREQUAL "flashduck-cam")
    message(FATAL_ERROR "Select -DFLASHDUCK_BOARD=flashduck-cam only for the verified CAM/ST7789 pin map")
endif()

option(FLASHDUCK_CHROMECAST_LEGACY "Allow Legacy Just Works only in the isolated Chromecast central setup" OFF)
if(FLASHDUCK_CHROMECAST_LEGACY)
    if(NOT SDKCONFIG_DEFAULTS)
        if(DEFINED ENV{SDKCONFIG_DEFAULTS} AND NOT "$ENV{SDKCONFIG_DEFAULTS}" STREQUAL "")
            set(SDKCONFIG_DEFAULTS "$ENV{SDKCONFIG_DEFAULTS}")
        else()
            set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_SOURCE_DIR}/sdkconfig.defaults")
        endif()
    endif()
    list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_SOURCE_DIR}/sdkconfig.chromecast-legacy")
endif()

set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(flashduck_direct)

# Refuse stale sdkconfig in either direction; never silently enable Legacy.
if((FLASHDUCK_CHROMECAST_LEGACY AND NOT CONFIG_BT_NIMBLE_SM_LEGACY)
   OR (CONFIG_BT_NIMBLE_SM_LEGACY AND NOT FLASHDUCK_CHROMECAST_LEGACY))
    message(FATAL_ERROR "Use a separate, fresh sdkconfig when switching FLASHDUCK_CHROMECAST_LEGACY")
endif()

if(NOT (IDF_VERSION_MAJOR EQUAL 6 AND IDF_VERSION_MINOR EQUAL 0
        AND IDF_VERSION_PATCH EQUAL 1))
    message(FATAL_ERROR "FlashDuck Direct requires ESP-IDF v6.0.1")
endif()
if(NOT CONFIG_PARTITION_TABLE_CUSTOM OR NOT CONFIG_PARTITION_TABLE_FILENAME STREQUAL "partitions.csv"
   OR NOT CONFIG_ESPTOOLPY_FLASHSIZE_16MB OR NOT CONFIG_ESPTOOLPY_FLASHMODE_QIO)
    message(FATAL_ERROR "Use the standalone partitions.csv and 16 MB QIO flash defaults")
endif()
if(NOT CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG OR CONFIG_ESP_CONSOLE_UART
   OR NOT CONFIG_BOOTLOADER_LOG_LEVEL_NONE)
    message(FATAL_ERROR "Use the USB Serial/JTAG console and quiet bootloader; UART0 is not a console")
endif()
# Reject a stale Wi-Fi-only configuration instead of omitting remote control.
if(NOT CONFIG_ESP_WIFI_ENABLED OR NOT CONFIG_BT_ENABLED OR NOT CONFIG_BT_NIMBLE_ENABLED
   OR NOT CONFIG_ESP_COEX_SW_COEXIST_ENABLE)
    message(FATAL_ERROR "AI requires Wi-Fi, NimBLE and software coexistence; regenerate stale sdkconfig")
endif()
# ESP-SR can otherwise package an empty (four-byte) file with stale sdkconfig.
if(NOT CONFIG_MODEL_IN_FLASH OR NOT CONFIG_SR_MN_CN_MULTINET6_QUANT)
    message(FATAL_ERROR "Select the offline Mandarin MultiNet6 quantized model in flash; use a clean build directory")
endif()
if(NOT CONFIG_PARTITION_TABLE_OFFSET EQUAL 0x8000)
    message(FATAL_ERROR "Use the standalone partition table offset 0x8000")
endif()
# sdkconfig.defaults does not override settings saved by an earlier build.
if(CONFIG_MBEDTLS_HARDWARE_SHA OR CONFIG_MBEDTLS_HARDWARE_MPI OR CONFIG_MBEDTLS_HARDWARE_AES)
    message(FATAL_ERROR "CAM TLS requires software SHA/MPI/AES with ESP-IDF 6.0.1; regenerate stale sdkconfig")
endif()
if(NOT CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC OR NOT CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM)
    message(FATAL_ERROR "CAM requires PSRAM allocation for mbedTLS and the Opus task stack; regenerate stale sdkconfig")
endif()
