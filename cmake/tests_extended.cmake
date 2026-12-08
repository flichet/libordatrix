# SPDX-License-Identifier: Apache-2.0
if(ODX_BUILD_TESTS AND (NOT CMAKE_SYSTEM_NAME STREQUAL "Generic" OR CMAKE_CROSSCOMPILING_EMULATOR))
    odx_add_c_test(test_link_browse_errors tests/test_link_browse_errors.c tests/mock_io.c)
    odx_add_c_test(test_link_cbor_guards tests/test_link_cbor_guards.c tests/mock_io.c)
    odx_add_c_test(test_crc_downgrade_profiles tests/test_crc_downgrade_profiles.c tests/mock_io.c)
    odx_add_c_test(test_link_async_schema tests/test_link_async_schema.c tests/mock_io.c)
    odx_add_c_test(test_link_hello_caps_edge tests/test_link_hello_caps_edge.c)
    odx_add_c_test(test_link_cache_limits tests/test_link_cache_limits.c tests/mock_io.c)
    odx_add_c_test(test_session_sbo_guards tests/test_session_sbo_guards.c tests/mock_io.c)
    odx_add_c_test(test_link_xfer_edge tests/test_link_xfer_edge.c)
    odx_add_c_test(test_session_rx_guards_c11 tests/test_session_rx_guards_c11.c)
    odx_add_c_test(test_link_cbor_ctrl_guards tests/test_link_cbor_ctrl_guards.c)
    odx_add_c_test(test_link_val_convert_types tests/test_link_val_convert_types.c tests/mock_io.c)
    odx_add_c_test(test_session_sbo_clock tests/test_session_sbo_clock.c tests/mock_io.c)
    odx_add_c_test(test_dgram_rx_edge tests/test_dgram_rx_edge.c tests/mock_io.c)
    odx_add_c_test(test_link_sbo_state tests/test_link_sbo_state.c tests/mock_io.c)
    odx_add_c_test(test_session_ring_edge tests/test_session_ring_edge.c tests/mock_io.c)
    odx_add_c_test(test_link_throttle_latch tests/test_link_throttle_latch.c tests/mock_io.c)
    odx_add_c_test(test_hello_transport_edge_c11 tests/test_hello_transport_edge_c11.c tests/mock_io.c)
    odx_add_c_test(test_link_buf_prescaler tests/test_link_buf_prescaler.c tests/mock_io.c)
    odx_add_c_test(test_link_wire_edge tests/test_link_wire_edge.c tests/mock_io.c)
    odx_add_c_test(test_link_browse_cmds tests/test_link_browse_cmds.c tests/mock_io.c)

    if(ODX_BUILD_ROUTER_MODULE AND ODX_BUILD_ARQ_MODULE AND ODX_BUILD_RS485_MODULE AND ODX_BUILD_PERSIST_MODULE)
        odx_add_c_test(test_arq_window_guards tests/test_arq_window_guards.c)
        target_link_libraries(test_arq_window_guards PRIVATE
            ordatrix::router ordatrix::arq ordatrix::rs485 ordatrix::persist)
        odx_add_c_test(test_rs485_master_guards tests/test_rs485_master_guards.c)
        target_link_libraries(test_rs485_master_guards PRIVATE
            ordatrix::router ordatrix::arq ordatrix::rs485 ordatrix::persist)
        odx_add_c_test(test_adapter_protocol_matrix tests/test_adapter_protocol_matrix.c tests/mock_io.c)
        target_link_libraries(test_adapter_protocol_matrix PRIVATE
            ordatrix::persist ordatrix::arq ordatrix::router ordatrix::rs485)
    endif()

    if(ODX_BUILD_SCOPE_MODULE OR ODX_BUILD_PERSIST_MODULE OR ODX_BUILD_OTA_MODULE)
        odx_add_c_test(test_mcu_ota_persist_c11 tests/test_mcu_ota_persist_c11.c tests/mock_io.c)
        odx_configure_module_guards(test_mcu_ota_persist_c11 0)
        odx_add_c_test(test_persist_scope_security_c11 tests/test_persist_scope_security_c11.c tests/mock_io.c)
        odx_configure_module_guards(test_persist_scope_security_c11 0)
    endif()

    if(ODX_BUILD_AMP_SHM_ADAPTER)
        find_package(Threads REQUIRED)
        odx_add_cxx_test(test_amp_shm_parity tests/test_amp_shm_parity.cpp)
        target_link_libraries(test_amp_shm_parity PRIVATE ordatrix::amp_shm_cpp Threads::Threads)
    endif()

    odx_add_c_test(test_qos_declarative tests/test_qos_declarative.c tests/mock_io.c)
    if(ODX_BUILD_SOCKET_ADAPTER AND ODX_BUILD_SERIAL_ADAPTER AND ODX_BUILD_RS485_MODULE AND ODX_BUILD_ARQ_MODULE AND ODX_BUILD_AMP_SHM_ADAPTER)
        find_package(Threads REQUIRED)
        odx_add_cxx_test(test_qos_symmetric_cpp tests/test_qos_symmetric_cpp.cpp)
        target_link_libraries(test_qos_symmetric_cpp PRIVATE
            ordatrix::socket_cpp ordatrix::serial_cpp ordatrix::rs485_cpp ordatrix::amp_shm_cpp Threads::Threads)
    endif()

    if(ODX_BUILD_THREADX_ADAPTER)
        find_package(Threads REQUIRED)
        odx_add_cxx_test(test_threadx_adapter tests/test_threadx_adapter.cpp tests/mocks/threadx/tx_mock.cpp)
        target_link_libraries(test_threadx_adapter PRIVATE
            ordatrix::threadx_cpp ordatrix::crc_stm32_cpp Threads::Threads)
    endif()

    if(ODX_BUILD_NETXDUO_ADAPTER AND ODX_BUILD_THREADX_ADAPTER)
        find_package(Threads REQUIRED)
        odx_add_cxx_test(test_netxduo_adapter tests/test_netxduo_adapter.cpp tests/mocks/netxduo/nx_mock.cpp
                         tests/mocks/netxduo/nx_mock_tcp.cpp tests/mocks/threadx/tx_mock.cpp)
        target_link_libraries(test_netxduo_adapter PRIVATE
            ordatrix::netxduo_cpp ordatrix::threadx_cpp Threads::Threads)
        odx_add_cxx_test(test_netxduo_edges tests/test_netxduo_edges.cpp tests/mocks/netxduo/nx_mock.cpp
                         tests/mocks/netxduo/nx_mock_tcp.cpp tests/mocks/threadx/tx_mock.cpp)
        target_link_libraries(test_netxduo_edges PRIVATE
            ordatrix::netxduo_cpp ordatrix::threadx_cpp Threads::Threads)
    endif()

    if(ODX_BUILD_STM32F7_ADAPTER AND ODX_BUILD_THREADX_ADAPTER AND ODX_BUILD_ARQ_MODULE)
        find_package(Threads REQUIRED)
        odx_add_cxx_test(test_stm32f7_adapter
            tests/test_stm32f7_adapter.cpp tests/mocks/stm32f7/stm32f7_mock.c tests/mocks/threadx/tx_mock.cpp)
        target_link_libraries(test_stm32f7_adapter PRIVATE
            ordatrix::stm32f7_cpp ordatrix::threadx_cpp Threads::Threads)
    endif()
endif()
