idf_component_register(SRCS "dog_audio.c"
    INCLUDE_DIRS "."
    REQUIRES esp_driver_i2s log
    PRIV_REQUIRES esp_driver_gpio)
if(WOODEN_DOG_WAKE_DIAGNOSTICS)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE DOG_AUDIO_PROBE=1)
endif()
