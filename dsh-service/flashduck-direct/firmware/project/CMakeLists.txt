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

set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(flashduck_direct)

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
if(NOT CONFIG_ESP_COEX_SW_COEXIST_ENABLE OR NOT CONFIG_BT_NIMBLE_ENABLED
   OR NOT CONFIG_BT_NIMBLE_ROLE_PERIPHERAL OR NOT CONFIG_BT_NIMBLE_GATT_SERVER
   OR NOT CONFIG_BT_NIMBLE_SECURITY_ENABLE OR CONFIG_BT_NIMBLE_SM_LEGACY
   OR NOT CONFIG_BT_NIMBLE_SM_SC OR NOT CONFIG_BT_NIMBLE_SM_SC_ONLY EQUAL 1
   OR NOT CONFIG_BT_NIMBLE_SM_LVL EQUAL 3 OR CONFIG_BT_NIMBLE_SM_SC_DEBUG_KEYS
   OR CONFIG_BT_NIMBLE_HANDLE_REPEAT_PAIRING_DELETION OR NOT CONFIG_BT_NIMBLE_NVS_PERSIST)
    message(FATAL_ERROR "Use Wi-Fi/NimBLE coexistence with authenticated Secure Connections and persistent bonding")
endif()
if(NOT CONFIG_PARTITION_TABLE_OFFSET EQUAL 0x8000)
    message(FATAL_ERROR "Use the standalone partition table offset 0x8000")
endif()
