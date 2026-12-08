/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>

#include "ordatrix/odx_endian.h"
#include "ordatrix/odx_socket.hpp"

namespace {

template <typename L, typename T>
concept HasRawParamRef = requires(L &l, T &v) { l.param(uint16_t{1U}, "x", v); };

template <typename L, typename T>
concept HasRawParamRangeRef = requires(L &l, T &v, T lo, T hi) { l.param(uint16_t{1U}, "x", v, lo, hi); };

template <typename L, typename T>
concept HasRawStreamBindRef = requires(L &l, T &v) { l.stream_bind(uint16_t{1U}, "x", v, 10U); };

template <typename L, typename T>
concept HasRawStreamBindRxRef = requires(L &l, T &v) { l.stream_bind_rx(uint16_t{1U}, "x", v); };

template <typename L>
concept HasThreadSafeLocalApi = requires(L &l, std::atomic<int32_t> &ai, std::atomic<float> &af, int32_t &out_i) {
    l.param(uint16_t{1U}, "ai", ai);
    l.param(uint16_t{2U}, "air", ai, int32_t{0}, int32_t{10});
    l.param_val(uint16_t{3U}, "pv", int32_t{5});
    l.local_param_set(uint16_t{3U}, int32_t{6});
    l.local_param_set("pv", int32_t{7});
    l.local_param_get(uint16_t{3U}, out_i);
    l.stream_reg(uint16_t{4U}, "sr", 10U, 1.5f);
    l.template stream_reg_rx<float>(uint16_t{5U}, "srx");
    l.stream_bind(uint16_t{6U}, "sb", af, 10U);
    l.stream_bind_rx(uint16_t{7U}, "sbrx", af);
    l.local_stream_set(uint16_t{4U}, 2.5f);
    l.local_stream_set("sr", 3.5f);
    l.with_lock([]() { return 42; });
};

static_assert(!HasRawParamRef<odx::SocketLink, int32_t>);
static_assert(!HasRawParamRef<odx::SocketLink, float>);
static_assert(!HasRawParamRef<odx::SocketLink, bool>);
static_assert(!HasRawParamRangeRef<odx::SocketLink, int32_t>);
static_assert(!HasRawParamRangeRef<odx::SocketLink, double>);
static_assert(!HasRawStreamBindRef<odx::SocketLink, float>);
static_assert(!HasRawStreamBindRef<odx::SocketLink, uint32_t>);
static_assert(!HasRawStreamBindRxRef<odx::SocketLink, float>);
static_assert(!HasRawStreamBindRxRef<odx::SocketLink, int32_t>);
static_assert(HasThreadSafeLocalApi<odx::SocketLink>);

template <typename Pred> bool wait_until(Pred &&pred, int max_ms = 1000) {
    for (int elapsed = 0; elapsed < max_ms; elapsed += 5) {
        if (pred()) { return true; }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return pred();
}

void verify_udp_delivery(odx::SocketLink &srv, odx::SocketLink &cli, float val) {
    ASSERT_TRUE(wait_until([&]() { return srv.has_udp_peer() && cli.has_udp_peer(); }, 1500));
    ASSERT_EQ(srv.stream(uint16_t{2U}, val), odx::Status::Ok);
    float got = 0.0f;
    ASSERT_TRUE(wait_until(
        [&]() {
            if (cli.stream_last(uint16_t{2U}, got) == odx::Status::Ok) { return std::fabs(got - val) < 1e-3f; }
            (void)srv.stream(uint16_t{2U}, val);
            return false;
        },
        1500));
}

void verify_client_udp_to_srv(odx::SocketLink &cli, odx::SocketLink &srv, uint16_t id, float val) {
    ASSERT_TRUE(wait_until([&]() { return srv.has_udp_peer() && cli.has_udp_peer(); }, 1500));
    ASSERT_EQ(cli.stream(id, val), odx::Status::Ok);
    float got = 0.0f;
    ASSERT_TRUE(wait_until(
        [&]() {
            if (srv.stream_last(id, got) == odx::Status::Ok) { return std::fabs(got - val) < 1e-3f; }
            (void)cli.stream(id, val);
            return false;
        },
        1500));
}

void send_stale_raw_udp_dgram(uint16_t dst_udp_port, uint16_t src_node_id, uint32_t src_boot_id) {
    odx_sock_udp_t raw{};
    if (odx_sock_udp_open(&raw, "127.0.0.1", 0U) != ODX_OK) { return; }
    if (odx_sock_udp_set_peer(&raw, "127.0.0.1", dst_udp_port) == ODX_OK) {
        uint8_t pl[24]{};
        odx_le_write_u16(&pl[0], 12U);
        odx_le_write_u16(&pl[2], 1U);
        odx_le_write_u32(&pl[4], 0U);
        odx_le_write_u32(&pl[8], odx_sock_now_ms());
        odx_le_write_u16(&pl[12], 20U);
        pl[14] = ODX_VAL_F32;
        (void)odx_f32_le_write(&pl[16], 999.0f);
        odx_hdr_t hdr{ODX_FRAME_MAGIC,
                      ODX_PROTO_VERSION,
                      ODX_MSG_TELEMETRY_BATCH,
                      src_node_id,
                      ODX_FLAG_NONE,
                      src_boot_id,
                      77U,
                      odx_sock_now_ms(),
                      ODX_LINK_SCHEMA_STREAM,
                      static_cast<uint16_t>(sizeof(pl))};
        uint8_t frame[128]{};
        uint16_t flen = 0U;
        if (odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &hdr, pl, frame, sizeof(frame), &flen, nullptr) == ODX_OK) {
            (void)odx_sock_udp_send(&raw, frame, flen);
        }
    }
    odx_sock_udp_close(&raw);
}

} // namespace

TEST(SocketLinkAtomic, DualChannelReconnectNoFalsePeerReboot) {
    odx::SocketLinkOptions sopt{};
    sopt.expected_node_id = ODX_NODE_ID_ANY;
    sopt.enable_udp = true;

    std::atomic<int> reboots{0};
    odx::SocketLink srv(1U, 0xA001U, sopt);
    srv.on_peer_reboot([&](uint16_t, uint32_t, uint32_t) { reboots.fetch_add(1); });

    ASSERT_EQ(srv.param_val<int32_t>(1U, "gain", 10, 0, 100, odx::Access::ReadWriteSbo), odx::Status::Ok);
    ASSERT_EQ(srv.stream_reg<float>(2U, "temp", 0U, 21.5f), odx::Status::Ok);
    ASSERT_EQ(srv.stream_reg_rx<float>(20U, "cli_sig"), odx::Status::Ok);
    ASSERT_EQ(srv.listen_and_start("127.0.0.1", 0U, 0U), odx::Status::Ok);
    const uint16_t tcp_p = srv.tcp_port();
    const uint16_t udp_p = srv.udp_port();
    ASSERT_NE(tcp_p, 0U);
    ASSERT_NE(udp_p, 0U);

    odx::SocketLinkOptions copt{};
    copt.expected_node_id = 1U;
    copt.enable_udp = true;

    /* Cycle A: Client 1 (node 2, boot B1) connects, exchanges bidirectional UDP, and closes */
    {
        odx::SocketLink cli1(2U, 0xB001U, copt);
        ASSERT_EQ(cli1.stream_reg_rx<float>(2U, "temp"), odx::Status::Ok);
        ASSERT_EQ(cli1.stream_reg<float>(20U, "cli_sig", 0U, 5.5f), odx::Status::Ok);
        ASSERT_EQ(cli1.connect_and_start("127.0.0.1", tcp_p, 0U, 2000U, true), odx::Status::Ok);
        ASSERT_EQ(cli1.param_set("gain", int32_t{25}), odx::Status::Ok);
        int32_t local_g = 0;
        ASSERT_EQ(srv.local_param_get("gain", local_g), odx::Status::Ok);
        EXPECT_EQ(local_g, 25);
        verify_udp_delivery(srv, cli1, 22.5f);
        verify_client_udp_to_srv(cli1, srv, 20U, 5.5f);
        EXPECT_EQ(cli1.stream(20U, 6.5f), odx::Status::Ok);
        EXPECT_EQ(cli1.close(), odx::Status::Ok);
    }
    ASSERT_TRUE(wait_until([&]() { return !srv.is_tcp_connected(); }, 1500));
    /* Inject stale Client 1 UDP packet while listener waits before Client 2 accept() */
    send_stale_raw_udp_dgram(udp_p, 2U, 0xB001U);
    EXPECT_EQ(reboots.load(), 0);

    /* Cycle B: Client 2 with same node_id=2 and new boot_id=B2 */
    {
        odx::SocketLink cli2(2U, 0xB002U, copt);
        ASSERT_EQ(cli2.stream_reg_rx<float>(2U, "temp"), odx::Status::Ok);
        ASSERT_EQ(cli2.stream_reg<float>(20U, "cli_sig", 0U, 7.5f), odx::Status::Ok);
        ASSERT_EQ(cli2.connect_and_start("127.0.0.1", tcp_p, 0U, 2000U, true), odx::Status::Ok);
        ASSERT_EQ(cli2.param_set("gain", int32_t{50}), odx::Status::Ok);
        verify_udp_delivery(srv, cli2, 23.5f);
        verify_client_udp_to_srv(cli2, srv, 20U, 7.5f);
        EXPECT_EQ(cli2.close(), odx::Status::Ok);
    }
    ASSERT_TRUE(wait_until([&]() { return !srv.is_tcp_connected(); }, 1500));
    send_stale_raw_udp_dgram(udp_p, 2U, 0xB002U);
    EXPECT_EQ(reboots.load(), 0);

    /* Cycle C: Client 3 with different node_id=3 and new boot_id=B3 */
    {
        odx::SocketLink cli3(3U, 0xB003U, copt);
        ASSERT_EQ(cli3.stream_reg_rx<float>(2U, "temp"), odx::Status::Ok);
        ASSERT_EQ(cli3.stream_reg<float>(20U, "cli_sig", 0U, 8.5f), odx::Status::Ok);
        ASSERT_EQ(cli3.connect_and_start("127.0.0.1", tcp_p, 0U, 2000U, true), odx::Status::Ok);
        int32_t got_g = 0;
        ASSERT_EQ(cli3.param_get("gain", got_g), odx::Status::Ok);
        EXPECT_EQ(got_g, 50);
        verify_udp_delivery(srv, cli3, 24.5f);
        verify_client_udp_to_srv(cli3, srv, 20U, 8.5f);
        EXPECT_EQ(cli3.close(), odx::Status::Ok);
    }
    EXPECT_EQ(reboots.load(), 0);
    EXPECT_EQ(srv.close(), odx::Status::Ok);
}

TEST(SocketLinkAtomic, ThreadSafeLocalApiAndAtomicStress) {
    std::atomic<int32_t> a_param{10};
    std::atomic<float> a_tx{1.0f};
    std::atomic<float> a_rx{0.0f};

    odx::SocketLinkOptions sopt{};
    sopt.expected_node_id = 2U;
    sopt.enable_udp = false;

    odx::SocketLink srv(1U, 0xC001U, sopt);
    std::atomic<float> bad_nan{std::numeric_limits<float>::quiet_NaN()};
    std::atomic<int32_t> bad_rng{999};
    EXPECT_EQ(srv.param(10U, "bn", bad_nan, 0.0f, 10.0f), odx::Status::NotFinite);
    EXPECT_EQ(srv.stream_bind(11U, "bs", bad_nan, 10U), odx::Status::NotFinite);
    EXPECT_EQ(srv.param(12U, "br", bad_rng, int32_t{0}, int32_t{10}), odx::Status::OutOfRange);

    std::atomic<float> a_lim_f{25.0f};
    ASSERT_EQ(srv.param(6U, "af_lim", a_lim_f, 0.0f, 50.0f), odx::Status::Ok);
    ASSERT_EQ(srv.param(1U, "ap", a_param, int32_t{0}, int32_t{1000}), odx::Status::Ok);
    ASSERT_EQ(srv.param_val<float>(2U, "fp", 2.0f, 0.0f, 100.0f), odx::Status::Ok);
    ASSERT_EQ(srv.stream_bind(3U, "atx", a_tx, 10U), odx::Status::Ok);
    ASSERT_EQ(srv.stream_reg<float>(4U, "stx", 10U, 3.0f), odx::Status::Ok);
    ASSERT_EQ(srv.stream_reg_rx<float>(5U, "srv_rx"), odx::Status::Ok);

    /* Validate local setters/limits/non-finite/with_lock */
    EXPECT_EQ(srv.local_param_set<float>("fp", std::numeric_limits<float>::quiet_NaN()), odx::Status::NotFinite);
    EXPECT_EQ(srv.local_param_set<float>("fp", 150.0f), odx::Status::OutOfRange);
    EXPECT_EQ(srv.local_param_set<int32_t>("ap", 42), odx::Status::Ok);
    EXPECT_EQ(a_param.load(), 42);
    EXPECT_EQ(srv.local_stream_set(4U, 4.5f), odx::Status::Ok);
    EXPECT_EQ(srv.local_stream_set("stx", std::numeric_limits<float>::infinity()), odx::Status::NotFinite);
    const int locked_sum = srv.with_lock([&]() {
        int32_t v = 0;
        (void)srv.local_param_get("ap", v);
        return v + 8;
    });
    EXPECT_EQ(locked_sum, 50);

    ASSERT_EQ(srv.listen_and_start("127.0.0.1", 0U, 0U), odx::Status::Ok);

    odx::SocketLinkOptions copt{};
    copt.expected_node_id = 1U;
    copt.enable_udp = false;
    odx::SocketLink cli(2U, 0xC002U, copt);
    ASSERT_EQ(cli.stream_bind_rx<float>(3U, "atx", a_rx), odx::Status::Ok);
    ASSERT_EQ(cli.stream_reg_rx<float>(4U, "stx"), odx::Status::Ok);
    ASSERT_EQ(cli.stream_reg<float>(5U, "cli_tx", 10U, 0.0f), odx::Status::Ok);
    ASSERT_EQ(cli.connect_and_start("127.0.0.1", srv.tcp_port(), 0U, 2000U, true), odx::Status::Ok);

    std::atomic<bool> failed{false};
    std::thread srv_writer([&]() {
        for (int i = 1; i <= 150; ++i) {
            if (srv.local_param_set(1U, i) != odx::Status::Ok) { failed.store(true); }
            a_tx.store(static_cast<float>(i) * 0.5f, std::memory_order_relaxed);
            if (srv.local_stream_set("stx", static_cast<float>(i)) != odx::Status::Ok) { failed.store(true); }
            int32_t tmp = 0;
            if (srv.local_param_get(1U, tmp) != odx::Status::Ok) { failed.store(true); }
        }
    });

    std::thread cli_worker([&]() {
        for (int i = 1; i <= 50; ++i) {
            int32_t v = 0;
            if (cli.param_get("ap", v, 1000U) != odx::Status::Ok) { failed.store(true); }
            if (cli.local_stream_set(5U, static_cast<float>(i)) != odx::Status::Ok) { failed.store(true); }
            float rxv = 0.0f;
            (void)cli.stream_last("stx", rxv);
            (void)a_rx.load(std::memory_order_relaxed);
        }
    });

    srv_writer.join();
    cli_worker.join();
    EXPECT_FALSE(failed.load());

    ASSERT_EQ(cli.param_set("ap", int32_t{777}), odx::Status::Ok);
    EXPECT_EQ(a_param.load(), 777);

    /* Invalid out-of-range / NaN writes to bound atomics must NOT overwrite last valid storage */
    float got_f = 0.0f;
    ASSERT_EQ(cli.param_get("af_lim", got_f), odx::Status::Ok);
    EXPECT_FLOAT_EQ(got_f, 25.0f);
    a_lim_f.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_relaxed);
    ASSERT_EQ(cli.param_get("af_lim", got_f), odx::Status::Ok);
    EXPECT_FLOAT_EQ(got_f, 25.0f);
    a_lim_f.store(999.0f, std::memory_order_relaxed);
    ASSERT_EQ(cli.param_get("af_lim", got_f), odx::Status::Ok);
    EXPECT_FLOAT_EQ(got_f, 25.0f);
    a_param.store(5000, std::memory_order_relaxed);
    int32_t got_i = 0;
    ASSERT_EQ(cli.param_get("ap", got_i), odx::Status::Ok);
    EXPECT_EQ(got_i, 777);

    EXPECT_EQ(cli.close(), odx::Status::Ok);
    EXPECT_EQ(srv.close(), odx::Status::Ok);
}

TEST(SocketLinkAtomic, SelfDestroyInWorkerCallbackAndManualPollStopAndPreConnectDstId) {
    /* 1. Worker callback destroying unique_ptr<SocketLink> must not UAF */
    odx::SocketLink node(1U);
    ASSERT_EQ(node.stream_reg<float>(1U, "s", 5U, 3.5F), odx::Status::Ok);
    ASSERT_EQ(node.listen_and_start("127.0.0.1", 0U), odx::Status::Ok);

    std::atomic<bool> destroyed{false};
    std::unique_ptr<odx::SocketLink> cli = std::make_unique<odx::SocketLink>(2U);
    cli->on_stream<float>("s", [&](float) {
        cli.reset();
        destroyed.store(true, std::memory_order_release);
    });
    ASSERT_EQ(cli->connect_and_start("127.0.0.1", node.tcp_port()), odx::Status::Ok);
    ASSERT_TRUE(wait_until([&]() { return destroyed.load(std::memory_order_acquire); }, 1500));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_EQ(cli, nullptr);
    node.stop();

    /* 2. Manual poll() calling stop() from on_param_write must close FDs deterministically */
    odx::SocketLink manual_node(1U);
    ASSERT_EQ(manual_node.param_val<int32_t>(1U, "p", 0, 0, 100, odx::Access::ReadWrite), odx::Status::Ok);
    std::atomic<bool> pw_called{false};
    manual_node.on_param_write([&](uint16_t, const odx_link_val_t &) {
        manual_node.stop();
        pw_called.store(true, std::memory_order_release);
        return odx::Status::Ok;
    });
    ASSERT_EQ(manual_node.listen("127.0.0.1", 0U), odx::Status::Ok);
    const uint16_t m_tcp = manual_node.tcp_port();
    ASSERT_NE(m_tcp, 0U);
    std::thread manual_poller([&]() {
        const auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
        while (!pw_called.load(std::memory_order_acquire) && (std::chrono::steady_clock::now() < dl)) {
            (void)manual_node.poll(5U);
        }
    });
    odx::SocketLink m_cli(2U);
    ASSERT_EQ(m_cli.connect_and_start("127.0.0.1", m_tcp), odx::Status::Ok);
    (void)m_cli.param_set("p", int32_t{7});
    manual_poller.join();
    EXPECT_TRUE(pw_called.load(std::memory_order_acquire));
    EXPECT_FALSE(manual_node.is_tcp_connected());
    EXPECT_EQ(manual_node.tcp_port(), 0U);
    EXPECT_EQ(manual_node.udp_port(), 0U);
    m_cli.stop();

    /* 3. Pre-connect set_dst_node_id survives connect/accept and carries ODX_FLAG_ADDRESSED */
    odx::SocketLink addr_srv(1U);
    ASSERT_EQ(addr_srv.param_val<int32_t>(1U, "p", 0, 0, 1000), odx::Status::Ok);
    ASSERT_EQ(addr_srv.stream_reg_rx<float>(3U, "up"), odx::Status::Ok);
    ASSERT_EQ(addr_srv.listen_and_start("127.0.0.1", 0U), odx::Status::Ok);

    odx::SocketLink addr_cli(2U);
    addr_cli.set_dst_node_id(1U);
    ASSERT_EQ(addr_cli.stream_reg<float>(3U, "up", 0U, 0.0F), odx::Status::Ok);
    ASSERT_EQ(addr_cli.connect_and_start("127.0.0.1", addr_srv.tcp_port()), odx::Status::Ok);
    EXPECT_EQ(addr_cli.dst_node_id(), 1U);
    EXPECT_EQ(addr_cli.param_set("p", int32_t{42}), odx::Status::Ok);
    int32_t pv = 0;
    EXPECT_EQ(addr_srv.local_param_get("p", pv), odx::Status::Ok);
    EXPECT_EQ(pv, 42);
    EXPECT_EQ(addr_cli.stream(3U, 8.25F), odx::Status::Ok);
    float rx_v = 0.0F;
    ASSERT_TRUE(
        wait_until([&]() { return (addr_srv.stream_last(3U, rx_v) == odx::Status::Ok) && (rx_v > 8.0F); }, 1000));
    addr_cli.set_dst_node_id(99U);
    EXPECT_EQ(addr_cli.stream(3U, 19.5F), odx::Status::Ok);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    EXPECT_EQ(addr_srv.stream_last(3U, rx_v), odx::Status::Ok);
    EXPECT_NEAR(rx_v, 8.25F, 1e-4F);
    addr_cli.select_peer(1U);
    EXPECT_EQ(addr_cli.stream(3U, 21.75F), odx::Status::Ok);
    ASSERT_TRUE(
        wait_until([&]() { return (addr_srv.stream_last(3U, rx_v) == odx::Status::Ok) && (rx_v > 21.0F); }, 1000));
    addr_cli.stop();
    addr_srv.stop();
}
