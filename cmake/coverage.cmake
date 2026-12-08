# SPDX-License-Identifier: Apache-2.0
get_filename_component(_odx_cc_dir "${CMAKE_C_COMPILER}" DIRECTORY)
get_property(_odx_cov_targets GLOBAL PROPERTY ODX_COV_BIN_TARGETS)
set(_odx_cov_deps ${_odx_cov_targets} test_crc32c_small_table)
if(TARGET bench_core)
    list(APPEND _odx_cov_deps bench_core)
endif()
if(TARGET test_user_config_utf8)
    list(APPEND _odx_cov_deps test_user_config_utf8)
endif()
if(TARGET test_user_config_max_bounds)
    list(APPEND _odx_cov_deps test_user_config_max_bounds)
endif()
get_property(_odx_is_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(_odx_is_multi_config)
    set(_odx_ctest_cfg_args -C $<CONFIG>)
else()
    set(_odx_ctest_cfg_args "")
endif()

if(CMAKE_C_COMPILER_ID MATCHES "Clang" OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    find_program(ODX_LLVM_PROFDATA NAMES llvm-profdata HINTS "${_odx_cc_dir}" REQUIRED)
    find_program(ODX_LLVM_COV NAMES llvm-cov HINTS "${_odx_cc_dir}" REQUIRED)
    set(_odx_obj_args "")
    foreach(_t IN LISTS _odx_cov_targets)
        list(APPEND _odx_obj_args "$<TARGET_FILE:${_t}>")
    endforeach()
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/llvm_cov_bins.txt" CONTENT "$<JOIN:${_odx_obj_args},\n>\n")
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/coverage")
    add_custom_target(coverage
        COMMAND "${CMAKE_COMMAND}" -E remove_directory "${CMAKE_CURRENT_BINARY_DIR}/coverage"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/coverage"
        COMMAND "${CMAKE_CTEST_COMMAND}" ${_odx_ctest_cfg_args} --test-dir "${CMAKE_CURRENT_BINARY_DIR}" --output-on-failure
        COMMAND "${CMAKE_COMMAND}"
            "-DPROFDATA_EXE=${ODX_LLVM_PROFDATA}"
            "-DCOV_EXE=${ODX_LLVM_COV}"
            "-DCOV_DIR=${CMAKE_CURRENT_BINARY_DIR}/coverage"
            "-DSRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
            "-DODX_BUILD_router_FLAG=${ODX_BUILD_ROUTER_MODULE}"
            "-DODX_BUILD_arq_FLAG=${ODX_BUILD_ARQ_MODULE}"
            "-DODX_BUILD_rs485_FLAG=${ODX_BUILD_RS485_MODULE}"
            "-DODX_BUILD_scope_FLAG=${ODX_BUILD_SCOPE_MODULE}"
            "-DODX_BUILD_persist_FLAG=${ODX_BUILD_PERSIST_MODULE}"
            "-DODX_BUILD_ota_FLAG=${ODX_BUILD_OTA_MODULE}"
            "-DMIN_LINE_COV=98.0"
            "-DMIN_BRANCH_COV=95.0"
            "-DBINARIES_FILE=${CMAKE_CURRENT_BINARY_DIR}/llvm_cov_bins.txt"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/run_llvm_cov.cmake"
        DEPENDS ${_odx_cov_deps}
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        USES_TERMINAL
        COMMENT "Running CTest and generating Clang branch coverage report for core"
    )
elseif(CMAKE_C_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    find_program(ODX_GCOV NAMES gcov HINTS "${_odx_cc_dir}" REQUIRED)
    add_custom_target(coverage
        COMMAND "${CMAKE_COMMAND}"
            "-DBUILD_DIR=${CMAKE_CURRENT_BINARY_DIR}"
            "-DSRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
            "-DCLEAN_ONLY=ON"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/run_gcov.cmake"
        COMMAND "${CMAKE_CTEST_COMMAND}" ${_odx_ctest_cfg_args} --test-dir "${CMAKE_CURRENT_BINARY_DIR}" --output-on-failure
        COMMAND "${CMAKE_COMMAND}"
            "-DGCOV_EXE=${ODX_GCOV}"
            "-DBUILD_DIR=${CMAKE_CURRENT_BINARY_DIR}"
            "-DSRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
            "-DODX_BUILD_router_FLAG=${ODX_BUILD_ROUTER_MODULE}"
            "-DODX_BUILD_arq_FLAG=${ODX_BUILD_ARQ_MODULE}"
            "-DODX_BUILD_rs485_FLAG=${ODX_BUILD_RS485_MODULE}"
            "-DODX_BUILD_scope_FLAG=${ODX_BUILD_SCOPE_MODULE}"
            "-DODX_BUILD_persist_FLAG=${ODX_BUILD_PERSIST_MODULE}"
            "-DODX_BUILD_ota_FLAG=${ODX_BUILD_OTA_MODULE}"
            "-DMIN_LINE_COV=98.0"
            "-DMIN_BRANCH_COV=95.0"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/run_gcov.cmake"
        DEPENDS ${_odx_cov_deps}
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        USES_TERMINAL
        COMMENT "Running CTest and generating GCC branch coverage summary for core"
    )
endif()
