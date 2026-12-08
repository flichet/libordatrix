# SPDX-License-Identifier: Apache-2.0
if(ODX_BUILD_TESTS AND (NOT CMAKE_SYSTEM_NAME STREQUAL "Generic" OR CMAKE_CROSSCOMPILING_EMULATOR))
  if(NOT ODX_ENABLE_USER_FILE)
    add_library(test_user_cfg_node_lib SHARED
        ${ODX_SOURCES}
        tests/test_user_config_custom_node.c
    )
    set_target_properties(test_user_cfg_node_lib PROPERTIES
        C_STANDARD 11
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF
        C_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        WINDOWS_EXPORT_ALL_SYMBOLS OFF
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    )
    target_compile_definitions(test_user_cfg_node_lib PRIVATE
        ODX_INCLUDE_USER_DEFINE_FILE
        ODX_CUSTOM_NODE_EXPORTS
    )
    target_include_directories(test_user_cfg_node_lib BEFORE PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/user_cfg"
    )
    target_include_directories(test_user_cfg_node_lib PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
    )
    if(UNIX AND NOT APPLE)
        target_link_options(test_user_cfg_node_lib PRIVATE -Wl,-Bsymbolic)
    endif()
    odx_apply_c_warnings(test_user_cfg_node_lib)
    odx_apply_core_stack_guard(test_user_cfg_node_lib)
    odx_enable_sanitizers(test_user_cfg_node_lib)
    odx_enable_tsan(test_user_cfg_node_lib)

    odx_add_c_test(test_user_config_utf8 tests/test_user_config_utf8.c tests/mock_io.c)
    target_link_libraries(test_user_config_utf8 PRIVATE test_user_cfg_node_lib)

    add_executable(test_user_config_max_bounds
        ${ODX_SOURCES}
        tests/test_user_config_max_bounds.c
    )
    set_target_properties(test_user_config_max_bounds PROPERTIES
        C_STANDARD 11
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF
    )
    target_compile_definitions(test_user_config_max_bounds PRIVATE
        ODX_INCLUDE_USER_DEFINE_FILE
        UNITY_SUPPORT_64
        UNITY_INCLUDE_FLOAT
        UNITY_INCLUDE_DOUBLE
    )
    target_include_directories(test_user_config_max_bounds BEFORE PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/user_cfg_max"
    )
    target_include_directories(test_user_config_max_bounds PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
    )
    target_link_libraries(test_user_config_max_bounds PRIVATE unity)
    odx_apply_c_warnings(test_user_config_max_bounds)
    odx_apply_core_stack_guard(test_user_config_max_bounds)
    # 64-bit ABIs (Win64 mandatory shadow space and Linux LP64 Debug -O0 stack frame with 8B pointers)
    # push odx_link_emit_one_browse_item to 400-416B at ODX_LINK_REMOTE_NAME_MAX=256 (ARM M7/M0+ stays <= 376B).
    if(CMAKE_SIZEOF_VOID_P EQUAL 8 AND CMAKE_C_COMPILER_ID STREQUAL "GNU" AND NOT ODX_ENABLE_SANITIZERS AND NOT ODX_ENABLE_TSAN AND NOT ODX_ENABLE_FUZZER)
        set_source_files_properties(src/odx_link_client.c PROPERTIES
            COMPILE_OPTIONS "$<$<STREQUAL:$<TARGET_PROPERTY:NAME>,test_user_config_max_bounds>:-Wstack-usage=416>"
        )
    endif()
    odx_enable_sanitizers(test_user_config_max_bounds)
    odx_enable_tsan(test_user_config_max_bounds)
    odx_apply_cov_stack(test_user_config_max_bounds)
    add_test(NAME test_user_config_max_bounds COMMAND test_user_config_max_bounds)
    odx_configure_test_env(test_user_config_max_bounds)
  endif()

    odx_add_c_test(test_enum_schema_c11 tests/test_enum_schema_c11.c tests/test_enum_schema_tu2.c tests/mock_io.c)
    if(ODX_BUILD_PERSIST_MODULE)
        target_compile_definitions(test_enum_schema_c11 PRIVATE ODX_TEST_HAS_PERSIST=1)
        target_link_libraries(test_enum_schema_c11 PRIVATE ordatrix::persist)
    endif()

    find_package(Threads REQUIRED)
    odx_add_cxx_test(test_enum_host_cpp tests/test_enum_host_cpp.cpp tests/test_enum_host_tu2.cpp tests/mock_io.c)
    target_link_libraries(test_enum_host_cpp PRIVATE Threads::Threads)
    if(ODX_BUILD_AMP_SHM_ADAPTER)
        target_compile_definitions(test_enum_host_cpp PRIVATE ODX_TEST_HAS_AMP_SHM=1)
        target_link_libraries(test_enum_host_cpp PRIVATE ordatrix::amp_shm_cpp)
    endif()
    if(ODX_BUILD_SOCKET_ADAPTER)
        target_compile_definitions(test_enum_host_cpp PRIVATE ODX_TEST_HAS_SOCKET=1)
        target_link_libraries(test_enum_host_cpp PRIVATE ordatrix::socket_cpp)
    endif()

    odx_add_c_test(test_flat_api_c11 tests/test_flat_api_c11.c tests/mock_io.c)
    odx_add_c_test(test_one_button_c11 tests/test_one_button_c11.c tests/mock_io.c)

    set(_flat_extra_srcs tests/mock_io.c)
    set(_flat_libs Threads::Threads)
    set(_flat_defs)
    if(ODX_BUILD_SOCKET_ADAPTER)
        list(APPEND _flat_libs ordatrix::socket_cpp)
        list(APPEND _flat_defs ODX_TEST_HAS_SOCKET=1)
    endif()
    if(ODX_BUILD_SERIAL_ADAPTER)
        list(APPEND _flat_libs ordatrix::serial_cpp)
        list(APPEND _flat_defs ODX_TEST_HAS_SERIAL=1)
    endif()
    if(ODX_BUILD_AMP_SHM_ADAPTER)
        list(APPEND _flat_libs ordatrix::amp_shm_cpp)
        list(APPEND _flat_defs ODX_TEST_HAS_AMP_SHM=1)
    endif()
    if(ODX_BUILD_RS485_MODULE)
        list(APPEND _flat_libs ordatrix::rs485_cpp)
        list(APPEND _flat_defs ODX_TEST_HAS_RS485=1)
        if(ODX_BUILD_ARQ_MODULE)
            list(APPEND _flat_defs ODX_TEST_HAS_ARQ=1)
        endif()
    endif()
    if(ODX_BUILD_NETXDUO_ADAPTER AND ODX_BUILD_THREADX_ADAPTER)
        list(APPEND _flat_extra_srcs tests/mocks/netxduo/nx_mock.cpp tests/mocks/netxduo/nx_mock_tcp.cpp
             tests/mocks/threadx/tx_mock.cpp)
        list(APPEND _flat_libs ordatrix::netxduo_cpp ordatrix::threadx_cpp)
        list(APPEND _flat_defs ODX_TEST_HAS_NETXDUO=1)
    endif()
    if(ODX_BUILD_STM32F7_ADAPTER AND ODX_BUILD_THREADX_ADAPTER)
        list(APPEND _flat_extra_srcs tests/mocks/stm32f7/stm32f7_mock.c)
        if(NOT (ODX_BUILD_NETXDUO_ADAPTER AND ODX_BUILD_THREADX_ADAPTER))
            list(APPEND _flat_extra_srcs tests/mocks/threadx/tx_mock.cpp)
        endif()
        list(APPEND _flat_libs ordatrix::stm32f7_cpp ordatrix::threadx_cpp)
        list(APPEND _flat_defs ODX_TEST_HAS_STM32F7=1)
    endif()
    odx_add_cxx_test(test_flat_api_all_facades tests/test_flat_api_all_facades.cpp ${_flat_extra_srcs})
    target_compile_definitions(test_flat_api_all_facades PRIVATE ${_flat_defs})
    target_link_libraries(test_flat_api_all_facades PRIVATE ${_flat_libs})

    set(_ob_libs ${_flat_libs})
    set(_ob_defs ${_flat_defs})
    if(ODX_BUILD_SCOPE_MODULE)
        list(APPEND _ob_libs ordatrix::scope_cpp)
        list(APPEND _ob_defs ODX_TEST_HAS_SCOPE=1)
    endif()
    if(ODX_BUILD_PERSIST_MODULE)
        list(APPEND _ob_libs ordatrix::persist_cpp)
        list(APPEND _ob_defs ODX_TEST_HAS_PERSIST=1)
    endif()
    if(ODX_BUILD_OTA_MODULE)
        list(APPEND _ob_libs ordatrix::ota_cpp)
        list(APPEND _ob_defs ODX_TEST_HAS_OTA=1)
    endif()
    odx_add_cxx_test(test_one_button_cpp tests/test_one_button_cpp.cpp ${_flat_extra_srcs})
    target_compile_definitions(test_one_button_cpp PRIVATE ${_ob_defs})
    target_link_libraries(test_one_button_cpp PRIVATE ${_ob_libs})
endif()
