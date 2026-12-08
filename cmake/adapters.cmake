# SPDX-License-Identifier: Apache-2.0
if(CMAKE_SYSTEM_NAME STREQUAL "Generic")
    set(_odx_host_adapter_default OFF)
else()
    set(_odx_host_adapter_default ON)
endif()
option(ODX_BUILD_SOCKET_ADAPTER "Build optional host OS socket adapter" ${_odx_host_adapter_default})
option(ODX_BUILD_SERIAL_ADAPTER "Build optional host OS serial/pipe adapter" ${_odx_host_adapter_default})
option(ODX_BUILD_CRC_ARM_ACLE_ADAPTER "Build optional ARMv8 ACLE CRC-32C adapter" ON)
option(ODX_BUILD_CRC_STM32_ADAPTER "Build optional STM32 CRCv2 CRC-32C adapter" ON)
option(ODX_BUILD_AMP_SHM_ADAPTER "Build optional lock-free Shared-SRAM inter-core adapter" ON)

if(ODX_BUILD_SOCKET_ADAPTER)
    find_package(Threads REQUIRED)
    add_library(ordatrix_socket STATIC
        adapters/socket/src/odx_socket.c
        adapters/socket/src/odx_socket_tcp.c
    )
    add_library(ordatrix::socket ALIAS ordatrix_socket)
    set_target_properties(ordatrix_socket PROPERTIES
        EXPORT_NAME socket
        C_STANDARD 11
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF
    )
    target_include_directories(ordatrix_socket
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/adapters/socket/include>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/adapters/host_common/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    target_link_libraries(ordatrix_socket PUBLIC ordatrix)
    if(WIN32)
        target_compile_definitions(ordatrix_socket PRIVATE _WIN32_WINNT=0x0601)
        target_link_libraries(ordatrix_socket PRIVATE ws2_32 bcrypt)
    endif()
    odx_apply_c_warnings(ordatrix_socket)
    odx_enable_sanitizers(ordatrix_socket)
    odx_enable_tsan(ordatrix_socket)
    odx_enable_coverage(ordatrix_socket)

    add_library(ordatrix_socket_cpp INTERFACE)
    add_library(ordatrix::socket_cpp ALIAS ordatrix_socket_cpp)
    set_target_properties(ordatrix_socket_cpp PROPERTIES EXPORT_NAME socket_cpp)
    target_compile_features(ordatrix_socket_cpp INTERFACE cxx_std_20)
    target_link_libraries(ordatrix_socket_cpp INTERFACE ordatrix_socket ordatrix_cpp Threads::Threads)
    list(APPEND ODX_EXPORT_TARGETS ordatrix_socket ordatrix_socket_cpp)
endif()

if(ODX_BUILD_SERIAL_ADAPTER)
    find_package(Threads REQUIRED)
    if(WIN32)
        set(_odx_serial_plat_src adapters/serial/src/odx_serial_win.c)
    else()
        set(_odx_serial_plat_src adapters/serial/src/odx_serial_posix.c)
    endif()
    add_library(ordatrix_serial STATIC
        adapters/serial/src/odx_serial.c
        ${_odx_serial_plat_src}
    )
    add_library(ordatrix::serial ALIAS ordatrix_serial)
    set_target_properties(ordatrix_serial PROPERTIES
        EXPORT_NAME serial
        C_STANDARD 11
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF
    )
    target_include_directories(ordatrix_serial
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/adapters/serial/include>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/adapters/host_common/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    target_link_libraries(ordatrix_serial PUBLIC ordatrix)
    if(WIN32)
        target_link_libraries(ordatrix_serial PRIVATE bcrypt)
    endif()
    odx_apply_c_warnings(ordatrix_serial)
    odx_enable_sanitizers(ordatrix_serial)
    odx_enable_tsan(ordatrix_serial)
    odx_enable_coverage(ordatrix_serial)

    add_library(ordatrix_serial_cpp INTERFACE)
    add_library(ordatrix::serial_cpp ALIAS ordatrix_serial_cpp)
    set_target_properties(ordatrix_serial_cpp PROPERTIES EXPORT_NAME serial_cpp)
    target_compile_features(ordatrix_serial_cpp INTERFACE cxx_std_20)
    target_link_libraries(ordatrix_serial_cpp INTERFACE ordatrix_serial ordatrix_cpp Threads::Threads)
    list(APPEND ODX_EXPORT_TARGETS ordatrix_serial ordatrix_serial_cpp)
endif()

if(ODX_BUILD_CRC_ARM_ACLE_ADAPTER)
    add_library(ordatrix_crc_arm_acle STATIC
        adapters/crc_arm_acle/src/odx_crc_arm_acle.c
    )
    add_library(ordatrix::crc_arm_acle ALIAS ordatrix_crc_arm_acle)
    set_target_properties(ordatrix_crc_arm_acle PROPERTIES
        EXPORT_NAME crc_arm_acle
        C_STANDARD 11
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF
    )
    target_include_directories(ordatrix_crc_arm_acle
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/adapters/crc_arm_acle/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    target_link_libraries(ordatrix_crc_arm_acle PUBLIC ordatrix)
    odx_apply_c_warnings(ordatrix_crc_arm_acle)
    odx_apply_core_stack_guard(ordatrix_crc_arm_acle)
    odx_enable_sanitizers(ordatrix_crc_arm_acle)
    odx_enable_tsan(ordatrix_crc_arm_acle)
    odx_enable_coverage(ordatrix_crc_arm_acle)

    add_library(ordatrix_crc_arm_acle_cpp INTERFACE)
    add_library(ordatrix::crc_arm_acle_cpp ALIAS ordatrix_crc_arm_acle_cpp)
    set_target_properties(ordatrix_crc_arm_acle_cpp PROPERTIES EXPORT_NAME crc_arm_acle_cpp)
    target_compile_features(ordatrix_crc_arm_acle_cpp INTERFACE cxx_std_20)
    target_link_libraries(ordatrix_crc_arm_acle_cpp INTERFACE ordatrix_crc_arm_acle ordatrix_cpp)
    list(APPEND ODX_EXPORT_TARGETS ordatrix_crc_arm_acle ordatrix_crc_arm_acle_cpp)
endif()

if(ODX_BUILD_CRC_STM32_ADAPTER)
    add_library(ordatrix_crc_stm32 STATIC
        adapters/crc_stm32/src/odx_crc_stm32.c
    )
    add_library(ordatrix::crc_stm32 ALIAS ordatrix_crc_stm32)
    set_target_properties(ordatrix_crc_stm32 PROPERTIES
        EXPORT_NAME crc_stm32
        C_STANDARD 11
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF
    )
    target_include_directories(ordatrix_crc_stm32
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/adapters/crc_stm32/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    target_link_libraries(ordatrix_crc_stm32 PUBLIC ordatrix)
    odx_apply_c_warnings(ordatrix_crc_stm32)
    odx_apply_core_stack_guard(ordatrix_crc_stm32)
    odx_enable_sanitizers(ordatrix_crc_stm32)
    odx_enable_tsan(ordatrix_crc_stm32)
    odx_enable_coverage(ordatrix_crc_stm32)

    add_library(ordatrix_crc_stm32_cpp INTERFACE)
    add_library(ordatrix::crc_stm32_cpp ALIAS ordatrix_crc_stm32_cpp)
    set_target_properties(ordatrix_crc_stm32_cpp PROPERTIES EXPORT_NAME crc_stm32_cpp)
    target_compile_features(ordatrix_crc_stm32_cpp INTERFACE cxx_std_20)
    target_link_libraries(ordatrix_crc_stm32_cpp INTERFACE ordatrix_crc_stm32 ordatrix_cpp)
    list(APPEND ODX_EXPORT_TARGETS ordatrix_crc_stm32 ordatrix_crc_stm32_cpp)
endif()

if(ODX_BUILD_AMP_SHM_ADAPTER)
    add_library(ordatrix_amp_shm STATIC
        adapters/amp_shm/src/odx_amp_shm.c
    )
    add_library(ordatrix::amp_shm ALIAS ordatrix_amp_shm)
    set_target_properties(ordatrix_amp_shm PROPERTIES
        EXPORT_NAME amp_shm
        C_STANDARD 11
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF
    )
    target_include_directories(ordatrix_amp_shm
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/adapters/amp_shm/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    target_link_libraries(ordatrix_amp_shm PUBLIC ordatrix)
    odx_apply_c_warnings(ordatrix_amp_shm)
    odx_apply_core_stack_guard(ordatrix_amp_shm)
    odx_enable_sanitizers(ordatrix_amp_shm)
    odx_enable_tsan(ordatrix_amp_shm)
    odx_enable_coverage(ordatrix_amp_shm)
    odx_enable_fuzzer_instrumentation(ordatrix_amp_shm)

    add_library(ordatrix_amp_shm_cpp INTERFACE)
    add_library(ordatrix::amp_shm_cpp ALIAS ordatrix_amp_shm_cpp)
    set_target_properties(ordatrix_amp_shm_cpp PROPERTIES EXPORT_NAME amp_shm_cpp)
    target_compile_features(ordatrix_amp_shm_cpp INTERFACE cxx_std_20)
    target_link_libraries(ordatrix_amp_shm_cpp INTERFACE ordatrix_amp_shm ordatrix_cpp)
    list(APPEND ODX_EXPORT_TARGETS ordatrix_amp_shm ordatrix_amp_shm_cpp)
endif()

set(ODX_THREADX_INCLUDE_DIRS "" CACHE STRING "Optional path(s) to Eclipse ThreadX headers (tx_api.h)")
set(ODX_NETXDUO_INCLUDE_DIRS "" CACHE STRING "Optional path(s) to Eclipse NetX Duo headers (nx_api.h)")
set(ODX_STM32F7_INCLUDE_DIRS "" CACHE STRING "Optional path(s) to STM32CubeF7 HAL headers (stm32f7xx_hal.h)")

set(_odx_has_threadx_sdk FALSE)
if(ODX_THREADX_INCLUDE_DIRS OR TARGET azrtos::threadx OR TARGET threadx)
    set(_odx_has_threadx_sdk TRUE)
endif()
if(_odx_has_threadx_sdk OR ODX_BUILD_TESTS)
    set(_odx_threadx_default ON)
else()
    set(_odx_threadx_default OFF)
endif()
option(ODX_BUILD_THREADX_ADAPTER "Build optional Eclipse ThreadX RTOS adapter" ${_odx_threadx_default})

set(_odx_has_netxduo_sdk FALSE)
if(ODX_NETXDUO_INCLUDE_DIRS OR TARGET azrtos::netxduo OR TARGET netxduo)
    set(_odx_has_netxduo_sdk TRUE)
endif()
if(_odx_has_netxduo_sdk OR ODX_BUILD_TESTS)
    set(_odx_netxduo_default ON)
else()
    set(_odx_netxduo_default OFF)
endif()
option(ODX_BUILD_NETXDUO_ADAPTER "Build optional Eclipse NetX Duo dual UDP/TCP adapter" ${_odx_netxduo_default})

set(_odx_has_stm32f7_sdk FALSE)
if(ODX_STM32F7_INCLUDE_DIRS OR TARGET STM32::F7 OR TARGET stm32cubef7)
    set(_odx_has_stm32f7_sdk TRUE)
endif()
if((_odx_has_stm32f7_sdk OR ODX_BUILD_TESTS) AND ODX_BUILD_RS485_MODULE AND ODX_BUILD_CRC_STM32_ADAPTER)
    set(_odx_stm32f7_default ON)
else()
    set(_odx_stm32f7_default OFF)
endif()
option(ODX_BUILD_STM32F7_ADAPTER "Build optional STM32F7 HAL UART/D-Cache/MPU adapter" ${_odx_stm32f7_default})

function(_odx_bind_vendor_sdk target sdk_dirs mock_subdir)
    set(_bound FALSE)
    if(sdk_dirs)
        foreach(_d IN LISTS sdk_dirs)
            get_filename_component(_abs_d "${_d}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
            target_include_directories(${target} PUBLIC $<BUILD_INTERFACE:${_abs_d}>)
        endforeach()
        set(_bound TRUE)
    endif()
    foreach(_cand IN LISTS ARGN)
        if(TARGET ${_cand})
            target_link_libraries(${target} PUBLIC $<BUILD_INTERFACE:${_cand}>)
            set(_bound TRUE)
            break()
        endif()
    endforeach()
    if(NOT _bound)
        if(NOT ODX_BUILD_TESTS)
            message(FATAL_ERROR
                "${target} requires real vendor SDK headers or targets (set ODX_*_INCLUDE_DIRS or provide an SDK target; mock headers are only used when ODX_BUILD_TESTS=ON)")
        endif()
        target_include_directories(${target} PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/tests/mocks/${mock_subdir}>)
    endif()
endfunction()

if(ODX_BUILD_THREADX_ADAPTER)
    add_library(ordatrix_threadx STATIC adapters/threadx/src/odx_threadx.c)
    add_library(ordatrix::threadx ALIAS ordatrix_threadx)
    set_target_properties(ordatrix_threadx PROPERTIES
        EXPORT_NAME threadx C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    target_include_directories(ordatrix_threadx PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/adapters/threadx/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    _odx_bind_vendor_sdk(ordatrix_threadx "${ODX_THREADX_INCLUDE_DIRS}" threadx azrtos::threadx threadx)
    target_link_libraries(ordatrix_threadx PUBLIC ordatrix)
    odx_apply_c_warnings(ordatrix_threadx)
    odx_apply_core_stack_guard(ordatrix_threadx)
    odx_enable_sanitizers(ordatrix_threadx)
    odx_enable_tsan(ordatrix_threadx)
    odx_enable_coverage(ordatrix_threadx)

    add_library(ordatrix_threadx_cpp INTERFACE)
    add_library(ordatrix::threadx_cpp ALIAS ordatrix_threadx_cpp)
    set_target_properties(ordatrix_threadx_cpp PROPERTIES EXPORT_NAME threadx_cpp)
    target_compile_features(ordatrix_threadx_cpp INTERFACE cxx_std_20)
    target_link_libraries(ordatrix_threadx_cpp INTERFACE ordatrix_threadx ordatrix_cpp)
    if(_odx_has_threadx_sdk)
        list(APPEND ODX_EXPORT_TARGETS ordatrix_threadx ordatrix_threadx_cpp)
    endif()
endif()

if(ODX_BUILD_NETXDUO_ADAPTER)
    add_library(ordatrix_netxduo STATIC
        adapters/netxduo/src/odx_netxduo.c
        adapters/netxduo/src/odx_netxduo_tcp.c)
    add_library(ordatrix::netxduo ALIAS ordatrix_netxduo)
    set_target_properties(ordatrix_netxduo PROPERTIES
        EXPORT_NAME netxduo C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    target_include_directories(ordatrix_netxduo PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/adapters/netxduo/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    _odx_bind_vendor_sdk(ordatrix_netxduo "${ODX_NETXDUO_INCLUDE_DIRS}" netxduo azrtos::netxduo netxduo)
    target_link_libraries(ordatrix_netxduo PUBLIC ordatrix)
    odx_apply_c_warnings(ordatrix_netxduo)
    odx_apply_core_stack_guard(ordatrix_netxduo)
    odx_enable_sanitizers(ordatrix_netxduo)
    odx_enable_tsan(ordatrix_netxduo)
    odx_enable_coverage(ordatrix_netxduo)

    add_library(ordatrix_netxduo_cpp INTERFACE)
    add_library(ordatrix::netxduo_cpp ALIAS ordatrix_netxduo_cpp)
    set_target_properties(ordatrix_netxduo_cpp PROPERTIES EXPORT_NAME netxduo_cpp)
    target_compile_features(ordatrix_netxduo_cpp INTERFACE cxx_std_20)
    target_link_libraries(ordatrix_netxduo_cpp INTERFACE ordatrix_netxduo ordatrix_cpp)
    if(_odx_has_netxduo_sdk)
        list(APPEND ODX_EXPORT_TARGETS ordatrix_netxduo ordatrix_netxduo_cpp)
    endif()
endif()

if(ODX_BUILD_STM32F7_ADAPTER)
    if(NOT ODX_BUILD_RS485_MODULE OR NOT ODX_BUILD_CRC_STM32_ADAPTER)
        message(FATAL_ERROR "ODX_BUILD_STM32F7_ADAPTER requires ODX_BUILD_RS485_MODULE=ON and ODX_BUILD_CRC_STM32_ADAPTER=ON")
    endif()
    add_library(ordatrix_stm32f7 STATIC
        adapters/stm32f7/src/odx_stm32f7_uart.c
        adapters/stm32f7/src/odx_stm32f7_cache.c)
    add_library(ordatrix::stm32f7 ALIAS ordatrix_stm32f7)
    set_target_properties(ordatrix_stm32f7 PROPERTIES
        EXPORT_NAME stm32f7 C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    target_include_directories(ordatrix_stm32f7 PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/adapters/stm32f7/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    _odx_bind_vendor_sdk(ordatrix_stm32f7 "${ODX_STM32F7_INCLUDE_DIRS}" stm32f7 STM32::F7 stm32cubef7)
    target_link_libraries(ordatrix_stm32f7 PUBLIC ordatrix ordatrix_rs485 ordatrix_crc_stm32)
    odx_apply_c_warnings(ordatrix_stm32f7)
    odx_apply_core_stack_guard(ordatrix_stm32f7)
    odx_enable_sanitizers(ordatrix_stm32f7)
    odx_enable_tsan(ordatrix_stm32f7)
    odx_enable_coverage(ordatrix_stm32f7)

    add_library(ordatrix_stm32f7_cpp INTERFACE)
    add_library(ordatrix::stm32f7_cpp ALIAS ordatrix_stm32f7_cpp)
    set_target_properties(ordatrix_stm32f7_cpp PROPERTIES EXPORT_NAME stm32f7_cpp)
    target_compile_features(ordatrix_stm32f7_cpp INTERFACE cxx_std_20)
    target_link_libraries(ordatrix_stm32f7_cpp INTERFACE ordatrix_stm32f7 ordatrix_rs485_cpp ordatrix_crc_stm32_cpp ordatrix_cpp)
    if(_odx_has_stm32f7_sdk)
        list(APPEND ODX_EXPORT_TARGETS ordatrix_stm32f7 ordatrix_stm32f7_cpp)
    endif()
endif()
