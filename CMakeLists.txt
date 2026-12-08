# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.22)

if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

project(ordatrix
    VERSION 1.0.0
    DESCRIPTION "Ordatrix deterministic binary protocol and C11/C++20 library"
    HOMEPAGE_URL "https://github.com/flichet/libordatrix"
    LANGUAGES C CXX
)

include(GNUInstallDirs)

if(CMAKE_SYSTEM_NAME STREQUAL "Generic")
    set(_odx_host_default OFF)
else()
    set(_odx_host_default ${PROJECT_IS_TOP_LEVEL})
endif()
option(ODX_BUILD_TESTS "Build Ordatrix unit and integration tests" ${_odx_host_default})
option(ODX_BUILD_EXAMPLES "Build Ordatrix examples" ${PROJECT_IS_TOP_LEVEL})
option(ODX_BUILD_FUZZ "Build Ordatrix fuzz targets" ${_odx_host_default})
option(ODX_BUILD_BENCHMARKS "Build Ordatrix core benchmarks" ${_odx_host_default})
option(ODX_INSTALL "Generate Ordatrix install and CPack targets" ${PROJECT_IS_TOP_LEVEL})
option(ODX_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ${PROJECT_IS_TOP_LEVEL})
option(ODX_ENABLE_SANITIZERS "Enable ASan/UBSan checks when supported by toolchain" OFF)
option(ODX_ENABLE_TSAN "Enable ThreadSanitizer (-fsanitize=thread) when supported" OFF)
option(ODX_ENABLE_COVERAGE "Enable code coverage instrumentation for core library" OFF)
option(ODX_ENABLE_FUZZER "Link libFuzzer engine instead of standalone fuzz driver" OFF)
option(ODX_ENABLE_USER_FILE "Include odx_user.h user configuration overrides (ODX_INCLUDE_USER_DEFINE_FILE)" OFF)
set(ODX_USER_FILE_DIR "" CACHE PATH "Optional directory containing custom odx_user.h")
set(ODX_USER_FILE "" CACHE STRING "Optional header path or filename defining user overrides (ODX_USER_FILE)")

if(ODX_ENABLE_SANITIZERS AND ODX_ENABLE_TSAN)
    message(FATAL_ERROR "ODX_ENABLE_SANITIZERS and ODX_ENABLE_TSAN are mutually exclusive")
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/compiler_warnings.cmake")

set(ODX_SOURCES
    src/odx_version.c src/odx_crc.c src/odx_frame.c src/odx_dgram.c src/odx_dgram_rx.c
    src/odx_cbor_enc.c src/odx_cbor_dec.c src/odx_session.c src/odx_session_rx.c
    src/odx_session_tx.c src/odx_session_client.c src/odx_session_sbo.c
    src/odx_session_dispatch.c src/odx_schema.c src/odx_blob.c
    src/odx_link.c src/odx_link_bind.c src/odx_link_val.c src/odx_link_stream.c
    src/odx_link_proto.c src/odx_link_ops.c src/odx_link_browse.c src/odx_link_client.c
    src/odx_link_ctrl.c src/odx_link_hello.c src/odx_link_xfer.c src/odx_link_xfer_rx.c
    src/odx_link_transport.c src/odx_link_opts.c src/odx_units.c
)

add_library(ordatrix STATIC ${ODX_SOURCES})
add_library(ordatrix::ordatrix ALIAS ordatrix)
set_target_properties(ordatrix PROPERTIES
    EXPORT_NAME ordatrix C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
target_compile_features(ordatrix PUBLIC c_std_11)
target_include_directories(ordatrix PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
set(_odx_user_file_enabled OFF)
set(_odx_user_file_abs "")
set(_odx_user_file_macro "")
if(ODX_ENABLE_USER_FILE OR NOT "${ODX_USER_FILE}" STREQUAL "")
    set(_odx_user_file_enabled ON)
    target_compile_definitions(ordatrix PUBLIC ODX_INCLUDE_USER_DEFINE_FILE)
    if(ODX_USER_FILE_DIR)
        get_filename_component(_odx_user_dir_abs "${ODX_USER_FILE_DIR}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        if(NOT EXISTS "${_odx_user_dir_abs}/odx_user.h" AND "${ODX_USER_FILE}" STREQUAL "")
            message(FATAL_ERROR "ODX_USER_FILE_DIR '${_odx_user_dir_abs}' does not contain odx_user.h")
        endif()
        target_include_directories(ordatrix BEFORE PUBLIC $<BUILD_INTERFACE:${_odx_user_dir_abs}>)
    endif()
    if(NOT "${ODX_USER_FILE}" STREQUAL "")
        get_filename_component(_odx_user_cand_abs "${ODX_USER_FILE}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        set(_odx_uf_resolved "")
        if(EXISTS "${_odx_user_cand_abs}")
            set(_odx_uf_resolved "${_odx_user_cand_abs}")
        elseif(ODX_USER_FILE_DIR AND EXISTS "${_odx_user_dir_abs}/${ODX_USER_FILE}")
            set(_odx_uf_resolved "${_odx_user_dir_abs}/${ODX_USER_FILE}")
        else()
            message(FATAL_ERROR "ODX_USER_FILE '${ODX_USER_FILE}' was not found")
        endif()
        get_filename_component(_odx_uf_dir "${_odx_uf_resolved}" DIRECTORY)
        get_filename_component(_odx_uf_name "${_odx_uf_resolved}" NAME)
        set(_odx_user_file_abs "${_odx_uf_resolved}")
        set(_odx_user_file_macro "${_odx_uf_name}")
        target_include_directories(ordatrix BEFORE PUBLIC $<BUILD_INTERFACE:${_odx_uf_dir}>)
        target_compile_definitions(ordatrix PUBLIC
            "$<BUILD_INTERFACE:ODX_USER_FILE=<${_odx_uf_name}>>"
            "$<INSTALL_INTERFACE:ODX_USER_FILE=\"${_odx_uf_name}\">"
        )
    endif()
endif()
odx_apply_c_warnings(ordatrix)
odx_apply_core_stack_guard(ordatrix)
odx_enable_sanitizers(ordatrix)
odx_enable_tsan(ordatrix)
odx_enable_coverage(ordatrix)
odx_enable_fuzzer_instrumentation(ordatrix)

add_library(ordatrix_cpp INTERFACE)
add_library(ordatrix::cpp ALIAS ordatrix_cpp)
set_target_properties(ordatrix_cpp PROPERTIES EXPORT_NAME cpp)
target_compile_features(ordatrix_cpp INTERFACE cxx_std_20)
target_compile_options(ordatrix_cpp INTERFACE $<$<AND:$<CXX_COMPILER_ID:MSVC>,$<COMPILE_LANGUAGE:CXX>>:/Zc:__cplusplus>)
target_link_libraries(ordatrix_cpp INTERFACE ordatrix)

set(ODX_EXPORT_TARGETS ordatrix ordatrix_cpp)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/modules.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/adapters.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests.cmake")

if(ODX_INSTALL)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/install.cmake")
endif()
