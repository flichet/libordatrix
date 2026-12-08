/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

#include "ordatrix/odx_netxduo.hpp"
#include "ordatrix/odx_threadx.hpp"

namespace {

struct NxEdgeEnv {
    NX_PACKET_POOL pool_srv{};
    NX_PACKET_POOL pool_cli{};
    NX_IP ip_srv{};
    NX_IP ip_cli{};
    std::array<uint8_t, 64U * 2048U> mem_srv{};
    std::array<uint8_t, 64U * 2048U> mem_cli{};

    void setup(ULONG blk_sz = 1600UL) {
        odx_nx_mock_reset();
        odx_tx_mock_reset();
        odx_tx_mock_set_time(100UL);
        ASSERT_EQ(nx_packet_pool_create(&pool_srv, const_cast<CHAR *>("ps"), blk_sz, mem_srv.data(),
                                        static_cast<ULONG>(mem_srv.size())),
                  NX_SUCCESS);
        ASSERT_EQ(nx_packet_pool_create(&pool_cli, const_cast<CHAR *>("pc"), blk_sz, mem_cli.data(),
                                        static_cast<ULONG>(mem_cli.size())),
                  NX_SUCCESS);
        ASSERT_EQ(nx_ip_create(&ip_srv, const_cast<CHAR *>("srv"), IP_ADDRESS(192, 0, 2, 10), 0xFFFFFF00UL, &pool_srv,
                               nullptr, nullptr, 0UL, 1U),
                  NX_SUCCESS);
        ASSERT_EQ(nx_ip_create(&ip_cli, const_cast<CHAR *>("cli"), IP_ADDRESS(192, 0, 2, 20), 0xFFFFFF00UL, &pool_cli,
                               nullptr, nullptr, 0UL, 1U),
                  NX_SUCCESS);
    }

    void teardown() {
        EXPECT_EQ(odx_nx_mock_pool_in_use(&pool_srv), 0UL);
        EXPECT_EQ(odx_nx_mock_pool_in_use(&pool_cli), 0UL);
        (void)nx_ip_delete(&ip_cli);
        (void)nx_ip_delete(&ip_srv);
        (void)nx_packet_pool_delete(&pool_cli);
        (void)nx_packet_pool_delete(&pool_srv);
    }
};

template <typename NodeA, typename NodeB, typename CondFn>
bool pump_pair(NodeA &a, NodeB &b, CondFn &&cond, int max_iters = 150) {
    uint32_t t = odx_threadx_tick_ms(nullptr);
    for (int i = 0; i < max_iters; ++i) {
        if (cond()) { return true; }
        t += 5U;
        odx_tx_mock_advance_time(5UL);
        (void)a.poll(t);
        (void)b.poll(t);
        if (cond()) { return true; }
    }
    return cond();
}

TEST(NetxDuoAdapter, ChunkingUpperBoundWindowOverflowPendingRelistenAndDisconnectScrub) {
    NxEdgeEnv env;
    env.setup(2048UL);

    odx::NetxDuoNode<> srv;
    odx::NetxDuoNode<> cli;
    ASSERT_EQ(srv.init({.ip = &env.ip_srv,
                        .pool = &env.pool_srv,
                        .tcp_port = 19530U,
                        .xfer_mode = ODX_NETXDUO_MODE_BUFFERED,
                        .node_id = 10U,
                        .boot_id = 101U,
                        .get_tick_ms = &odx_threadx_tick_ms}),
              odx::Status::Ok);
    ASSERT_EQ(cli.init({.ip = &env.ip_cli,
                        .pool = &env.pool_cli,
                        .remote_ip = IP_ADDRESS(192, 0, 2, 10),
                        .remote_tcp_port = 19530U,
                        .xfer_mode = ODX_NETXDUO_MODE_BUFFERED,
                        .node_id = 20U,
                        .boot_id = 202U,
                        .get_tick_ms = &odx_threadx_tick_ms}),
              odx::Status::Ok);
    ASSERT_TRUE(pump_pair(srv, cli, [&]() { return srv.is_connected() && cli.is_connected(); }));

    /* >1460 B TCP send chunks cleanly and handles NX_UPPER_BOUND_ERROR (536 B clamp) + NX_WINDOW_OVERFLOW. */
    std::array<uint8_t, 1600> big_tx{};
    big_tx.fill(0x5AU);
    odx_nx_mock_set_tcp_tx_status(&cli.netx()->tcp_sock, NX_UPPER_BOUND_ERROR, 1U);
    const int32_t sent_ub = cli.netx()->transport.send_reliable(cli.netx(), big_tx.data(), 1500U);
    EXPECT_EQ(sent_ub, 1500);
    EXPECT_EQ(cli.stats().tx_send_failures, 0U);
    EXPECT_EQ(odx_nx_mock_pool_in_use(&env.pool_cli), 0UL);

    odx_nx_mock_set_tcp_tx_status(&cli.netx()->tcp_sock, NX_WINDOW_OVERFLOW, 1U);
    EXPECT_EQ(cli.netx()->transport.send_reliable(cli.netx(), big_tx.data(), 64U), 0);
    EXPECT_EQ(cli.stats().tx_send_failures, 0U);
    EXPECT_EQ(odx_nx_mock_pool_in_use(&env.pool_cli), 0UL);

    /* Arm server SBO/staging + client pending schema & txn, then force disconnect + NX_CONNECTION_PENDING relisten. */
    std::atomic<bool> schema_cb_hit{false};
    odx::Status schema_st = odx::Status::Ok;
    ASSERT_EQ(cli.connect_async(1000U,
                                [&](odx::Status st, const odx::LinkHelloInfo &) {
                                    schema_st = st;
                                    schema_cb_hit.store(true, std::memory_order_release);
                                }),
              odx::Status::Ok);
    srv.link().raw()->session.sbo_armed = true;
    srv.link().raw()->session.sbo_token = 0x12345ULL;
    srv.link().raw()->staged_param_valid = true;
    srv.link().raw()->staged_cmd_valid = true;
    srv.link().raw()->session.tx_flush_stalled = true;
    odx_nx_mock_set_tcp_relisten_pending(&srv.netx()->tcp_sock, 1U);

    odx_nx_mock_force_tcp_disconnect(&cli.netx()->tcp_sock);
    (void)srv.poll(odx_threadx_tick_ms(nullptr));
    (void)cli.poll(odx_threadx_tick_ms(nullptr));

    EXPECT_TRUE(schema_cb_hit.load(std::memory_order_acquire));
    EXPECT_EQ(schema_st, odx::Status::Io);
    EXPECT_FALSE(srv.link().raw()->session.sbo_armed);
    EXPECT_EQ(srv.link().raw()->session.sbo_token, 0ULL);
    EXPECT_FALSE(srv.link().raw()->staged_param_valid);
    EXPECT_FALSE(srv.link().raw()->staged_cmd_valid);
    EXPECT_FALSE(srv.link().raw()->session.tx_flush_stalled);
    EXPECT_EQ(srv.link().raw()->cfg.expected_node_id, ODX_NODE_ID_ANY);

    /* Relisten succeeded even though nx_tcp_server_socket_relisten returned NX_CONNECTION_PENDING; verify reconnect! */
    ASSERT_TRUE(pump_pair(
        srv, cli, [&]() { return srv.is_connected() && cli.is_connected() && (srv.stats().tcp_reconnects >= 2U); }));

    srv.deinit();
    cli.deinit();
    env.teardown();
}

} /* namespace */
