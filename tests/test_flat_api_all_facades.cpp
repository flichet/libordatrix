/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

#include "flat_api_test_rig.hpp"
#include "mock_io.h"
#ifdef ODX_TEST_HAS_AMP_SHM
#include "ordatrix/odx_amp_shm.hpp"
#endif
#ifdef ODX_TEST_HAS_SOCKET
#include "ordatrix/odx_socket.hpp"
#endif
#ifdef ODX_TEST_HAS_SERIAL
#include "ordatrix/odx_serial.hpp"
#endif
#ifdef ODX_TEST_HAS_RS485
#include "ordatrix/odx_rs485.hpp"
#endif
#ifdef ODX_TEST_HAS_NETXDUO
#include "ordatrix/odx_netxduo.hpp"
#include "ordatrix/odx_threadx.hpp"
#endif
#ifdef ODX_TEST_HAS_STM32F7
#include "ordatrix/odx_stm32f7.hpp"
#include "ordatrix/odx_threadx.hpp"
#endif

namespace {

enum LegacyUnscopedMode { LEGACY_OFF = 0, LEGACY_ON = 1 };
ODX_ENUM(LegacyUnscopedMode, LEGACY_OFF, LEGACY_ON);

TEST(FlatApiAllFacades, Cpp20CFlatHeaderInteroperability) {
    odx::Link<16U, 8U, 1024U, 1024U> link;
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);
    ASSERT_EQ(link.init(bus.dgram_io_a, &bus.ctx_a, bus.pipe_io_a, &bus.ctx_a, 1U, 1U, 2U), odx::Status::Ok);

    bool b = false;
    int8_t i8 = 1;
    uint8_t u8 = 2U;
    int16_t i16 = -3;
    uint16_t u16 = 4U;
    int32_t i32 = 5;
    float f = 1.5F;
    LegacyUnscopedMode lm = LEGACY_OFF;

    EXPECT_EQ(odx_param(link.raw(), &b, "cpp_b", ODX_MODE_READ_WRITE), ODX_OK);
    EXPECT_EQ(odx_param(link.raw(), &i8, "cpp_i8", ODX_MODE_READ_WRITE), ODX_OK);
    EXPECT_EQ(odx_param(link.raw(), &u8, "cpp_u8", ODX_MODE_READ_WRITE), ODX_OK);
    EXPECT_EQ(odx_param(link.raw(), &i16, "cpp_i16", ODX_MODE_READ_WRITE), ODX_OK);
    EXPECT_EQ(odx_param(link.raw(), &u16, "cpp_u16", ODX_MODE_READ_WRITE), ODX_OK);
    EXPECT_EQ(odx_param_range(link.raw(), &i8, "cpp_ri8", static_cast<int8_t>(-10), static_cast<int8_t>(10),
                              ODX_MODE_READ_WRITE),
              ODX_OK);
    EXPECT_EQ(odx_param_range(link.raw(), &u8, "cpp_ru8", static_cast<uint8_t>(0U), static_cast<uint8_t>(20U),
                              ODX_MODE_READ_WRITE),
              ODX_OK);
    EXPECT_EQ(odx_param_range(link.raw(), &i16, "cpp_ri16", static_cast<int16_t>(-100), static_cast<int16_t>(100),
                              ODX_MODE_READ_WRITE),
              ODX_OK);
    EXPECT_EQ(odx_param_range(link.raw(), &u16, "cpp_ru16", static_cast<uint16_t>(0U), static_cast<uint16_t>(200U),
                              ODX_MODE_READ_WRITE),
              ODX_OK);
    EXPECT_EQ(odx_param_range(link.raw(), &i32, "cpp_ri32", 0, 100, ODX_MODE_READ_WRITE), ODX_OK);
    EXPECT_EQ(odx_stream(link.raw(), &u8, "cpp_su8", 10U, ODX_MODE_FAST), ODX_OK);
    EXPECT_EQ(odx_stream_rx(link.raw(), &i16, "cpp_rxi16"), ODX_OK);
    EXPECT_EQ(odx_stream(link.raw(), &f, "cpp_sf32", 10U, ODX_MODE_FAST), ODX_OK);
    EXPECT_EQ(odx_param_enum(link.raw(), &lm, "cpp_lm", LegacyUnscopedMode, ODX_MODE_READ_WRITE), ODX_OK);
    EXPECT_EQ(odx_stream_enum(link.raw(), &lm, "cpp_slm", LegacyUnscopedMode, 10U, ODX_MODE_FAST), ODX_OK);
    EXPECT_EQ(odx_stream_rx_enum(link.raw(), &lm, "cpp_rxlm", LegacyUnscopedMode), ODX_OK);
    EXPECT_EQ(ODX_ENUM_VAL_TYPE_(LegacyUnscopedMode),
              (std::is_signed_v<std::underlying_type_t<LegacyUnscopedMode>> ? ODX_VAL_I32 : ODX_VAL_U32));
    EXPECT_EQ(ODX_ENUM_VAL_TYPE_(flat_test::DriveMode),
              (std::is_signed_v<std::underlying_type_t<flat_test::DriveMode>> ? ODX_VAL_I32 : ODX_VAL_U32));
}

#ifdef ODX_TEST_HAS_RS485
struct SimUartEp {
    std::vector<uint8_t> tx;
    bool dma_active = false;
    uint32_t now_ms = 100U;
};
void rs_de(void *, bool) {}
odx_status_t rs_dma(void *ctx, const uint8_t *d, uint16_t len) {
    auto *ep = static_cast<SimUartEp *>(ctx);
    if (ep->dma_active || (len == 0U)) { return ODX_ERR_TX_BUSY; }
    ep->tx.assign(d, d + len);
    ep->dma_active = true;
    return ODX_OK;
}
uint32_t rs_now(void *ctx) { return static_cast<const SimUartEp *>(ctx)->now_ms; }
#endif

} /* namespace */

TEST(FlatApiAllFacades, LinkAndAmpShm) {
    for (bool use_atom : {false, true}) {
        odx_mock_bus_t bus{};
        odx_mock_bus_init(&bus, false);
        odx::Link<16U, 8U, 1024U, 1024U> node, peer;
        ASSERT_EQ(node.init(bus.dgram_io_a, &bus.ctx_a, bus.pipe_io_a, &bus.ctx_a, 1U, 1U, 2U), odx::Status::Ok);
        ASSERT_EQ(peer.init(bus.dgram_io_b, &bus.ctx_b, bus.pipe_io_b, &bus.ctx_b, 2U, 1U, 1U), odx::Status::Ok);
        auto pump = [&](auto &&cond) {
            for (int i = 0; (i < 40) && !cond(); ++i) {
                odx_mock_bus_advance_ms(&bus, 2U);
                (void)node.poll(bus.now_ms);
                (void)peer.poll(bus.now_ms);
                uint8_t pkt[ODX_MAX_FRAME_SIZE + 16U];
                uint16_t plen = 0U;
                size_t n = 0U;
                while ((n = odx_mock_pipe_pop(&bus.pipe_a_to_b, pkt, sizeof(pkt))) > 0U) {
                    (void)peer.feed_bytes({pkt, n});
                }
                while ((n = odx_mock_pipe_pop(&bus.pipe_b_to_a, pkt, sizeof(pkt))) > 0U) {
                    (void)node.feed_bytes({pkt, n});
                }
                while (odx_mock_dgram_pop(&bus.dgram_a_to_b, pkt, &plen)) {
                    (void)peer.feed_dgram({pkt, plen}, bus.now_ms);
                }
                while (odx_mock_dgram_pop(&bus.dgram_b_to_a, pkt, &plen)) {
                    (void)node.feed_dgram({pkt, plen}, bus.now_ms);
                }
            }
        };
        if (use_atom) {
            flat_test::verify_flat_async_pair<true>(node, peer, pump);
        } else {
            flat_test::verify_flat_async_pair<false>(node, peer, pump);
        }
    }
#ifdef ODX_TEST_HAS_AMP_SHM
    for (bool use_atom : {false, true}) {
        alignas(64) std::array<uint8_t, 16384U> shm{};
        ASSERT_EQ(odx::AmpShmEndpoint::format(shm.data(), static_cast<uint32_t>(shm.size())), odx::Status::Ok);
        odx::AmpShmLink<16U, 8U, 1024U, 1024U> node, peer;
        ASSERT_EQ(node.init(shm.data(), static_cast<uint32_t>(shm.size()), ODX_AMP_ROLE_CORE0, 1U, 10U),
                  odx::Status::Ok);
        ASSERT_EQ(peer.init(shm.data(), static_cast<uint32_t>(shm.size()), ODX_AMP_ROLE_CORE1, 2U, 20U),
                  odx::Status::Ok);
        uint32_t t = 0U;
        auto pump = [&](auto &&cond) {
            for (int i = 0; (i < 40) && !cond(); ++i) {
                t += 2U;
                (void)node.step(t);
                (void)peer.step(t);
            }
        };
        if (use_atom) {
            flat_test::verify_flat_async_pair<true>(node, peer, pump);
        } else {
            flat_test::verify_flat_async_pair<false>(node, peer, pump);
        }
    }
#endif
}

#ifdef ODX_TEST_HAS_RS485
TEST(FlatApiAllFacades, Rs485AndRs422Nodes) {
    auto pump_rs = [](auto &a, auto &b, SimUartEp &ea, SimUartEp &eb, auto &&cond) {
        for (int i = 0; (i < 60) && !cond(); ++i) {
            ea.now_ms += 2U;
            eb.now_ms = ea.now_ms;
            if (ea.dma_active) {
                auto rx = std::move(ea.tx);
                ea.tx.clear();
                ea.dma_active = false;
                (void)a.on_uart_tc(ea.now_ms);
                (void)b.on_uart_rx(rx);
            }
            if (eb.dma_active) {
                auto rx = std::move(eb.tx);
                eb.tx.clear();
                eb.dma_active = false;
                (void)b.on_uart_tc(eb.now_ms);
                (void)a.on_uart_rx(rx);
            }
            (void)a.poll(ea.now_ms);
            (void)b.poll(eb.now_ms);
        }
    };
    {
        SimUartEp ea, eb;
        odx_rs485_hw_t hwa{&rs_de, &rs_dma, &rs_now, nullptr}, hwb{&rs_de, &rs_dma, &rs_now, nullptr};
        odx::Rs485Node<> node, peer;
        ASSERT_EQ(
            node.init(hwa, &ea,
                      {.mode = ODX_RS485_MODE_RS485_MASTER, .node_id = 1U, .expected_node_id = 2U, .peer_node_id = 2U}),
            odx::Status::Ok);
        ASSERT_EQ(
            peer.init(hwb, &eb,
                      {.mode = ODX_RS485_MODE_RS485_SLAVE, .node_id = 2U, .expected_node_id = 1U, .peer_node_id = 1U}),
            odx::Status::Ok);
        flat_test::verify_flat_async_pair<false>(node, peer, [&](auto &&c) { pump_rs(node, peer, ea, eb, c); });
    }
#ifdef ODX_TEST_HAS_ARQ
    {
        SimUartEp ea, eb;
        odx_rs485_hw_t hwa{&rs_de, &rs_dma, &rs_now, nullptr}, hwb{&rs_de, &rs_dma, &rs_now, nullptr};
        odx::Rs422Node<> node, peer;
        ASSERT_EQ(node.init(hwa, &ea, {.node_id = 1U, .expected_node_id = 2U}), odx::Status::Ok);
        ASSERT_EQ(peer.init(hwb, &eb, {.node_id = 2U, .expected_node_id = 1U}), odx::Status::Ok);
        flat_test::verify_flat_async_pair<true>(node, peer, [&](auto &&c) { pump_rs(node, peer, ea, eb, c); });
    }
#endif
}
#endif

#if defined(ODX_TEST_HAS_SOCKET) || defined(ODX_TEST_HAS_SERIAL)
TEST(FlatApiAllFacades, SocketAndSerialLinks) {
#ifdef ODX_TEST_HAS_SOCKET
    {
        odx::SocketLink node(1U, 10U), peer(2U, 20U);
        flat_test::verify_threaded_flat_pair(node, peer, [&]() {
            ASSERT_EQ(node.listen_and_start("127.0.0.1", 0U), odx::Status::Ok);
            ASSERT_EQ(peer.connect_and_start("127.0.0.1", node.tcp_port()), odx::Status::Ok);
        });
        peer.stop();
        node.stop();
    }
#endif
#ifdef ODX_TEST_HAS_SERIAL
    {
        odx_serial_port_t pa{}, pb{};
        ASSERT_EQ(odx_serial_open_pair(&pa, &pb), ODX_OK);
        odx::SerialLink node(1U, 10U), peer(2U, 20U);
        flat_test::verify_threaded_flat_pair(node, peer, [&]() {
            ASSERT_EQ(node.attach_and_start(pa), odx::Status::Ok);
            ASSERT_EQ(peer.attach_and_start(pb), odx::Status::Ok);
            ASSERT_EQ(peer.discover(2000U), odx::Status::Ok);
        });
        peer.stop();
        node.stop();
    }
#endif
}
#endif

#ifdef ODX_TEST_HAS_NETXDUO
TEST(FlatApiAllFacades, NetxDuoNode) {
    odx_nx_mock_reset();
    odx_tx_mock_reset();
    odx_tx_mock_set_time(100U);
    NX_PACKET_POOL ps{}, pc{};
    NX_IP isrv{}, icli{};
    std::array<uint8_t, 64U * 1024U> ms{}, mc{};
    ASSERT_EQ(nx_packet_pool_create(&ps, const_cast<CHAR *>("ps"), 1024U, ms.data(), static_cast<ULONG>(ms.size())),
              NX_SUCCESS);
    ASSERT_EQ(nx_packet_pool_create(&pc, const_cast<CHAR *>("pc"), 1024U, mc.data(), static_cast<ULONG>(mc.size())),
              NX_SUCCESS);
    ASSERT_EQ(nx_ip_create(&isrv, const_cast<CHAR *>("s"), IP_ADDRESS(192, 0, 2, 10), 0xFFFFFF00U, &ps, nullptr,
                           nullptr, 0U, 1U),
              NX_SUCCESS);
    ASSERT_EQ(nx_ip_create(&icli, const_cast<CHAR *>("c"), IP_ADDRESS(192, 0, 2, 20), 0xFFFFFF00U, &pc, nullptr,
                           nullptr, 0U, 1U),
              NX_SUCCESS);
    {
        odx::NetxDuoNode<> node, peer;
        ASSERT_EQ(node.init({.ip = &isrv,
                             .pool = &ps,
                             .tcp_port = 19510U,
                             .node_id = 10U,
                             .boot_id = 1U,
                             .get_tick_ms = &odx_threadx_tick_ms}),
                  odx::Status::Ok);
        ASSERT_EQ(peer.init({.ip = &icli,
                             .pool = &pc,
                             .remote_ip = IP_ADDRESS(192, 0, 2, 10),
                             .remote_tcp_port = 19510U,
                             .node_id = 20U,
                             .boot_id = 2U,
                             .get_tick_ms = &odx_threadx_tick_ms}),
                  odx::Status::Ok);
        auto pump = [&](auto &&cond) {
            for (int i = 0; (i < 120) && !cond(); ++i) {
                odx_tx_mock_advance_time(5U);
                uint32_t t = odx_threadx_tick_ms(nullptr);
                (void)node.poll(t);
                (void)peer.poll(t);
            }
        };
        pump([&]() { return node.is_connected() && peer.is_connected(); });
        flat_test::verify_flat_async_pair<false>(node, peer, pump);
    }
    (void)nx_ip_delete(&icli);
    (void)nx_ip_delete(&isrv);
    (void)nx_packet_pool_delete(&pc);
    (void)nx_packet_pool_delete(&ps);
}
#endif

#ifdef ODX_TEST_HAS_STM32F7
TEST(FlatApiAllFacades, Stm32f7Nodes) {
    auto pump_f7 = [](auto &a, auto &b, UART_HandleTypeDef &ha, UART_HandleTypeDef &hb, uint32_t &t, auto &&cond) {
        for (int i = 0; (i < 160) && !cond(); ++i) {
            t += 2U;
            odx_stm32f7_mock_set_tick(t);
            if (ha.mock_tx_dma_active || ha.mock_tx_it_active) {
                std::memcpy(hb.pRxBuffPtr, ha.pTxBuffPtr, ha.TxXferSize);
                ha.mock_tx_dma_active = ha.mock_tx_it_active = false;
                a.on_hal_tx_cplt();
                hb.RxState = HAL_UART_STATE_READY;
                b.on_hal_rx_event(ha.TxXferSize);
            }
            if (hb.mock_tx_dma_active || hb.mock_tx_it_active) {
                std::memcpy(ha.pRxBuffPtr, hb.pTxBuffPtr, hb.TxXferSize);
                hb.mock_tx_dma_active = hb.mock_tx_it_active = false;
                b.on_hal_tx_cplt();
                ha.RxState = HAL_UART_STATE_READY;
                a.on_hal_rx_event(hb.TxXferSize);
            }
            (void)a.poll(t);
            (void)b.poll(t);
        }
    };
    {
        odx_stm32f7_mock_reset(true);
        UART_HandleTypeDef ha{}, hb{};
        GPIO_TypeDef ga{}, gb{};
        odx::Stm32f7Rs485Node<> node, peer;
        ASSERT_EQ(node.init({.huart = &ha,
                             .xfer_mode = ODX_STM32F7_UART_MODE_DMA,
                             .de_port = &ga,
                             .de_pin = GPIO_PIN_1,
                             .mode = ODX_RS485_MODE_RS485_MASTER,
                             .node_id = 1U,
                             .boot_id = 1U,
                             .expected_node_id = 2U,
                             .peer_node_id = 2U}),
                  odx::Status::Ok);
        ASSERT_EQ(peer.init({.huart = &hb,
                             .xfer_mode = ODX_STM32F7_UART_MODE_DMA,
                             .de_port = &gb,
                             .de_pin = GPIO_PIN_1,
                             .mode = ODX_RS485_MODE_RS485_SLAVE,
                             .node_id = 2U,
                             .boot_id = 2U,
                             .expected_node_id = 1U,
                             .peer_node_id = 1U}),
                  odx::Status::Ok);
        uint32_t t = 0U;
        flat_test::verify_flat_async_pair<false>(node, peer, [&](auto &&c) { pump_f7(node, peer, ha, hb, t, c); });
    }
#ifdef ODX_TEST_HAS_ARQ
    {
        odx_stm32f7_mock_reset(true);
        UART_HandleTypeDef ha{}, hb{};
        odx::Stm32f7Rs422Node<> node, peer;
        ASSERT_EQ(node.init({.huart = &ha,
                             .xfer_mode = ODX_STM32F7_UART_MODE_DMA,
                             .node_id = 1U,
                             .boot_id = 1U,
                             .expected_node_id = 2U}),
                  odx::Status::Ok);
        ASSERT_EQ(peer.init({.huart = &hb,
                             .xfer_mode = ODX_STM32F7_UART_MODE_DMA,
                             .node_id = 2U,
                             .boot_id = 2U,
                             .expected_node_id = 1U}),
                  odx::Status::Ok);
        uint32_t t = 0U;
        flat_test::verify_flat_async_pair<true>(node, peer, [&](auto &&c) { pump_f7(node, peer, ha, hb, t, c); });
    }
#endif
}
#endif
