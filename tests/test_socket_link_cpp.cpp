/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include "ordatrix/odx_socket.hpp"

#include <atomic>
#include <chrono>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

TEST(SocketLinkCpp, PeerIpAndValidationGuards) {
    EXPECT_STREQ(odx_sock_tcp_peer_ip(nullptr), "");
    odx_sock_tcp_t empty_sock{};
    empty_sock.fd = -1;
    EXPECT_STREQ(odx_sock_tcp_peer_ip(&empty_sock), "");

    odx::SocketLink bad_node(ODX_NODE_ID_ANY);
    EXPECT_EQ(bad_node.listen("127.0.0.1"), odx::Status::BadNodeId);
    EXPECT_EQ(bad_node.connect("127.0.0.1", 1234U), odx::Status::BadNodeId);

    odx::SocketLink node(1U);
    EXPECT_EQ(node.listen(nullptr), odx::Status::InvalidArg);
    EXPECT_EQ(node.connect(nullptr, 1234U), odx::Status::InvalidArg);
    EXPECT_EQ(node.connect("127.0.0.1", 0U), odx::Status::InvalidArg);
    EXPECT_EQ(node.stream<float>(1U, 1.0F), odx::Status::Io);
    EXPECT_EQ(node.stream_flush(), odx::Status::Io);
    EXPECT_EQ(node.log(odx::LogLevel::Info, "offline"), odx::Status::Io);
    EXPECT_EQ(node.poll(0U), odx::Status::Io);

    std::string long_name(ODX_LINK_NAME_MAX, 'k');
    std::string long_remote_name(ODX_LINK_REMOTE_NAME_MAX, 'r');
    std::atomic<float> fvar{0.0F};
    EXPECT_EQ(node.param<float>(1U, long_name, fvar), odx::Status::InvalidArg);
    EXPECT_EQ(node.stream_bind<float>(1U, long_name, fvar, 10U), odx::Status::InvalidArg);
    EXPECT_EQ(node.stream_bind_rx<float>(1U, long_remote_name, fvar), odx::Status::InvalidArg);
    EXPECT_EQ(node.stream_bind_rx<float>(2U, std::string(48U, 's'), fvar), odx::Status::Ok);
    EXPECT_EQ(node.cmd(1U, long_name, [](int64_t) { return odx::Status::Ok; }), odx::Status::InvalidArg);
    EXPECT_EQ(node.log(odx::LogLevel::Info, std::string(ODX_LINK_LOG_MAX_TEXT + 1U, 'x')), odx::Status::MtuExceeded);
}

TEST(SocketLinkCpp, ManualPollEndToEndDiscoveryAutoSboAndStreams) {
    odx::SocketLink node(1U);
    std::atomic<float> kp{1.5F};
    std::atomic<uint32_t> limit{100U};
    std::atomic<int32_t> ro_mode{7};
    std::atomic<float> bound_curr{4.25F};

    ASSERT_EQ(node.param<float>(1U, "kp", kp, 0.0F, 10.0F, odx::Access::ReadWriteSbo), odx::Status::Ok);
    ASSERT_EQ(node.param<uint32_t>(2U, "limit", limit, 10U, 500U, odx::Access::ReadWrite), odx::Status::Ok);
    ASSERT_EQ(node.param<int32_t>(3U, "ro_mode", ro_mode, odx::Access::ReadOnly), odx::Status::Ok);
    ASSERT_EQ(node.stream_bind<float>(10U, "curr", bound_curr, 25U), odx::Status::Ok);

    std::atomic<int64_t> cal_arg{0};
    ASSERT_EQ(node.cmd(
                  20U, "calibrate",
                  [&](int64_t a) {
                      cal_arg.store(a, std::memory_order_release);
                      return (a < 0) ? odx::Status::Rejected : odx::Status::Ok;
                  },
                  odx::Access::ReadWriteSbo),
              odx::Status::Ok);

    /* Grow catalog beyond initial 128-entry vector capacity (135 total items) */
    for (uint16_t i = 0U; i < 131U; ++i) {
        std::string nm = "item_" + std::to_string(i);
        ASSERT_EQ(node.param<int32_t>(static_cast<uint16_t>(100U + i), nm, odx::Access::ReadOnly), odx::Status::Ok);
    }

    node.on_param_write([](uint16_t id, const odx_link_val_t &v) {
        if ((id == 2U) && (v.v.u32 == 333U)) { return odx::Status::Rejected; }
        return odx::Status::Ok;
    });

    ASSERT_EQ(node.listen("127.0.0.1", 0U), odx::Status::Ok);
    const uint16_t tcp_port = node.tcp_port();
    ASSERT_NE(tcp_port, 0U);
    ASSERT_NE(node.udp_port(), 0U);

    std::atomic<bool> stop_node{false};
    std::thread node_loop([&]() {
        while (!stop_node.load(std::memory_order_acquire)) {
            (void)node.poll(2U);
        }
    });

    struct Guard {
        std::atomic<bool> &s;
        std::thread &t;
        odx::SocketLink &n;
        ~Guard() {
            s.store(true, std::memory_order_release);
            if (t.joinable()) { t.join(); }
            n.stop();
        }
    } guard{stop_node, node_loop, node};

    odx::SocketLink host(2U);
    std::atomic<float> rx_curr{0.0F};
    ASSERT_EQ(host.stream_bind_rx<float>(10U, "rx_curr", rx_curr), odx::Status::Ok);

    std::atomic<uint32_t> log_count{0U};
    std::string last_log{};
    host.on_log([&](odx::LogLevel lvl, uint32_t, std::string_view msg) {
        if (lvl == odx::LogLevel::Warn) {
            last_log.assign(msg);
            log_count.fetch_add(1U, std::memory_order_release);
        }
    });

    ASSERT_EQ(host.connect("127.0.0.1", tcp_port, 0U, 2000U, true), odx::Status::Ok);
    EXPECT_TRUE(host.is_tcp_connected());
    EXPECT_TRUE(host.has_udp_peer());
    EXPECT_EQ(host.peer_ip(), "127.0.0.1");
    EXPECT_EQ(node.peer_ip(), "127.0.0.1");

    const auto catalog = host.remote_catalog();
    EXPECT_EQ(catalog.size(), 136U);
    EXPECT_EQ(host.remote_hello().node_id, 1U);
    auto found = host.find_remote("kp");
    ASSERT_TRUE(found.has_value());
    EXPECT_TRUE(found->is_sbo());
    EXPECT_TRUE(found->is_readable());
    EXPECT_TRUE(found->is_writable());
    EXPECT_FALSE(host.find_remote("does_not_exist").has_value());
    EXPECT_TRUE(host.find_remote(20U, odx::LinkKind::Cmd).has_value());
    EXPECT_FALSE(host.find_remote(999U, odx::LinkKind::Cmd).has_value());

    /* Name-based set with automatic double->float conversion & automatic SBO */
    EXPECT_EQ(host.param_set("kp", 2.75), odx::Status::Ok);
    double got_kp = 0.0;
    EXPECT_EQ(host.param_get("kp", got_kp), odx::Status::Ok);
    EXPECT_NEAR(got_kp, 2.75, 0.001);

    /* Explicit SBO bypass rejected, custom validator rejected, out-of-range rejected, missing */
    EXPECT_EQ(host.param_set("kp", 3.0, 1000U, false), odx::Status::SboNotArmed);
    EXPECT_EQ(host.param_set("limit", 333U), odx::Status::Rejected);
    EXPECT_EQ(host.param_set("limit", 999U), odx::Status::OutOfRange);
    EXPECT_EQ(host.param_set("ro_mode", 12), odx::Status::ReadOnly);
    EXPECT_EQ(host.param_set("unknown_x", 1), odx::Status::SchemaUnknown);
    EXPECT_EQ(host.param_get("unknown_x", got_kp), odx::Status::SchemaUnknown);

    EXPECT_EQ(host.cmd("calibrate", 42), odx::Status::Ok);
    EXPECT_EQ(cal_arg.load(std::memory_order_acquire), 42);
    EXPECT_EQ(host.cmd("calibrate", -5), odx::Status::Rejected);
    EXPECT_EQ(host.cmd("no_cmd"), odx::Status::SchemaUnknown);

    /* Wait up to 500ms for periodic bound stream & explicit log over UDP */
    ASSERT_EQ(node.log(odx::LogLevel::Warn, "Thermal warning"), odx::Status::Ok);
    for (int i = 0; (i < 100) && (log_count.load(std::memory_order_acquire) == 0U); ++i) {
        (void)host.poll(5U);
    }
    EXPECT_GE(log_count.load(std::memory_order_acquire), 1U);
    EXPECT_EQ(last_log, "Thermal warning");

    double curr_d = 0.0;
    for (int i = 0; (i < 100) && (host.stream_last<double>(10U, curr_d) != odx::Status::Ok); ++i) {
        (void)host.poll(5U);
    }
    EXPECT_EQ(host.stream_last<double>(10U, curr_d), odx::Status::Ok);
    EXPECT_NEAR(curr_d, 4.25, 0.01);
    EXPECT_NEAR(rx_curr.load(std::memory_order_acquire), 4.25F, 0.01F);

    host.stop();
}

TEST(SocketLinkCpp, ThreadedStartStopReconnectAndCallbackSafeAccess) {
    odx::SocketLink node(10U);
    std::atomic<float> kp{1.0F};
    ASSERT_EQ(node.param<float>(1U, "kp", kp, 0.0F, 50.0F, odx::Access::ReadWriteSbo), odx::Status::Ok);
    std::atomic<int32_t> seq_echo{0};
    ASSERT_EQ(node.cmd(20U, "bump",
                       [&](int64_t a) {
                           seq_echo.store(static_cast<int32_t>(a), std::memory_order_release);
                           return odx::Status::Ok;
                       }),
              odx::Status::Ok);
    ASSERT_EQ(node.listen_and_start("127.0.0.1", 0U), odx::Status::Ok);
    const uint16_t port = node.tcp_port();
    ASSERT_NE(port, 0U);

    {
        odx::SocketLink host1(20U);
        std::atomic<uint32_t> stream_cnt{0U};
        std::atomic<float> last_seen{0.0F};
        host1.on_stream([&](uint16_t id, uint32_t, const odx_link_val_t &) {
            float v = 0.0F;
            /* Calling SocketLink methods inside on_stream MUST NOT deadlock */
            if (host1.stream_last<float>(id, v) == odx::Status::Ok) { last_seen.store(v, std::memory_order_release); }
            stream_cnt.fetch_add(1U, std::memory_order_release);
        });

        ASSERT_EQ(host1.connect_and_start("127.0.0.1", port), odx::Status::Ok);
        EXPECT_EQ(host1.param_set("kp", 6.5F), odx::Status::Ok);
        EXPECT_EQ(host1.cmd("bump", 123), odx::Status::Ok);
        EXPECT_EQ(seq_echo.load(std::memory_order_acquire), 123);

        ASSERT_EQ(node.stream<float>(20U, 88.5F), odx::Status::Ok);
        auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
        while ((stream_cnt.load(std::memory_order_acquire) == 0U) && (std::chrono::steady_clock::now() < dl)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        EXPECT_GE(stream_cnt.load(std::memory_order_acquire), 1U);
        EXPECT_NEAR(last_seen.load(std::memory_order_acquire), 88.5F, 0.01F);
        EXPECT_EQ(host1.udp_packets_lost(), 0U);
    }

    /* Wait briefly for server to notice EOF and accept second client */
    auto rdl = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
    while (node.is_tcp_connected() && (std::chrono::steady_clock::now() < rdl)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    odx::SocketLink host2(21U);
    ASSERT_EQ(host2.connect_and_start("127.0.0.1", port), odx::Status::Ok);
    float kp2 = 0.0F;
    float local_kp = 0.0F;
    EXPECT_EQ(host2.param_get("kp", kp2), odx::Status::Ok);
    EXPECT_NEAR(kp2, 6.5F, 0.01F);
    EXPECT_EQ(host2.param_set("kp", 9.25F), odx::Status::Ok);
    EXPECT_EQ(node.local_param_get("kp", local_kp), odx::Status::Ok);
    EXPECT_NEAR(local_kp, 9.25F, 0.01F);

    host2.stop();
    node.stop();
    EXPECT_NEAR(kp.load(std::memory_order_acquire), 9.25F, 0.01F);
}

TEST(SocketLinkCpp, NegotiatesReducedDgramMtuOnHandshake) {
    odx::SocketLinkOptions s_opts{};
    s_opts.max_frame_size = 128U;
    s_opts.enable_udp = true;
    odx::SocketLink srv(1U, 0U, s_opts);

    std::mutex lmtx;
    std::string rx_log;
    srv.on_log([&](odx::LogLevel, uint32_t, std::string_view text) {
        std::lock_guard<std::mutex> lk(lmtx);
        rx_log = std::string(text);
    });
    ASSERT_EQ(srv.listen_and_start("127.0.0.1", 0U), odx::Status::Ok);
    const uint16_t port = srv.tcp_port();

    odx::SocketLinkOptions c_opts{};
    c_opts.max_frame_size = 1024U;
    c_opts.enable_udp = true;
    odx::SocketLink cli(2U, 0U, c_opts);
    ASSERT_EQ(cli.connect_and_start("127.0.0.1", port), odx::Status::Ok);

    const std::string payload(200U, 'm');
    ASSERT_EQ(cli.log(odx::LogLevel::Info, payload), odx::Status::Ok);
    auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
    bool got = false;
    while (std::chrono::steady_clock::now() < dl) {
        {
            std::lock_guard<std::mutex> lk(lmtx);
            if (rx_log == payload) {
                got = true;
                break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_TRUE(got);

    cli.stop();
    srv.stop();
}

static void run_asymmetric_crc_pair(odx::CrcProfile srv_prof, bool srv_hd6, odx::CrcProfile cli_prof, bool cli_hd6) {
    odx::SocketLinkOptions s_opts{};
    s_opts.enable_udp = true;
    s_opts.crc_profile = srv_prof;
    s_opts.strict_hd6 = srv_hd6;
    odx::SocketLink srv(1U, 0U, s_opts);

    std::atomic<float> srv_gain{2.5F};
    std::atomic<float> srv_val{42.25F};
    std::mutex lmtx;
    std::string rx_log;
    ASSERT_EQ(srv.param<float>(1U, "gain", srv_gain, 0.0F, 50.0F, odx::Access::ReadWrite), odx::Status::Ok);
    ASSERT_EQ(srv.stream_bind<float>(10U, "val", srv_val, 20U), odx::Status::Ok);
    srv.on_log([&](odx::LogLevel, uint32_t, std::string_view text) {
        std::lock_guard<std::mutex> lk(lmtx);
        rx_log = std::string(text);
    });
    ASSERT_EQ(srv.listen_and_start("127.0.0.1", 0U), odx::Status::Ok);
    const uint16_t port = srv.tcp_port();

    odx::SocketLinkOptions c_opts{};
    c_opts.enable_udp = true;
    c_opts.crc_profile = cli_prof;
    c_opts.strict_hd6 = cli_hd6;
    odx::SocketLink cli(2U, 0U, c_opts);

    std::atomic<uint32_t> stream_cnt{0U};
    std::atomic<float> last_stream{0.0F};
    cli.on_stream([&](uint16_t id, uint32_t, const odx_link_val_t &) {
        float v = 0.0F;
        if ((id == 10U) && (cli.stream_last<float>(id, v) == odx::Status::Ok)) {
            last_stream.store(v, std::memory_order_release);
            stream_cnt.fetch_add(1U, std::memory_order_release);
        }
    });
    ASSERT_EQ(cli.connect_and_start("127.0.0.1", port), odx::Status::Ok);

    float got_gain = 0.0F;
    EXPECT_EQ(cli.param_get("gain", got_gain), odx::Status::Ok);
    EXPECT_NEAR(got_gain, 2.5F, 0.01F);
    EXPECT_EQ(cli.param_set("gain", 7.75F), odx::Status::Ok);
    EXPECT_NEAR(srv_gain.load(std::memory_order_acquire), 7.75F, 0.01F);

    ASSERT_EQ(cli.log(odx::LogLevel::Info, "asym-crc-ok"), odx::Status::Ok);
    auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
    bool got_log = false;
    while (std::chrono::steady_clock::now() < dl) {
        {
            std::lock_guard<std::mutex> lk(lmtx);
            if (rx_log == "asym-crc-ok") { got_log = true; }
        }
        if (got_log && (stream_cnt.load(std::memory_order_acquire) >= 1U)) { break; }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_TRUE(got_log);
    EXPECT_GE(stream_cnt.load(std::memory_order_acquire), 1U);
    EXPECT_NEAR(last_stream.load(std::memory_order_acquire), 42.25F, 0.01F);

    cli.stop();
    srv.stop();
}

TEST(SocketLinkCpp, AsymmetricCrc8ClientCrc32K6Server) {
    run_asymmetric_crc_pair(odx::CrcProfile::Crc32K6, true, odx::CrcProfile::Crc8Fast, false);
}

TEST(SocketLinkCpp, AsymmetricCrc32K6ClientCrc8Server) {
    run_asymmetric_crc_pair(odx::CrcProfile::Crc8Fast, false, odx::CrcProfile::Crc32K6, true);
}

TEST(SocketLinkCpp, ZeroRttCatalogCacheAndUnits) {
    odx::SocketLink srv(1U);
    std::atomic<float> vbus{48.5F};
    std::atomic<float> ibus{2.25F};
    ASSERT_EQ(srv.param<float>(1U, "vbus", vbus, 0.0F, 100.0F, odx::Access::ReadWrite), odx::Status::Ok);
    ASSERT_EQ(srv.param<float>(2U, "ibus", ibus, 0.0F, 50.0F, odx::Access::ReadWrite), odx::Status::Ok);
    ASSERT_EQ(srv.set_unit(1U, odx::Unit::Volt, odx::SiPrefix::Milli), odx::Status::Ok);
    ASSERT_EQ(srv.set_unit(2U, odx::Unit::Ampere), odx::Status::Ok);
    ASSERT_EQ(srv.cmd(10U, "ping", [](int64_t) { return odx::Status::Ok; }), odx::Status::Ok);
    const uint64_t h1 = srv.catalog_hash();
    EXPECT_NE(h1, 0ULL);

    ASSERT_EQ(srv.listen_and_start("127.0.0.1", 0U), odx::Status::Ok);
    const uint16_t port = srv.tcp_port();
    ASSERT_NE(port, 0U);

    odx::SocketLink cli(2U);
    ASSERT_EQ(cli.connect_and_start("127.0.0.1", port), odx::Status::Ok);
    EXPECT_EQ(cli.catalog_cache_hits(), 0U);
    EXPECT_EQ(cli.remote_hello().catalog_hash, h1);
    const uint64_t tx_cold = cli.session_stats().frames_tx_ok;
    EXPECT_GE(tx_cold, 3U);

    auto ev = cli.find_remote("vbus");
    ASSERT_TRUE(ev.has_value());
    EXPECT_EQ(ev->unit_code, static_cast<uint16_t>(odx::Unit::Volt));
    EXPECT_EQ(ev->si_prefix, static_cast<int8_t>(odx::SiPrefix::Milli));
    EXPECT_EQ(ev->unit_symbol(), "V");
    EXPECT_EQ(ev->si_prefix_symbol(), "m");
    auto ei = cli.find_remote("ibus");
    ASSERT_TRUE(ei.has_value());
    EXPECT_EQ(ei->unit_code, static_cast<uint16_t>(odx::Unit::Ampere));
    EXPECT_EQ(ei->si_prefix, 0);

    float got = 0.0F;
    EXPECT_EQ(cli.param_get("vbus", got), odx::Status::Ok);
    EXPECT_NEAR(got, 48.5F, 0.01F);
    cli.stop();

    /* Reconnect #2 with unchanged catalog hash: 0-RTT cache hit skips BROWSE */
    vbus.store(12.25F, std::memory_order_release);
    ASSERT_EQ(cli.connect_and_start("127.0.0.1", port), odx::Status::Ok);
    EXPECT_EQ(cli.catalog_cache_hits(), 1U);
    EXPECT_LT(cli.session_stats().frames_tx_ok, tx_cold);
    EXPECT_EQ(cli.param_get("vbus", got), odx::Status::Ok);
    EXPECT_NEAR(got, 12.25F, 0.01F);
    EXPECT_EQ(cli.param_set("ibus", 3.5F), odx::Status::Ok);
    EXPECT_NEAR(ibus.load(std::memory_order_acquire), 3.5F, 0.01F);
    EXPECT_EQ(cli.cmd(10U, 1), odx::Status::Ok);
    cli.stop();

    /* Reconnect #3 after unit mutation on server: hash mismatch triggers fresh BROWSE */
    ASSERT_EQ(srv.set_unit(2U, odx::Unit::Watt, odx::SiPrefix::Kilo), odx::Status::Ok);
    const uint64_t h2 = srv.catalog_hash();
    EXPECT_NE(h2, h1);
    ASSERT_EQ(cli.connect_and_start("127.0.0.1", port), odx::Status::Ok);
    EXPECT_EQ(cli.catalog_cache_hits(), 1U);
    EXPECT_EQ(cli.remote_hello().catalog_hash, h2);
    auto ei2 = cli.find_remote("ibus");
    ASSERT_TRUE(ei2.has_value());
    EXPECT_EQ(ei2->unit_code, static_cast<uint16_t>(odx::Unit::Watt));
    EXPECT_EQ(ei2->si_prefix, static_cast<int8_t>(odx::SiPrefix::Kilo));
    EXPECT_EQ(ei2->unit_symbol(), "W");
    EXPECT_EQ(ei2->si_prefix_symbol(), "k");

    cli.stop();
    cli.clear_catalog_cache();
    EXPECT_TRUE(cli.remote_catalog().empty());
    ASSERT_EQ(cli.connect_and_start("127.0.0.1", port), odx::Status::Ok);
    EXPECT_GE(cli.session_stats().frames_tx_ok, tx_cold);

    cli.stop();
    srv.stop();

    ASSERT_FALSE(cli.remote_catalog().empty());
    EXPECT_NE(cli.connect("127.0.0.1", port, 0U, 200U, true), odx::Status::Ok);
    EXPECT_TRUE(cli.remote_catalog().empty());
}

TEST(SocketLinkCpp, Max4096MtuDualSocketLinkAnd3000ByteUdpDatagram) {
    odx::SocketLinkOptions opts{};
    opts.enable_udp = true;
    opts.max_frame_size = ODX_MAX_FRAME_SIZE;
    opts.crc_profile = odx::CrcProfile::Crc32K6;
    opts.strict_hd6 = true;
    odx::SocketLink srv(1U, 0U, opts);
    for (uint16_t i = 0U; i < 45U; ++i) {
        ASSERT_EQ(srv.param_val<float>(static_cast<uint16_t>(1U + i), "p_" + std::to_string(i), static_cast<float>(i),
                                       0.0F, 100.0F, odx::Access::ReadWrite),
                  odx::Status::Ok);
    }
    ASSERT_EQ(srv.listen_and_start("127.0.0.1", 0U), odx::Status::Ok);

    odx::SocketLink cli(2U, 0U, opts);
    ASSERT_EQ(cli.connect_and_start("127.0.0.1", srv.tcp_port()), odx::Status::Ok);
    EXPECT_EQ(cli.remote_hello().peer_dgram_max_frame, ODX_MAX_FRAME_SIZE);
    EXPECT_EQ(cli.remote_hello().peer_pipe_max_frame, ODX_MAX_FRAME_SIZE);
    EXPECT_EQ(cli.remote_catalog().size(), 45U);
    float v = 0.0F;
    EXPECT_EQ(cli.param_set("p_44", 77.5F), odx::Status::Ok);
    EXPECT_EQ(cli.param_get("p_44", v), odx::Status::Ok);
    EXPECT_NEAR(v, 77.5F, 0.01F);
    cli.stop();
    srv.stop();

    struct RxHandler {
        uint16_t got_sz{0U};
        uint8_t first{0U};
        uint8_t last{0U};
        void on_telemetry(const odx_hdr_t &, std::span<const uint8_t> rec) {
            got_sz = static_cast<uint16_t>(rec.size());
            if (!rec.empty()) {
                first = rec.front();
                last = rec.back();
            }
        }
    } rh;
    odx::SocketPeer<> p_tx(10U, 0xA001U), p_rx(11U, 0xA002U);
    ASSERT_EQ(p_tx.open_udp(rh, "127.0.0.1", 0U), odx::Status::Ok);
    ASSERT_EQ(p_rx.open_udp(rh, "127.0.0.1", 0U), odx::Status::Ok);
    ASSERT_EQ(odx_dgram_tx_configure_mtu(p_tx.udp_tx().raw(), ODX_MAX_FRAME_SIZE, ODX_CRC32_K6, true), ODX_OK);
    ASSERT_EQ(odx_dgram_rx_configure_mtu(p_rx.udp_rx().raw(), ODX_MAX_FRAME_SIZE, ODX_CRC32_K6, true), ODX_OK);
    ASSERT_EQ(p_tx.set_udp_peer("127.0.0.1", p_rx.udp_local_port()), odx::Status::Ok);
    std::vector<uint8_t> big(3000U, 0x5AU);
    big.front() = 0x11U;
    big.back() = 0x99U;
    ASSERT_EQ(p_tx.udp_tx().push(1U, 100U, big), odx::Status::Ok);
    ASSERT_EQ(p_tx.udp_tx().flush(), odx::Status::Ok);
    for (int i = 0; (i < 5) && (rh.got_sz == 0U); ++i) {
        ASSERT_EQ(p_rx.poll(50U), odx::Status::Ok);
    }
    EXPECT_EQ(rh.got_sz, 3000U);
    EXPECT_EQ(rh.first, 0x11U);
    EXPECT_EQ(rh.last, 0x99U);
}

} /* namespace */
