# SPDX-License-Identifier: Apache-2.0
include(CMakePackageConfigHelpers)

install(TARGETS ${ODX_EXPORT_TARGETS}
    EXPORT OrdatrixTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    INCLUDES DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
)

install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/include/ordatrix"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
)
if(_odx_user_file_enabled)
    if(NOT "${_odx_user_file_abs}" STREQUAL "")
        install(FILES "${_odx_user_file_abs}"
            DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/ordatrix"
        )
    elseif(ODX_USER_FILE_DIR AND EXISTS "${_odx_user_dir_abs}/odx_user.h")
        install(FILES "${_odx_user_dir_abs}/odx_user.h"
            DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/ordatrix"
        )
    endif()
endif()

set(_odx_install_threadx FALSE)
if(ODX_BUILD_THREADX_ADAPTER AND _odx_has_threadx_sdk)
    set(_odx_install_threadx TRUE)
endif()
set(_odx_install_netxduo FALSE)
if(ODX_BUILD_NETXDUO_ADAPTER AND _odx_has_netxduo_sdk)
    set(_odx_install_netxduo TRUE)
endif()
set(_odx_install_stm32f7 FALSE)
if(ODX_BUILD_STM32F7_ADAPTER AND _odx_has_stm32f7_sdk)
    set(_odx_install_stm32f7 TRUE)
endif()

set(_odx_adapter_inc_map
    "ODX_BUILD_SOCKET_ADAPTER|adapters/socket/include/ordatrix"
    "ODX_BUILD_SERIAL_ADAPTER|adapters/serial/include/ordatrix"
    "ODX_BUILD_CRC_ARM_ACLE_ADAPTER|adapters/crc_arm_acle/include/ordatrix"
    "ODX_BUILD_CRC_STM32_ADAPTER|adapters/crc_stm32/include/ordatrix"
    "ODX_BUILD_AMP_SHM_ADAPTER|adapters/amp_shm/include/ordatrix"
    "ODX_BUILD_ROUTER_MODULE|adapters/router/include/ordatrix"
    "ODX_BUILD_ARQ_MODULE|adapters/arq/include/ordatrix"
    "ODX_BUILD_RS485_MODULE|adapters/rs485/include/ordatrix"
    "ODX_BUILD_SCOPE_MODULE|adapters/scope/include/ordatrix"
    "ODX_BUILD_PERSIST_MODULE|adapters/persist/include/ordatrix"
    "ODX_BUILD_OTA_MODULE|adapters/ota/include/ordatrix"
    "_odx_install_threadx|adapters/threadx/include/ordatrix"
    "_odx_install_netxduo|adapters/netxduo/include/ordatrix"
    "_odx_install_stm32f7|adapters/stm32f7/include/ordatrix"
)
foreach(_entry IN LISTS _odx_adapter_inc_map)
    string(REPLACE "|" ";" _parts "${_entry}")
    list(GET _parts 0 _opt)
    list(GET _parts 1 _rel_inc)
    if(${_opt})
        install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/${_rel_inc}"
            DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
        )
    endif()
endforeach()
if(ODX_BUILD_SOCKET_ADAPTER OR ODX_BUILD_SERIAL_ADAPTER)
    install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/adapters/host_common/include/ordatrix"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
    )
endif()

install(EXPORT OrdatrixTargets
    FILE OrdatrixTargets.cmake
    NAMESPACE ordatrix::
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/Ordatrix"
)

configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/OrdatrixConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/OrdatrixConfig.cmake"
    INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/Ordatrix"
)

write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/OrdatrixConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}"
    COMPATIBILITY SameMajorVersion
)

# Keep OrdatrixConfig*.cmake and lowercase ordatrix-config*.cmake in one directory to avoid
# case-insensitive extraction collisions across Windows/macOS and Linux CPack archives.
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/ordatrix-config.cmake"
"# SPDX-License-Identifier: Apache-2.0
include(\"\${CMAKE_CURRENT_LIST_DIR}/OrdatrixConfig.cmake\")
")
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/OrdatrixConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/OrdatrixConfigVersion.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/ordatrix-config.cmake"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/Ordatrix"
)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/OrdatrixConfigVersion.cmake"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/Ordatrix"
    RENAME "ordatrix-config-version.cmake"
)

file(TO_CMAKE_PATH "${CMAKE_INSTALL_PREFIX}" ODX_PC_PREFIX)
if(IS_ABSOLUTE "${CMAKE_INSTALL_LIBDIR}")
    file(TO_CMAKE_PATH "${CMAKE_INSTALL_LIBDIR}" ODX_PC_LIBDIR)
else()
    file(TO_CMAKE_PATH "${CMAKE_INSTALL_LIBDIR}" _odx_rel_lib)
    set(ODX_PC_LIBDIR "\${prefix}/${_odx_rel_lib}")
endif()
if(IS_ABSOLUTE "${CMAKE_INSTALL_INCLUDEDIR}")
    file(TO_CMAKE_PATH "${CMAKE_INSTALL_INCLUDEDIR}" ODX_PC_INCLUDEDIR)
else()
    file(TO_CMAKE_PATH "${CMAKE_INSTALL_INCLUDEDIR}" _odx_rel_inc)
    set(ODX_PC_INCLUDEDIR "\${prefix}/${_odx_rel_inc}")
endif()

set(ODX_PC_NAME "ordatrix")
set(ODX_PC_DESCRIPTION "${PROJECT_DESCRIPTION}")
set(ODX_PC_REQUIRES_LINE "")
set(ODX_PC_LIBS "-L\${libdir} -lordatrix")
set(ODX_PC_LIBS_PRIVATE_LINE "")
if(_odx_user_file_enabled)
    set(ODX_PC_CFLAGS_EXTRA " -DODX_INCLUDE_USER_DEFINE_FILE")
    if(NOT "${_odx_user_file_macro}" STREQUAL "")
        string(APPEND ODX_PC_CFLAGS_EXTRA " -DODX_USER_FILE=\\\"${_odx_user_file_macro}\\\"")
    endif()
else()
    set(ODX_PC_CFLAGS_EXTRA "")
endif()
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/ordatrix.pc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/ordatrix.pc"
    @ONLY
)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/ordatrix.pc"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig"
)

if(WIN32)
    set(_odx_sock_sys_libs " -lws2_32 -lbcrypt")
    set(_odx_ser_sys_libs " -lbcrypt")
else()
    set(_odx_sock_sys_libs " -lpthread")
    set(_odx_ser_sys_libs " -lpthread")
endif()

if(ODX_BUILD_ARQ_MODULE)
    set(_odx_rs485_pc_req "ordatrix ordatrix-arq")
    set(_odx_rs485_pc_cflags " -DODX_RS485_HAS_ARQ=1")
else()
    set(_odx_rs485_pc_req "ordatrix")
    set(_odx_rs485_pc_cflags "")
endif()

set(_odx_pc_mod_map
    "ODX_BUILD_ROUTER_MODULE|router|router|zero-repack frame router|"
    "ODX_BUILD_ARQ_MODULE|arq|arq|Selective-Repeat ARQ|"
    "ODX_BUILD_RS485_MODULE|rs485|rs485|RS-422/RS-485 fieldbus||${_odx_rs485_pc_req}|${_odx_rs485_pc_cflags}"
    "ODX_BUILD_SCOPE_MODULE|scope|scope|pre-trigger RAM ring oscilloscope|"
    "ODX_BUILD_PERSIST_MODULE|persist|persist|dual-slot A/B parameter persistence|"
    "ODX_BUILD_OTA_MODULE|ota|ota|format-agnostic streaming firmware OTA receiver|"
    "ODX_BUILD_SOCKET_ADAPTER|socket|socket|OS UDP/TCP socket adapter|${_odx_sock_sys_libs}"
    "ODX_BUILD_SERIAL_ADAPTER|serial|serial|OS serial/pipe adapter|${_odx_ser_sys_libs}"
    "ODX_BUILD_AMP_SHM_ADAPTER|amp-shm|amp_shm|lock-free Shared-SRAM AMP adapter|"
    "ODX_BUILD_CRC_STM32_ADAPTER|crc-stm32|crc_stm32|STM32 CRCv2 hardware adapter||ordatrix"
    "ODX_BUILD_CRC_ARM_ACLE_ADAPTER|crc-arm-acle|crc_arm_acle|ARMv8 ACLE CRC-32C adapter||ordatrix"
    "_odx_install_threadx|threadx|threadx|Eclipse ThreadX RTOS adapter||ordatrix"
    "_odx_install_netxduo|netxduo|netxduo|Eclipse NetX Duo dual UDP/TCP adapter||ordatrix"
    "_odx_install_stm32f7|stm32f7|stm32f7|STM32F7 HAL UART/D-Cache/MPU adapter||ordatrix ordatrix-rs485 ordatrix-crc-stm32|${_odx_rs485_pc_cflags}"
)
foreach(_pc_entry IN LISTS _odx_pc_mod_map)
    string(REPLACE "|" ";" _pc_parts "${_pc_entry}")
    list(GET _pc_parts 0 _pc_opt)
    list(GET _pc_parts 1 _pc_slug)
    list(GET _pc_parts 2 _pc_lib)
    list(GET _pc_parts 3 _pc_desc)
    list(GET _pc_parts 4 _pc_sys)
    set(_pc_req "ordatrix")
    set(_pc_cflags "")
    list(LENGTH _pc_parts _pc_len)
    if(_pc_len GREATER 5)
        list(GET _pc_parts 5 _pc_req_v)
        if(_pc_req_v)
            set(_pc_req "${_pc_req_v}")
        endif()
    endif()
    if(_pc_len GREATER 6)
        list(GET _pc_parts 6 _pc_cflags_v)
        if(_pc_cflags_v)
            set(_pc_cflags "${_pc_cflags_v}")
        endif()
    endif()
    if(${_pc_opt})
        set(ODX_PC_NAME "ordatrix-${_pc_slug}")
        set(ODX_PC_DESCRIPTION "${PROJECT_DESCRIPTION} (${_pc_desc})")
        set(ODX_PC_REQUIRES_LINE "Requires: ${_pc_req}\n")
        set(ODX_PC_LIBS "-L\${libdir} -lordatrix_${_pc_lib}${_pc_sys}")
        set(ODX_PC_LIBS_PRIVATE_LINE "")
        set(ODX_PC_CFLAGS_EXTRA "${_pc_cflags}")
        configure_file(
            "${CMAKE_CURRENT_SOURCE_DIR}/cmake/ordatrix.pc.in"
            "${CMAKE_CURRENT_BINARY_DIR}/ordatrix-${_pc_slug}.pc"
            @ONLY
        )
        install(FILES "${CMAKE_CURRENT_BINARY_DIR}/ordatrix-${_pc_slug}.pc"
            DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig"
        )
    endif()
endforeach()

install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
    "${CMAKE_CURRENT_SOURCE_DIR}/NOTICE"
    DESTINATION "${CMAKE_INSTALL_DOCDIR}"
)

set(CPACK_PACKAGE_NAME "ordatrix")
set(CPACK_PACKAGE_VENDOR "Andrey Sablin")
set(CPACK_PACKAGE_CONTACT "flichet@gmail.com")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${PROJECT_DESCRIPTION}")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_FILE_NAME "libordatrix-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_GENERATOR "TGZ;ZIP")
include(CPack)
