set(up "${CMAKE_CURRENT_LIST_DIR}/upstream/main")
set(core "${CMAKE_CURRENT_BINARY_DIR}/duckclaw_agent_loop_port.c")
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    idf_build_get_property(python PYTHON)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_LIST_DIR}/prepare_core.py" "${up}/agent/agent_loop.c")
    execute_process(COMMAND "${python}" "${CMAKE_CURRENT_LIST_DIR}/prepare_core.py"
        "${up}/agent/agent_loop.c" "${core}" RESULT_VARIABLE generated)
    if(NOT generated EQUAL 0)
        message(FATAL_ERROR "Cannot generate the pinned DuckClaw agent core")
    endif()
endif()
idf_component_register(SRCS "${core}" "${up}/bus/message_bus.c" "port.c" "provider.c"
    INCLUDE_DIRS include
    PRIV_INCLUDE_DIRS "${up}"
    PRIV_REQUIRES espressif__cjson esp_http_client mbedtls esp_timer esp_hw_support esp_system heap log freertos)
