set(shared "../../project/main")
idf_build_get_property(dog_wake_enabled WOODEN_DOG_WAKE)
set(dog_wake_deps "")
if(dog_wake_enabled)
    set(dog_wake_deps wake)
endif()
idf_component_register(
    SRCS "dog_main.c" "dog_motor.c"
         "${shared}/direct_ble.c" "${shared}/direct_chromecast_input.c"
    INCLUDE_DIRS "." "${shared}"
    REQUIRES bt esp_driver_gpio esp_driver_rmt esp_hw_support esp_timer freertos log mbedtls nvs_flash audio
    PRIV_REQUIRES ${dog_wake_deps}
)
if(dog_wake_enabled)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE WOODEN_DOG_WAKE=1)
endif()
target_compile_definitions(${COMPONENT_LIB} PRIVATE FLASHDUCK_WOODEN_DOG=1)
target_link_options(${COMPONENT_LIB} INTERFACE
    "LINKER:--wrap=ble_store_config_init" "LINKER:--wrap=ble_sm_tx")
