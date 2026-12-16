idf_component_register(SRCS "dog_wake.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_driver_i2s esp_partition esp_timer freertos heap log)
option(WOODEN_DOG_MIC_PDM "Use LMD2718 MIC CLK/DATA instead of Philips I2S" OFF)
if(WOODEN_DOG_MIC_PDM)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE DOG_MIC_PDM=1)
endif()
option(WOODEN_DOG_WAKE_DIAGNOSTICS "Report aggregate microphone levels and MN6 scores for 180s" OFF)
if(WOODEN_DOG_WAKE_DIAGNOSTICS)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE DOG_WAKE_DIAGNOSTICS=1)
endif()
if(NOT CONFIG_MODEL_IN_FLASH OR NOT CONFIG_SR_MN_CN_MULTINET6_QUANT OR NOT CONFIG_SR_MN_EN_NONE)
    message(FATAL_ERROR "The dog wake probe requires the pinned Mandarin MN6 model in flash")
endif()
