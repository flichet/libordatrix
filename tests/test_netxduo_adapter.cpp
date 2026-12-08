/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "ordatrix/odx_netxduo.hpp"
#include "ordatrix/odx_threadx.hpp"

namespace {

struct CacheProbe {
    std::atomic<uint32_t> cleans{0U};
    std::atomic<uint32_t> invalidates{0U};
};

void mock_clean(void *ctx, const void *, size_t) {
    static_cast<CacheProbe *>(ctx)->cleans.fetch_add(1U, std::memory_order_relaxed);
}

void mock_inv(void *ctx, void *, size_t) {
    static_cast<CacheProbe *>(ctx)->invalidates.fetch_add(1U, std::memory_order_relaxed);
}

struct NetHandler {
    std::atomic<uint32_t> log_hits{0U};
    std::string last_log;
    void on_log(odx::LogLevel, uint32_t, std::string_view txt) {
        last_log.assign(txt.data(), txt.size());
        log_hits.fetch_add(1U, std::memory_order_release);
    }
};

struct NxTestEnv {
    NX_PACKET_POOL pool_srv{};
    NX_PACKET_POOL pool_cli{};
    NX_IP ip_srv{};
    NX_IP ip_cli{};
    std::array<uint8_t, 64U * 2048U> mem_srv{};
    std::array<uint8_t, 64U * 2048U> mem_cli{};

    void setup(ULONG blk_sz) {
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

} /* namespace */

TEST(NetxDuoAdapter, ZeroCopyDualUdpTcpHelloBrowseSboAndThreadxWake) {
    NxTestEnv env;
    env.setup(1600UL);
    CacheProbe cache_srv;
    CacheProbe cache_cli;
    NetHandler h_cli;

    odx::NetxDuoNode<> srv;
    odx::NetxDuoNode<> cli;
    ASSERT_EQ(srv.init({.ip = &env.ip_srv,
                        .pool = &env.pool_srv,
                        .tcp_port = 19500U,
                        .xfer_mode = ODX_NETXDUO_MODE_ZEROCOPY,
                        .node_id = 10U,
                        .boot_id = 101U,
                        .get_tick_ms = &odx_threadx_tick_ms,
                        .dcache_clean = &mock_clean,
                        .dcache_invalidate = &mock_inv,
                        .cache_ctx = &cache_srv}),
              odx::Status::Ok);
    ASSERT_EQ(cli.init(h_cli, {.ip = &env.ip_cli,
                               .pool = &env.pool_cli,
                               .remote_ip = IP_ADDRESS(192, 0, 2, 10),
                               .remote_tcp_port = 19500U,
                               .xfer_mode = ODX_NETXDUO_MODE_ZEROCOPY,
                               .node_id = 20U,
                               .boot_id = 202U,
                               .get_tick_ms = &odx_threadx_tick_ms,
                               .dcache_clean = &mock_clean,
                               .dcache_invalidate = &mock_inv,
                               .cache_ctx = &cache_cli}),
              odx::Status::Ok);

    int32_t gain = 12;
    float fast_v = 0.0F;
    float crit_v = 0.0F;
    std::atomic<float> fast_rx{0.0F};
    std::atomic<float> crit_rx{0.0F};
    int64_t cal_arg = 0;

    ASSERT_EQ(srv.param(gain, "gain", {.min = 0, .max = 100, .sbo = true}), odx::Status::Ok);
    ASSERT_EQ(srv.stream(fast_v, "fast", {.qos = odx::Qos::BestEffort}), odx::Status::Ok);
    ASSERT_EQ(srv.stream(crit_v, "crit", {.qos = odx::Qos::Reliable}), odx::Status::Ok);
    ASSERT_EQ(srv.cmd("cal",
                      [&](int64_t arg) {
                          cal_arg = arg;
                          return odx::Status::Ok;
                      },
                      {.sbo = true}),
              odx::Status::Ok);
    ASSERT_EQ(cli.stream_rx(fast_rx, "fast"), odx::Status::Ok);
    ASSERT_EQ(cli.stream_rx(crit_rx, "crit"), odx::Status::Ok);

    ASSERT_TRUE(pump_pair(srv, cli, [&]() { return srv.is_connected() && cli.is_connected(); }));

    std::atomic<bool> hello_ok{false};
    odx::LinkHelloInfo hinfo{};
    ASSERT_EQ(cli.connect_async(1000U,
                                [&](odx::Status st, const odx::LinkHelloInfo &info) {
                                    EXPECT_EQ(st, odx::Status::Ok);
                                    hinfo = info;
                                    hello_ok.store(true, std::memory_order_release);
                                }),
              odx::Status::Ok);
    ASSERT_TRUE(pump_pair(srv, cli, [&]() { return hello_ok.load(std::memory_order_acquire); }));
    EXPECT_EQ(hinfo.catalog_count, 4U);

    std::atomic<bool> browse_ok{false};
    std::vector<std::string> names;
    ASSERT_EQ(cli.browse_async(
                  0U, 1000U, [&](const odx_link_remote_item_t &e) { names.emplace_back(e.name); },
                  [&](odx::Status st, uint16_t, uint16_t) {
                      EXPECT_EQ(st, odx::Status::Ok);
                      browse_ok.store(true, std::memory_order_release);
                  }),
              odx::Status::Ok);
    ASSERT_TRUE(pump_pair(srv, cli, [&]() { return browse_ok.load(std::memory_order_acquire); }));
    EXPECT_EQ(names.size(), 4U);

    ASSERT_EQ(srv.push("fast", 9.5F), odx::Status::Ok);
    ASSERT_EQ(srv.push("crit", 77.25F), odx::Status::Ok);
    ASSERT_EQ(srv.log(odx::LogLevel::Info, "nx_ok", odx::Qos::Reliable), odx::Status::Ok);
    ASSERT_TRUE(pump_pair(srv, cli, [&]() {
        return (fast_rx.load() == 9.5F) && (crit_rx.load() == 77.25F) && (h_cli.log_hits.load() >= 1U);
    }));
    EXPECT_EQ(h_cli.last_log, "nx_ok");

    /* Start ThreadX runner on srv (automatically wires set_wake) and verify background SBO RPCs. */
    odx::ThreadxRunner<2048U> runner;
    ASSERT_EQ(runner.start(srv, 10U, "nx_srv"), odx::Status::Ok);
    std::atomic<bool> set_done{false};
    odx::CmdResult set_res{};
    ASSERT_EQ(cli.param_set("gain", 64,
                            [&](const odx::CmdResult &r) {
                                set_res = r;
                                set_done.store(true, std::memory_order_release);
                            },
                            {.sbo = true}),
              odx::Status::Ok);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(2500);
    while (!set_done.load(std::memory_order_acquire) && (std::chrono::steady_clock::now() < deadline)) {
        (void)cli.poll(odx_threadx_tick_ms(nullptr));
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_TRUE(set_done.load(std::memory_order_acquire));
    EXPECT_EQ(set_res.status, odx::Status::Ok);

    runner.with_lock([&]() { EXPECT_EQ(gain, 64); });
    const auto st_srv = runner.with_lock([&]() { return srv.stats(); });
    EXPECT_GT(st_srv.tx_zerocopy_packets, 0U);
    EXPECT_GT(st_srv.rx_zerocopy_packets, 0U);
    EXPECT_GT(st_srv.udp_tx_packets, 0U);
    EXPECT_GT(st_srv.tcp_tx_packets, 0U);
    EXPECT_GT(cache_srv.cleans.load(), 0U);
    EXPECT_GT(cache_cli.invalidates.load(), 0U);

    runner.stop();
    srv.deinit();
    cli.deinit();
    env.teardown();
}

TEST(NetxDuoAdapter, BufferedChainedPacketsSendFailReleaseAndReconnect) {
    NxTestEnv env;
    env.setup(128UL); /* Small pool blocks force chained multi-NX_PACKET TX/RX! */

    odx::NetxDuoNode<> srv;
    odx::NetxDuoNode<> cli;
    ASSERT_EQ(srv.init({.ip = &env.ip_srv,
                        .pool = &env.pool_srv,
                        .tcp_port = 19510U,
                        .xfer_mode = ODX_NETXDUO_MODE_BUFFERED,
                        .node_id = 10U,
                        .boot_id = 101U,
                        .get_tick_ms = &odx_threadx_tick_ms}),
              odx::Status::Ok);
    ASSERT_EQ(cli.init({.ip = &env.ip_cli,
                        .pool = &env.pool_cli,
                        .remote_ip = IP_ADDRESS(192, 0, 2, 10),
                        .remote_tcp_port = 19510U,
                        .xfer_mode = ODX_NETXDUO_MODE_BUFFERED,
                        .node_id = 20U,
                        .boot_id = 202U,
                        .get_tick_ms = &odx_threadx_tick_ms}),
              odx::Status::Ok);

    std::array<uint8_t, 512> rx_buf{};
    std::atomic<uint32_t> rx_len{0U};
    static constexpr auto kBufCb = +[](void *ctx, uint16_t, const uint8_t *, size_t len, odx_status_t st) {
        if (st == ODX_OK) {
            static_cast<std::atomic<uint32_t> *>(ctx)->store(static_cast<uint32_t>(len), std::memory_order_release);
        }
    };
    ASSERT_EQ(srv.buf_bind(10U, "cfg_blob", rx_buf, ODX_RW, kBufCb, &rx_len), odx::Status::Ok);
    ASSERT_TRUE(pump_pair(srv, cli, [&]() { return srv.is_connected() && cli.is_connected(); }));

    /* Connect & send >128 B payload forcing chained NX_PACKET allocation and extract. */
    std::atomic<bool> hello_ok{false};
    ASSERT_EQ(cli.connect_async(1000U,
                                [&](odx::Status st, const odx::LinkHelloInfo &) {
                                    if (st == odx::Status::Ok) { hello_ok.store(true, std::memory_order_release); }
                                }),
              odx::Status::Ok);
    ASSERT_TRUE(pump_pair(srv, cli, [&]() { return hello_ok.load(std::memory_order_acquire); }));

    std::array<uint8_t, 240> tx_payload{};
    for (size_t i = 0U; i < tx_payload.size(); ++i) {
        tx_payload[i] = static_cast<uint8_t>(i & 0xFFU);
    }
    std::atomic<bool> buf_done{false};
    ASSERT_EQ(cli.send_buf(10U, tx_payload,
                           [&](const odx::CmdResult &r) {
                               EXPECT_EQ(r.status, odx::Status::Ok);
                               buf_done.store(true, std::memory_order_release);
                           }),
              odx::Status::Ok);
    ASSERT_TRUE(pump_pair(srv, cli, [&]() { return buf_done.load(std::memory_order_acquire); }));
    EXPECT_EQ(rx_len.load(), 240U);
    EXPECT_GT(cli.stats().tx_buffered_packets, 0U);
    EXPECT_GT(srv.stats().rx_buffered_packets, 0U);

    /* Fault-inject UDP & TCP send failures and verify zero leaked packets in pools. */
    odx_nx_mock_set_udp_tx_fail(&cli.netx()->udp_sock, 1U);
    odx_nx_mock_set_tcp_tx_fail(&cli.netx()->tcp_sock, 1U);
    const std::array<uint8_t, 16> dummy{};
    EXPECT_LT(cli.netx()->transport.send_fast(cli.netx(), dummy.data(), 16U), 0);
    EXPECT_LT(cli.netx()->transport.send_reliable(cli.netx(), dummy.data(), 16U), 0);
    EXPECT_EQ(cli.stats().tx_send_failures, 2U);
    EXPECT_EQ(odx_nx_mock_pool_in_use(&env.pool_cli), 0UL);

    /* Simulate TCP disconnect -> server relistens & client reconnects cleanly. */
    odx_nx_mock_force_tcp_disconnect(&cli.netx()->tcp_sock);
    ASSERT_TRUE(pump_pair(srv, cli, [&]() {
        return srv.is_connected() && cli.is_connected() && (srv.stats().tcp_disconnects >= 1U) &&
               (srv.stats().tcp_reconnects >= 2U);
    }));

    srv.deinit();
    cli.deinit();
    env.teardown();
}

TEST(NetxDuoAdapter, ClientConnectTimeoutSpoofedUdpAndNoPacketBackpressure) {
    NxTestEnv env;
    env.setup(1600UL);

    odx::NetxDuoNode<> srv;
    odx::NetxDuoNode<> cli;
    ASSERT_EQ(srv.init({.ip = &env.ip_srv,
                        .pool = &env.pool_srv,
                        .tcp_port = 19520U,
                        .xfer_mode = ODX_NETXDUO_MODE_ZEROCOPY,
                        .node_id = 30U,
                        .boot_id = 301U,
                        .get_tick_ms = &odx_threadx_tick_ms}),
              odx::Status::Ok);
    odx_nx_mock_set_tcp_accept_stall(&srv.netx()->tcp_sock, true);

    ASSERT_EQ(cli.init({.ip = &env.ip_cli,
                        .pool = &env.pool_cli,
                        .remote_ip = IP_ADDRESS(192, 0, 2, 10),
                        .remote_tcp_port = 19520U,
                        .connect_timeout_ms = 50U,
                        .xfer_mode = ODX_NETXDUO_MODE_ZEROCOPY,
                        .node_id = 40U,
                        .boot_id = 402U,
                        .get_tick_ms = &odx_threadx_tick_ms}),
              odx::Status::Ok);

    (void)cli.poll(100U);
    (void)srv.poll(100U);
    EXPECT_EQ(cli.netx()->tcp_state, ODX_NETXDUO_TCP_CONNECTING);
    const uint32_t first_start_ms = cli.netx()->connect_start_ms;

    /* While accept is stalled past connect_timeout_ms (50 ms), client aborts & restarts handshake. */
    odx_tx_mock_advance_time(60UL);
    (void)cli.poll(odx_threadx_tick_ms(nullptr));
    EXPECT_FALSE(cli.is_connected());
    EXPECT_GT(cli.netx()->connect_start_ms, first_start_ms);

    odx_nx_mock_set_tcp_accept_stall(&srv.netx()->tcp_sock, false);
    ASSERT_TRUE(pump_pair(srv, cli, [&]() { return srv.is_connected() && cli.is_connected(); }));

    std::atomic<bool> hello_ok{false};
    ASSERT_EQ(cli.connect_async(1000U,
                                [&](odx::Status st, const odx::LinkHelloInfo &) {
                                    if (st == odx::Status::Ok) { hello_ok.store(true, std::memory_order_release); }
                                }),
              odx::Status::Ok);
    ASSERT_TRUE(pump_pair(srv, cli, [&]() { return hello_ok.load(std::memory_order_acquire); }));
    EXPECT_EQ(srv.netx()->peer_ip, IP_ADDRESS(192, 0, 2, 20));

    /* Spoofed/corrupt UDP datagram from rogue source must not overwrite validated peer_ip. */
    const std::array<UCHAR, 4> bad_dgram{0xDEU, 0xADU, 0xBEU, 0xEFU};
    odx_nx_mock_inject_udp_raw(&srv.netx()->udp_sock, IP_ADDRESS(192, 0, 2, 99), 44444U, bad_dgram.data(),
                               static_cast<ULONG>(bad_dgram.size()));
    (void)srv.poll(odx_threadx_tick_ms(nullptr));
    EXPECT_EQ(srv.netx()->peer_ip, IP_ADDRESS(192, 0, 2, 20));
    EXPECT_GE(srv.stats().udp_rx_packets, 1U);

    /* Pool exhaustion during TCP send returns 0 (transient backpressure) without tx_send_failures. */
    std::vector<NX_PACKET *> held;
    NX_PACKET *p = nullptr;
    while (nx_packet_allocate(&env.pool_cli, &p, NX_TCP_PACKET, NX_NO_WAIT) == NX_SUCCESS) {
        held.push_back(p);
    }
    const std::array<uint8_t, 16> frame{};
    EXPECT_EQ(cli.netx()->transport.send_reliable(cli.netx(), frame.data(), 16U), 0);
    EXPECT_EQ(cli.stats().tx_send_failures, 0U);
    for (NX_PACKET *hp : held) {
        (void)nx_packet_release(hp);
    }

    /* Disconnect while server accept is stalled verifies peer_ip / peer_udp_port / dgram_ep scrub. */
    odx_nx_mock_set_tcp_accept_stall(&srv.netx()->tcp_sock, true);
    odx_nx_mock_force_tcp_disconnect(&cli.netx()->tcp_sock);
    (void)srv.poll(odx_threadx_tick_ms(nullptr));
    EXPECT_EQ(srv.stats().tcp_disconnects, 1U);
    EXPECT_EQ(srv.netx()->peer_ip, 0UL);
    EXPECT_EQ(srv.netx()->peer_udp_port, 0U);
    EXPECT_EQ(srv.link().raw()->remote_dgram_ep, 0U);

    /* Second reconnect restores session cleanly once accept resumes. */
    odx_nx_mock_set_tcp_accept_stall(&srv.netx()->tcp_sock, false);
    ASSERT_TRUE(pump_pair(
        srv, cli, [&]() { return srv.is_connected() && cli.is_connected() && (srv.stats().tcp_reconnects >= 2U); }));
    hello_ok.store(false, std::memory_order_release);
    ASSERT_EQ(cli.connect_async(1000U,
                                [&](odx::Status st, const odx::LinkHelloInfo &) {
                                    if (st == odx::Status::Ok) { hello_ok.store(true, std::memory_order_release); }
                                }),
              odx::Status::Ok);
    ASSERT_TRUE(pump_pair(srv, cli, [&]() { return hello_ok.load(std::memory_order_acquire); }));

    srv.deinit();
    cli.deinit();
    env.teardown();
}
