idf_component_register(
    SRCS
        "direct_main.c"
        "direct_ble.c"
        "direct_chromecast_input.c"
        "direct_chromecast_atvv.c"
        "direct_remote_actions.c"
        "direct_gait.c"
        "direct_voice.c"
        "direct_mic.c"
        "direct_display.c"
        "direct_motion.c"
        "direct_mode.c"
        "direct_web.c"
        "direct_wifi.c"
        "direct_agent.c"
        "direct_pairing.c"
        "direct_pairing_wire.c"
        "direct_turn.c"
        "direct_asr.c"
        "direct_responses_voice.c"
        "direct_voice_sse.c"
        "direct_opus.c"
        "direct_tts.c"
        "direct_tts_stream.c"
        "direct_barge_audio.c"
    INCLUDE_DIRS "."
    EMBED_TXTFILES "gamepad.html" "isrg_roots.pem"
    EMBED_FILES "direct_volume_prompts.pcm"
    REQUIRES
        bt
        esp_coex
        duck_agent_port
        esp_driver_gpio
        esp_driver_i2s
        esp_driver_ledc
        esp_driver_spi
        esp_driver_usb_serial_jtag
        esp_event
        esp_http_server
        esp_http_client
        esp-tls
        mbedtls
        espressif__cjson
        esp_audio_codec
        esp_lcd
        esp_hw_support
        esp_netif
        esp_psram
        esp_system
        esp_timer
        esp_wifi
        freertos
        log
        lwip
        nvs_flash
)

# IDF's privacy startup can reset the bond-store callbacks. Gate every initialization.
target_link_options(${COMPONENT_LIB} INTERFACE "LINKER:--wrap=ble_store_config_init")
# Block the pinned host's implicit SMP re-pairing outside explicit Chromecast setup.
target_link_options(${COMPONENT_LIB} INTERFACE "LINKER:--wrap=ble_sm_tx")

option(FLASHDUCK_CHROMECAST_SMP_TRACE "Trace only Chromecast SMP opcodes and negotiation metadata" OFF)
if(FLASHDUCK_CHROMECAST_SMP_TRACE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE FLASHDUCK_CHROMECAST_SMP_TRACE=1)
    target_link_options(${COMPONENT_LIB} INTERFACE
        "LINKER:--wrap=ble_l2cap_rx")
endif()

# Explicit compatibility build only. Never retry a paid SSE turn as DR01.
option(FLASHDUCK_VOICE_DR01 "Use buffered DR01 replies instead of FlashDuck SSE" OFF)
if(FLASHDUCK_VOICE_DR01)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE FLASHDUCK_VOICE_DR01=1)
endif()
