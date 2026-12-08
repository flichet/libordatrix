# SPDX-License-Identifier: Apache-2.0
option(ODX_BUILD_ROUTER_MODULE "Build optional zero-repack frame router module" ON)
option(ODX_BUILD_ARQ_MODULE "Build optional Selective-Repeat Micro-ARQ module" ON)
option(ODX_BUILD_RS485_MODULE "Build optional RS-422/RS-485 fieldbus transceiver, piggyback, and text tap module" ON)
option(ODX_BUILD_SCOPE_MODULE "Build optional pre-trigger RAM ring oscilloscope module" ON)
option(ODX_BUILD_PERSIST_MODULE "Build optional dual-slot A/B non-volatile parameter persistence module" ON)
option(ODX_BUILD_OTA_MODULE "Build optional fail-closed format-agnostic streaming firmware OTA receiver module" ON)

if(ODX_BUILD_ROUTER_MODULE)
    add_library(ordatrix_router STATIC
        adapters/router/src/odx_router.c
        adapters/router/src/odx_router_rx.c
    )
    add_library(ordatrix::router ALIAS ordatrix_router)
    set_target_properties(ordatrix_router PROPERTIES
        EXPORT_NAME router
        C_STANDARD 11
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF
    )
    target_include_directories(ordatrix_router
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/adapters/router/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    target_link_libraries(ordatrix_router PUBLIC ordatrix)
    odx_apply_c_warnings(ordatrix_router)
    odx_apply_core_stack_guard(ordatrix_router)
    odx_enable_sanitizers(ordatrix_router)
    odx_enable_tsan(ordatrix_router)
    odx_enable_coverage(ordatrix_router)
    odx_enable_fuzzer_instrumentation(ordatrix_router)

    add_library(ordatrix_router_cpp INTERFACE)
    add_library(ordatrix::router_cpp ALIAS ordatrix_router_cpp)
    set_target_properties(ordatrix_router_cpp PROPERTIES EXPORT_NAME router_cpp)
    target_compile_features(ordatrix_router_cpp INTERFACE cxx_std_20)
    target_link_libraries(ordatrix_router_cpp INTERFACE ordatrix_router ordatrix_cpp)
    list(APPEND ODX_EXPORT_TARGETS ordatrix_router ordatrix_router_cpp)
endif()

if(ODX_BUILD_ARQ_MODULE)
    add_library(ordatrix_arq STATIC
        adapters/arq/src/odx_arq.c
        adapters/arq/src/odx_arq_rx.c
    )
    add_library(ordatrix::arq ALIAS ordatrix_arq)
    set_target_properties(ordatrix_arq PROPERTIES
        EXPORT_NAME arq
        C_STANDARD 11
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF
    )
    target_include_directories(ordatrix_arq
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/adapters/arq/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    target_link_libraries(ordatrix_arq PUBLIC ordatrix)
    odx_apply_c_warnings(ordatrix_arq)
    odx_apply_core_stack_guard(ordatrix_arq)
    odx_enable_sanitizers(ordatrix_arq)
    odx_enable_tsan(ordatrix_arq)
    odx_enable_coverage(ordatrix_arq)
    odx_enable_fuzzer_instrumentation(ordatrix_arq)

    add_library(ordatrix_arq_cpp INTERFACE)
    add_library(ordatrix::arq_cpp ALIAS ordatrix_arq_cpp)
    set_target_properties(ordatrix_arq_cpp PROPERTIES EXPORT_NAME arq_cpp)
    target_compile_features(ordatrix_arq_cpp INTERFACE cxx_std_20)
    target_link_libraries(ordatrix_arq_cpp INTERFACE ordatrix_arq ordatrix_cpp)
    list(APPEND ODX_EXPORT_TARGETS ordatrix_arq ordatrix_arq_cpp)
endif()

if(ODX_BUILD_RS485_MODULE)
    add_library(ordatrix_rs485 STATIC
        adapters/rs485/src/odx_rs485.c
        adapters/rs485/src/odx_rs485_rx.c
        adapters/rs485/src/odx_rs485_tap.c
    )
    add_library(ordatrix::rs485 ALIAS ordatrix_rs485)
    set_target_properties(ordatrix_rs485 PROPERTIES
        EXPORT_NAME rs485
        C_STANDARD 11
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF
    )
    target_include_directories(ordatrix_rs485
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/adapters/rs485/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    target_link_libraries(ordatrix_rs485 PUBLIC ordatrix)
    odx_apply_c_warnings(ordatrix_rs485)
    odx_apply_core_stack_guard(ordatrix_rs485)
    odx_enable_sanitizers(ordatrix_rs485)
    odx_enable_tsan(ordatrix_rs485)
    odx_enable_coverage(ordatrix_rs485)
    odx_enable_fuzzer_instrumentation(ordatrix_rs485)

    add_library(ordatrix_rs485_cpp INTERFACE)
    add_library(ordatrix::rs485_cpp ALIAS ordatrix_rs485_cpp)
    set_target_properties(ordatrix_rs485_cpp PROPERTIES EXPORT_NAME rs485_cpp)
    target_compile_features(ordatrix_rs485_cpp INTERFACE cxx_std_20)
    target_link_libraries(ordatrix_rs485_cpp INTERFACE ordatrix_rs485 ordatrix_cpp)
    if(ODX_BUILD_ARQ_MODULE)
        target_link_libraries(ordatrix_rs485_cpp INTERFACE ordatrix_arq_cpp)
        target_compile_definitions(ordatrix_rs485_cpp INTERFACE ODX_RS485_HAS_ARQ=1)
    endif()
    list(APPEND ODX_EXPORT_TARGETS ordatrix_rs485 ordatrix_rs485_cpp)
endif()

macro(_odx_add_single_c_module mod_name dir_name src_file)
    add_library(ordatrix_${mod_name} STATIC adapters/${dir_name}/src/${src_file})
    add_library(ordatrix::${mod_name} ALIAS ordatrix_${mod_name})
    set_target_properties(ordatrix_${mod_name} PROPERTIES
        EXPORT_NAME ${mod_name}
        C_STANDARD 11
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF
    )
    target_include_directories(ordatrix_${mod_name}
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/adapters/${dir_name}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    target_link_libraries(ordatrix_${mod_name} PUBLIC ordatrix)
    odx_apply_c_warnings(ordatrix_${mod_name})
    odx_apply_core_stack_guard(ordatrix_${mod_name})
    odx_enable_sanitizers(ordatrix_${mod_name})
    odx_enable_tsan(ordatrix_${mod_name})
    odx_enable_coverage(ordatrix_${mod_name})
    odx_enable_fuzzer_instrumentation(ordatrix_${mod_name})

    add_library(ordatrix_${mod_name}_cpp INTERFACE)
    add_library(ordatrix::${mod_name}_cpp ALIAS ordatrix_${mod_name}_cpp)
    set_target_properties(ordatrix_${mod_name}_cpp PROPERTIES EXPORT_NAME ${mod_name}_cpp)
    target_compile_features(ordatrix_${mod_name}_cpp INTERFACE cxx_std_20)
    target_link_libraries(ordatrix_${mod_name}_cpp INTERFACE ordatrix_${mod_name} ordatrix_cpp)
    list(APPEND ODX_EXPORT_TARGETS ordatrix_${mod_name} ordatrix_${mod_name}_cpp)
endmacro()

if(ODX_BUILD_SCOPE_MODULE)
    _odx_add_single_c_module(scope scope odx_scope.c)
endif()
if(ODX_BUILD_PERSIST_MODULE)
    _odx_add_single_c_module(persist persist odx_persist.c)
endif()
if(ODX_BUILD_OTA_MODULE)
    _odx_add_single_c_module(ota ota odx_ota.c)
endif()
