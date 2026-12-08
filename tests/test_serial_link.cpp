/* SPDX-License-Identifier: Apache-2.0 */
#ifdef ODX_TEST_WITH_SOCKET_HEADER
#include "ordatrix/odx_socket.hpp"
#endif
#include "ordatrix/odx_serial.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

TEST(SerialLinkCpp, GuardsDualHeaderCompatibilityAndManualPoll) {
#ifdef ODX_TEST_WITH_SOCKET_HEADER
    odx::SocketLink sock_probe(1U, 10U);
    EXPECT_EQ(sock_probe.node_id(), 1U);
#endif

    odx::SerialLink bad_node(ODX_NODE_ID_ANY);
    EXPECT_EQ(bad_node.open("COM254", 115200U), odx::Status::BadNodeId);

    odx::SerialLink node(1U, 0x1001U);
    EXPECT_FALSE(node.is_open());
    EXPECT_EQ(node.poll(), odx::Status::Io);
    EXPECT_EQ(node.open(nullptr, 115200U), odx::Status::InvalidArg);
    EXPECT_EQ(node.open("", 115200U), odx::Status::InvalidArg);
    EXPECT_EQ(node.open("COM254", 0U), odx::Status::InvalidArg);
    EXPECT_EQ(node.open("COM254", 115200U), odx::Status::Io);
    EXPECT_EQ(node.open_and_start("COM254", 115200U), odx::Status::Io);

    odx_serial_port_t closed_port{};
    EXPECT_EQ(node.attach(nullptr), odx::Status::InvalidArg);
    EXPECT_EQ(node.attach(&closed_port), odx::Status::InvalidArg);
    EXPECT_EQ(node.attach_and_start(&closed_port), odx::Status::InvalidArg);

    odx_serial_port_t pa{};
    odx_serial_port_t pb{};
    ASSERT_EQ(odx_serial_open_pair(&pa, &pb), ODX_OK);

    odx::SerialLink host(2U, 0x2002U);
    ASSERT_EQ(node.param_val<float>(1U, "kp", 2.0F, 0.0F, 10.0F, odx::Access::ReadWriteSbo), odx::Status::Ok);
    ASSERT_EQ(node.attach(&pa), odx::Status::Ok);
    EXPECT_FALSE(odx_serial_is_open(&pa)); /* Ownership moved cleanly and caller zeroed */
    EXPECT_TRUE(node.is_open());

    /* Stream/log while peer not connected yet fails cleanly once peer closes */
    EXPECT_EQ(node.poll(0U), odx::Status::Ok);
    ASSERT_EQ(host.attach_and_start(&pb, 2000U, false), odx::Status::Ok);
    EXPECT_EQ(node.close(), odx::Status::Ok);
    EXPECT_FALSE(node.is_open());

    /* Poll on host observes peer disconnect EOF cleanly */
    auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (host.is_open() && (std::chrono::steady_clock::now() < dl)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    EXPECT_FALSE(host.is_open());
    host.stop();
}

TEST(SerialLinkCpp, UnifiedPipeSmallMtuResyncDiscoverCrossKindSboAndStreams) {
    odx_serial_port_t pa{};
    odx_serial_port_t pb{};
    ASSERT_EQ(odx_serial_open_pair(&pa, &pb), ODX_OK);

    /* Inject garbage + false 'O''X' prefix into raw pipes BEFORE attach */
    const uint8_t junk[9] = {'O', 'X', 0xFFU, 0x31U, 0x01U, 0x00U, 0xAAU, 'O', 'X'};
    ASSERT_EQ(odx_serial_write(&pa, junk, sizeof(junk)), static_cast<int32_t>(sizeof(junk)));
    ASSERT_EQ(odx_serial_write(&pb, junk, sizeof(junk)), static_cast<int32_t>(sizeof(junk)));

    odx::SerialLinkOptions opts{};
    opts.max_frame_size = 256U;
    odx::SerialLink node(1U, 0x3001U, opts);
    odx::SerialLink host(2U, 0x3002U, opts);

    std::atomic<float> kp{1.25F};
    std::atomic<int64_t> mode_cmd{0};
    ASSERT_EQ(node.param<float>(1U, "kp", kp, 0.0F, 20.0F, odx::Access::ReadWriteSbo), odx::Status::Ok);
    ASSERT_EQ(node.param_val<float>(30U, "mode", 3.5F, 0.0F, 50.0F, odx::Access::ReadWriteSbo), odx::Status::Ok);
    ASSERT_EQ(node.stream_reg<float>(31U, "mode", 0U, 22.0F), odx::Status::Ok);
    ASSERT_EQ(node.cmd_bind(
                  32U, "mode",
                  [&](int64_t arg) {
                      mode_cmd.store(arg, std::memory_order_release);
                      return odx::Status::Ok;
                  },
                  odx::Access::ReadWrite),
              odx::Status::Ok);

    std::atomic<bool> got_raw{false};
    std::atomic<bool> got_typed{false};
    std::atomic<bool> got_log{false};
    host.on_stream([&](uint16_t id, uint32_t, const odx_link_val_t &) {
        if (id == 31U) { got_raw.store(true, std::memory_order_release); }
    });
    host.on_stream<float>("mode", [&](float v) {
        if (std::fabs(v - 38.75F) < 1e-4F) { got_typed.store(true, std::memory_order_release); }
    });
    host.on_log([&](odx::LogLevel lvl, uint32_t, std::string_view msg) {
        if ((lvl == odx::LogLevel::Warn) && (msg == "serial log")) { got_log.store(true, std::memory_order_release); }
    });

    ASSERT_EQ(node.attach_and_start(&pa), odx::Status::Ok);
    ASSERT_EQ(host.attach_and_start(&pb), odx::Status::Ok);
    ASSERT_EQ(host.discover(2000U), odx::Status::Ok);

    auto hello = host.remote_hello();
    EXPECT_EQ(hello.node_id, 1U);
    EXPECT_EQ(hello.dgram_ep, 0U);
    EXPECT_EQ(hello.catalog_count, 4U);
    EXPECT_EQ(host.remote_catalog().size(), 4U);

    auto rp = host.find_remote("mode", odx::LinkKind::Param);
    auto rs = host.find_remote("mode", odx::LinkKind::Stream);
    auto rc = host.find_remote("mode", odx::LinkKind::Cmd);
    ASSERT_TRUE(rp.has_value());
    ASSERT_TRUE(rs.has_value());
    ASSERT_TRUE(rc.has_value());
    EXPECT_EQ(rp->id, 30U);
    EXPECT_EQ(rs->id, 31U);
    EXPECT_EQ(rc->id, 32U);
    EXPECT_TRUE(host.find_remote(1U, odx::LinkKind::Param).has_value());

    EXPECT_EQ(host.param_set("kp", 6.5F), odx::Status::Ok);
    EXPECT_EQ(host.param_set("kp", 99.0F), odx::Status::OutOfRange);
    float kp_out = 0.0F;
    float kp_local = 0.0F;
    EXPECT_EQ(host.param_get("kp", kp_out), odx::Status::Ok);
    EXPECT_EQ(node.local_param_get("kp", kp_local), odx::Status::Ok);
    EXPECT_NEAR(kp_out, 6.5F, 1e-4F);
    EXPECT_NEAR(kp_local, 6.5F, 1e-4F);

    EXPECT_EQ(host.cmd("mode", 55), odx::Status::Ok);
    EXPECT_EQ(mode_cmd.load(std::memory_order_acquire), 55);

    ASSERT_EQ(node.stream("mode", 38.75F), odx::Status::Ok);
    ASSERT_EQ(node.log(odx::LogLevel::Warn, "serial log"), odx::Status::Ok);

    auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
    while ((!got_raw.load(std::memory_order_acquire) || !got_typed.load(std::memory_order_acquire) ||
            !got_log.load(std::memory_order_acquire)) &&
           (std::chrono::steady_clock::now() < dl)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_TRUE(got_raw.load(std::memory_order_acquire));
    EXPECT_TRUE(got_typed.load(std::memory_order_acquire));
    EXPECT_TRUE(got_log.load(std::memory_order_acquire));

    float last_m = 0.0F;
    EXPECT_EQ(host.stream_last("mode", last_m), odx::Status::Ok);
    EXPECT_NEAR(last_m, 38.75F, 1e-4F);
    EXPECT_EQ(host.dgram_packets_lost(), 0U);

    host.stop();
    node.stop();
}

TEST(SerialLinkCpp, ReentrancyTxBusyWorkerRpcAndConcurrentRpcs) {
    odx_serial_port_t pa{};
    odx_serial_port_t pb{};
    ASSERT_EQ(odx_serial_open_pair(&pa, &pb), ODX_OK);

    odx::SerialLink node(1U, 0x4001U);
    odx::SerialLink host(2U, 0x4002U);

    std::atomic<uint32_t> v{1U};
    std::atomic<odx::Status> reent_pw{odx::Status::Ok};
    std::atomic<odx::Status> reent_cmd{odx::Status::Ok};
    ASSERT_EQ(node.param<uint32_t>(1U, "val", v, 0U, 1000U, odx::Access::ReadWriteSbo), odx::Status::Ok);
    ASSERT_EQ(node.stream_bind<uint32_t>(2U, "tick", v, 0U), odx::Status::Ok);
    node.on_param_write([&](uint16_t, const odx_link_val_t &) {
        reent_pw.store(node.cmd(10U, 1), std::memory_order_release);
        return odx::Status::Ok;
    });
    ASSERT_EQ(node.cmd_bind(10U, "ping",
                            [&](int64_t) {
                                reent_cmd.store(node.param_set<uint32_t>(1U, 9U), std::memory_order_release);
                                return odx::Status::Ok;
                            }),
              odx::Status::Ok);

    std::atomic<bool> worker_rpc_done{false};
    std::atomic<odx::Status> worker_rpc_st{odx::Status::Io};
    host.on_stream<uint32_t>("tick", [&](uint32_t) {
        if (!worker_rpc_done.load(std::memory_order_acquire)) {
            worker_rpc_st.store(host.cmd(10U, 77), std::memory_order_release);
            worker_rpc_done.store(true, std::memory_order_release);
        }
    });

    ASSERT_EQ(node.attach_and_start(&pa), odx::Status::Ok);
    ASSERT_EQ(host.attach_and_start(&pb), odx::Status::Ok);
    ASSERT_EQ(host.discover(2000U), odx::Status::Ok);

    EXPECT_EQ(host.param_set<uint32_t>(1U, 42U), odx::Status::Ok);
    EXPECT_EQ(reent_pw.load(std::memory_order_acquire), odx::Status::TxBusy);
    EXPECT_EQ(host.cmd(10U, 5), odx::Status::Ok);
    EXPECT_EQ(reent_cmd.load(std::memory_order_acquire), odx::Status::TxBusy);

    ASSERT_EQ(node.stream<uint32_t>("tick", 123U), odx::Status::Ok);
    auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
    while (!worker_rpc_done.load(std::memory_order_acquire) && (std::chrono::steady_clock::now() < dl)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_TRUE(worker_rpc_done.load(std::memory_order_acquire));
    EXPECT_EQ(worker_rpc_st.load(std::memory_order_acquire), odx::Status::Ok);

    /* Concurrent multi-threaded RPCs across worker */
    std::atomic<int> failures{0};
    std::thread t1([&]() {
        for (int i = 0; i < 6; ++i) {
            if (!odx::ok(host.param_set<uint32_t>(1U, static_cast<uint32_t>(i + 10)))) { failures.fetch_add(1); }
        }
    });
    std::thread t2([&]() {
        for (int i = 0; i < 6; ++i) {
            uint32_t got = 0U;
            if (!odx::ok(host.param_get<uint32_t>(1U, got)) || !odx::ok(host.cmd(10U, i))) { failures.fetch_add(1); }
        }
    });
    t1.join();
    t2.join();
    EXPECT_EQ(failures.load(), 0);

    host.stop();
    node.stop();
}

TEST(SerialLinkCpp, ReconnectPreservesSeqAndUsesRefAttachAndCmd) {
    odx_serial_port_t pa1{};
    odx_serial_port_t pb1{};
    ASSERT_EQ(odx_serial_open_pair(&pa1, &pb1), ODX_OK);

    struct NodeState {
        std::atomic<int> ping_calls{0};
        std::atomic<int64_t> last_arg{0};
    } ns;
    float kp = 1.0F;
    uint8_t n_dtx[ODX_DEFAULT_FRAME_SIZE]{}, n_rx[4096]{}, n_tx[2048]{};
    odx_link_entry_t n_ent[4]{};
    odx_pipe_io_t pio = odx_serial_pipe_io();
    odx_link_cfg_t nc{};
    odx_link_cfg_init(&nc, 1U, 0x6001U);
    nc.pipe_io = &pio;
    nc.pipe_io_ctx = &pa1;
    nc.dgram_tx_buf = n_dtx;
    nc.dgram_tx_buf_cap = sizeof(n_dtx);
    nc.pipe_rx_buf = n_rx;
    nc.pipe_rx_buf_cap = sizeof(n_rx);
    nc.pipe_tx_buf = n_tx;
    nc.pipe_tx_buf_cap = sizeof(n_tx);
    nc.entries = n_ent;
    nc.entries_cap = 4U;

    odx_link_t raw_node{};
    ASSERT_EQ(odx_link_init(&raw_node, &nc), ODX_OK);
    ASSERT_EQ(odx_link_param_bind_f32(&raw_node, 1U, "kp", &kp, 0.0F, 20.0F, ODX_ACCESS_RW_SBO), ODX_OK);
    ASSERT_EQ(odx_link_cmd_bind(
                  &raw_node, 10U, "ping",
                  [](void *ctx, int64_t a) -> odx_status_t {
                      auto *s = static_cast<NodeState *>(ctx);
                      s->last_arg.store(a, std::memory_order_release);
                      s->ping_calls.fetch_add(1, std::memory_order_relaxed);
                      return ODX_OK;
                  },
                  &ns, ODX_ACCESS_RW_SBO),
              ODX_OK);

    std::atomic<bool> stop_pump{false};
    auto start_pump = [&](odx_serial_port_t *p) {
        return std::thread([&, p]() {
            uint8_t rx[512];
            while (!stop_pump.load(std::memory_order_acquire)) {
                size_t got = 0U;
                if (odx_serial_read(p, rx, sizeof(rx), &got) == ODX_OK && (got > 0U)) {
                    (void)odx_link_feed_bytes(&raw_node, rx, got);
                }
                (void)odx_link_poll(&raw_node, odx_serial_now_ms());
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
    };

    std::thread pump1 = start_pump(&pa1);
    odx::SerialLink host(2U, 0x6002U);
    ASSERT_EQ(host.attach_and_start(pb1, 2000U, true), odx::Status::Ok);
    EXPECT_EQ(host.cmd("ping", 11), odx::Status::Ok);
    EXPECT_EQ(host.param_set("kp", 3.5F), odx::Status::Ok);
    EXPECT_EQ(ns.ping_calls.load(), 1);
    EXPECT_NEAR(kp, 3.5F, 1e-4F);

    stop_pump.store(true, std::memory_order_release);
    pump1.join();
    EXPECT_EQ(host.close(), odx::Status::Ok);
    odx_serial_close(&pa1);

    /* Reconnect the SAME host onto a fresh pipe against the SAME raw_node (idemp_cache intact) */
    odx_serial_port_t pa2{}, pb2{};
    ASSERT_EQ(odx_serial_open_pair(&pa2, &pb2), ODX_OK);
    raw_node.session.cfg.io_ctx = &pa2;
    raw_node.session.rx_off = raw_node.session.rx_count = 0U;
    raw_node.session.tx_off = raw_node.session.tx_count = 0U;
    stop_pump.store(false, std::memory_order_release);
    std::thread pump2 = start_pump(&pa2);

    ASSERT_EQ(host.attach_and_start(pb2, 2000U, true), odx::Status::Ok);
    EXPECT_EQ(host.cmd(10U, 22), odx::Status::Ok);
    EXPECT_EQ(host.param_set(1U, 7.25F), odx::Status::Ok);
    EXPECT_EQ(ns.ping_calls.load(), 2);
    EXPECT_EQ(ns.last_arg.load(std::memory_order_acquire), 22);
    EXPECT_NEAR(kp, 7.25F, 1e-4F);

    stop_pump.store(true, std::memory_order_release);
    pump2.join();
    host.stop();
    odx_serial_close(&pa2);

    /* Reference attach() + cmd() alias symmetry check */
    odx_serial_port_t pa3{}, pb3{};
    ASSERT_EQ(odx_serial_open_pair(&pa3, &pb3), ODX_OK);
    odx::SerialLink node_ref(3U, 0x6003U);
    EXPECT_EQ(node_ref.cmd(1U, "go", [](int64_t) { return odx::Status::Ok; }), odx::Status::Ok);
    EXPECT_EQ(node_ref.attach(pa3, 500U, false), odx::Status::Ok);
    node_ref.stop();
    odx_serial_close(&pb3);
}

TEST(SerialLinkCpp, IdlePollZeroErrorsAndWorkerEofStopCleanly) {
    odx::SerialLinkOptions opts{};
    opts.hb_interval_ms = 5U;
    opts.hb_timeout_ms = 20U;
    odx::SerialLink idle(10U, 0x7001U, opts);

    std::atomic<int> err_calls{0};
    idle.on_comm_error([&](odx::Status) { err_calls.fetch_add(1, std::memory_order_relaxed); });
    ASSERT_EQ(idle.stream_reg<float>(1U, "val", 5U, 1.5F), odx::Status::Ok);

    for (int i = 0; i < 4; ++i) {
        EXPECT_EQ(idle.poll(0U), odx::Status::Io);
        std::this_thread::sleep_for(std::chrono::milliseconds(6));
    }
    EXPECT_EQ(idle.stream(1U, 2.5F), odx::Status::Io);
    EXPECT_EQ(err_calls.load(std::memory_order_relaxed), 0);

    odx_serial_port_t pa{}, pb{};
    ASSERT_EQ(odx_serial_open_pair(&pa, &pb), ODX_OK);
    ASSERT_EQ(idle.attach_and_start(pa, 500U, false), odx::Status::Ok);
    EXPECT_TRUE(idle.is_open());

    odx_serial_close(&pb);
    auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (idle.is_open() && (std::chrono::steady_clock::now() < dl)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_FALSE(idle.is_open());
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    idle.stop();
    EXPECT_EQ(idle.poll(0U), odx::Status::Io);
    EXPECT_EQ(err_calls.load(std::memory_order_relaxed), 0);
}

static void run_serial_crc(odx::CrcProfile n_prof, bool n_hd6, odx::CrcProfile h_prof, bool h_hd6, bool do_discover) {
    odx_serial_port_t pa{}, pb{};
    ASSERT_EQ(odx_serial_open_pair(&pa, &pb), ODX_OK);

    odx::SerialLinkOptions no{}, ho{};
    no.crc_profile = n_prof;
    no.strict_hd6 = n_hd6;
    ho.crc_profile = h_prof;
    ho.strict_hd6 = h_hd6;
    odx::SerialLink node(1U, 0x8001U, no);
    odx::SerialLink host(2U, 0x8002U, ho);

    std::atomic<float> gain{3.0F};
    std::atomic<float> rx_sig{0.0F};
    ASSERT_EQ(node.param<float>(1U, "gain", gain, 0.0F, 50.0F, odx::Access::ReadWrite), odx::Status::Ok);
    ASSERT_EQ(node.stream_reg<float>(10U, "sig", 0U, 1.0F), odx::Status::Ok);
    host.on_stream([&](uint16_t id, uint32_t, const odx_link_val_t &) {
        float v = 0.0F;
        if ((id == 10U) && (host.stream_last<float>(id, v) == odx::Status::Ok)) {
            rx_sig.store(v, std::memory_order_release);
        }
    });

    ASSERT_EQ(node.attach_and_start(pa, 2000U, false), odx::Status::Ok);
    ASSERT_EQ(host.attach_and_start(pb, 2000U, do_discover), odx::Status::Ok);
    if (do_discover) {
        float got = 0.0F;
        EXPECT_EQ(host.param_get("gain", got), odx::Status::Ok);
        EXPECT_NEAR(got, 3.0F, 1e-4F);
        EXPECT_EQ(host.param_set("gain", 6.25F), odx::Status::Ok);
        EXPECT_NEAR(gain.load(std::memory_order_acquire), 6.25F, 1e-4F);
    }
    ASSERT_EQ(node.stream(10U, 19.75F), odx::Status::Ok);
    auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
    while ((std::fabs(rx_sig.load(std::memory_order_acquire) - 19.75F) > 1e-3F) &&
           (std::chrono::steady_clock::now() < dl)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_NEAR(rx_sig.load(std::memory_order_acquire), 19.75F, 1e-3F);

    host.stop();
    node.stop();
}

TEST(SerialLinkCpp, StaticNonDefaultAndAsymmetricCrcProfiles) {
    run_serial_crc(odx::CrcProfile::Crc8Fast, false, odx::CrcProfile::Crc8Fast, false, false);
    run_serial_crc(odx::CrcProfile::Crc8Fast, false, odx::CrcProfile::Crc32K6, true, true);
}

TEST(SerialLinkCpp, ZeroRttCatalogCacheAndUnits) {
    odx::SerialLink srv(1U, 0x4001U), cli(2U, 0x4002U);
    std::atomic<float> vbus{24.0F};
    ASSERT_EQ(srv.param<float>(1U, "vbus", vbus, 0.0F, 100.0F, odx::Access::ReadWrite), odx::Status::Ok);
    ASSERT_EQ(srv.set_unit(1U, odx::Unit::Volt, odx::SiPrefix::Milli), odx::Status::Ok);
    const uint64_t h1 = srv.catalog_hash();
    EXPECT_NE(h1, 0ULL);

    auto attach_pair = [](odx::SerialLink &s, odx::SerialLink &c, bool discover) {
        odx_serial_port_t pa{}, pb{};
        ASSERT_EQ(odx_serial_open_pair(&pa, &pb), ODX_OK);
        ASSERT_EQ(s.attach_and_start(&pa, 2000U, false), odx::Status::Ok);
        ASSERT_EQ(c.attach_and_start(&pb, 2000U, discover), odx::Status::Ok);
    };

    attach_pair(srv, cli, true);
    EXPECT_EQ(cli.catalog_cache_hits(), 0U);
    const uint64_t tx_cold = cli.session_stats().frames_tx_ok;
    auto ev = cli.find_remote("vbus");
    ASSERT_TRUE(ev.has_value());
    EXPECT_EQ(ev->unit_code, static_cast<uint16_t>(odx::Unit::Volt));
    EXPECT_EQ(ev->si_prefix, static_cast<int8_t>(odx::SiPrefix::Milli));
    cli.stop();
    srv.stop();

    vbus.store(36.5F, std::memory_order_release);
    attach_pair(srv, cli, true);
    EXPECT_EQ(cli.catalog_cache_hits(), 1U);
    EXPECT_LT(cli.session_stats().frames_tx_ok, tx_cold);
    float got = 0.0F;
    EXPECT_EQ(cli.param_get("vbus", got), odx::Status::Ok);
    EXPECT_NEAR(got, 36.5F, 0.01F);
    cli.stop();
    srv.stop();

    ASSERT_EQ(srv.set_unit(1U, odx::Unit::Ampere, odx::SiPrefix::Micro), odx::Status::Ok);
    EXPECT_NE(srv.catalog_hash(), h1);
    attach_pair(srv, cli, true);
    EXPECT_EQ(cli.catalog_cache_hits(), 1U);
    ev = cli.find_remote("vbus");
    ASSERT_TRUE(ev.has_value());
    EXPECT_EQ(ev->unit_code, static_cast<uint16_t>(odx::Unit::Ampere));
    EXPECT_EQ(ev->si_prefix, static_cast<int8_t>(odx::SiPrefix::Micro));
    cli.stop();
    srv.stop();

    ASSERT_FALSE(cli.remote_catalog().empty());
    attach_pair(srv, cli, false);
    EXPECT_TRUE(cli.remote_catalog().empty());
    cli.stop();
    srv.stop();

    odx::SerialLinkOptions opts4k{};
    opts4k.max_frame_size = ODX_MAX_FRAME_SIZE;
    opts4k.crc_profile = odx::CrcProfile::Crc32K6;
    opts4k.strict_hd6 = true;
    odx::SerialLink srv4k(1U, 0x5001U, opts4k), cli4k(2U, 0x5002U, opts4k);
    for (uint16_t i = 0U; i < 45U; ++i) {
        ASSERT_EQ(srv4k.param_val<float>(static_cast<uint16_t>(1U + i), "k_" + std::to_string(i), static_cast<float>(i),
                                         0.0F, 100.0F, odx::Access::ReadWrite),
                  odx::Status::Ok);
    }
    attach_pair(srv4k, cli4k, true);
    EXPECT_EQ(cli4k.remote_hello().peer_pipe_max_frame, ODX_MAX_FRAME_SIZE);
    EXPECT_EQ(cli4k.remote_catalog().size(), 45U);
    EXPECT_EQ(cli4k.param_set("k_44", 55.25F), odx::Status::Ok);
    EXPECT_EQ(cli4k.param_get("k_44", got), odx::Status::Ok);
    EXPECT_NEAR(got, 55.25F, 0.01F);
    cli4k.select_peer(99U);
    EXPECT_EQ(cli4k.dst_node_id(), 99U);
    EXPECT_TRUE(cli4k.remote_catalog().empty());
    cli4k.set_dst_node_id(0U);
    EXPECT_EQ(cli4k.dst_node_id(), 0U);
    cli4k.stop();
    srv4k.stop();
}
} /* namespace */
