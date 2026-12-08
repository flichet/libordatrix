/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include "ordatrix/odx_socket.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <thread>
#include <vector>

namespace {

TEST(SocketLinkConc, RpcFromOnStreamAndStopFromWorkerNoDeadlock) {
    odx::SocketLink node(1U);
    std::atomic<int64_t> echo_arg{0};
    ASSERT_EQ(node.param_val<double>(1U, "gain", 2.0, 0.0, 200.0, odx::Access::ReadWriteSbo), odx::Status::Ok);
    ASSERT_EQ(node.stream_reg<float>(10U, "temp_c", 0U, 20.0F), odx::Status::Ok);
    ASSERT_EQ(node.cmd(20U, "echo_cmd",
                       [&](int64_t a) {
                           echo_arg.store(a, std::memory_order_release);
                           return odx::Status::Ok;
                       }),
              odx::Status::Ok);
    ASSERT_EQ(node.listen_and_start("127.0.0.1", 0U), odx::Status::Ok);

    odx::SocketLink host(2U);
    std::atomic<bool> rpc_done{false};
    std::atomic<bool> worker_stopped{false};
    std::atomic<double> read_back{0.0};

    host.on_stream<float>("temp_c", [&](float val, uint32_t) {
        if (val < 40.0F) {
            double g = 0.0;
            if ((host.param_set("gain", static_cast<double>(val)) == odx::Status::Ok) &&
                (host.param_get("gain", g) == odx::Status::Ok) && (host.cmd("echo_cmd", 77) == odx::Status::Ok)) {
                read_back.store(g, std::memory_order_release);
                rpc_done.store(true, std::memory_order_release);
            }
        } else {
            worker_stopped.store(true, std::memory_order_release);
            host.stop();
        }
    });

    ASSERT_EQ(host.connect_and_start("127.0.0.1", node.tcp_port()), odx::Status::Ok);
    EXPECT_EQ(host.poll(1U), odx::Status::TxBusy);

    ASSERT_EQ(node.stream("temp_c", 36.5F), odx::Status::Ok);
    auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
    while (!rpc_done.load(std::memory_order_acquire) && (std::chrono::steady_clock::now() < dl)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_TRUE(rpc_done.load(std::memory_order_acquire));
    EXPECT_NEAR(read_back.load(std::memory_order_acquire), 36.5, 1e-3);
    EXPECT_EQ(echo_arg.load(std::memory_order_acquire), 77);

    ASSERT_EQ(node.stream("temp_c", 45.0F), odx::Status::Ok);
    dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
    while (!worker_stopped.load(std::memory_order_acquire) && (std::chrono::steady_clock::now() < dl)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_TRUE(worker_stopped.load(std::memory_order_acquire));

    EXPECT_EQ(host.close(), odx::Status::Ok);
    node.stop();
}

TEST(SocketLinkConc, SyncCallbacksRejectReentrantRpcsAndMutationsWithTxBusy) {
    odx::SocketLink node(1U);
    std::atomic<float> temp{25.0F};
    ASSERT_EQ(node.param_val<float>(1U, "kp", 1.0F, 0.0F, 20.0F), odx::Status::Ok);
    ASSERT_EQ(node.stream_bind<float>(10U, "temp_c", temp, 0U), odx::Status::Ok);

    std::atomic<bool> pw_checked{false};
    std::atomic<bool> cmd_checked{false};
    std::atomic<bool> all_busy_pw{true};
    std::atomic<bool> all_busy_cmd{true};

    node.on_param_write([&](uint16_t, const odx_link_val_t &) {
        float dummy = 0.0F;
        bool ok_local = (node.local_param_get("kp", dummy) == odx::Status::Ok);
        bool busy = ok_local && (node.param_set(1U, 2.0F) == odx::Status::TxBusy) &&
                    (node.param_get(1U, dummy) == odx::Status::TxBusy) && (node.cmd(20U, 1) == odx::Status::TxBusy) &&
                    (node.discover() == odx::Status::TxBusy) &&
                    (node.param_val<int32_t>(5U, "extra", 1) == odx::Status::TxBusy) &&
                    (node.stream_bind<float>(11U, "s2", temp, 0U) == odx::Status::TxBusy) &&
                    (node.cmd(21U, "c2", [](int64_t) { return odx::Status::Ok; }) == odx::Status::TxBusy) &&
                    (node.connect("127.0.0.1", 1234U) == odx::Status::TxBusy) &&
                    (node.listen("127.0.0.1") == odx::Status::TxBusy) && (node.close() == odx::Status::TxBusy) &&
                    (node.poll() == odx::Status::TxBusy);
        all_busy_pw.store(busy, std::memory_order_release);
        pw_checked.store(true, std::memory_order_release);
        return odx::Status::Ok;
    });

    ASSERT_EQ(node.cmd(20U, "sync_op",
                       [&](int64_t) {
                           float dummy = 0.0F;
                           bool busy = (node.param_set(1U, 2.0F) == odx::Status::TxBusy) &&
                                       (node.param_get(1U, dummy) == odx::Status::TxBusy) &&
                                       (node.close() == odx::Status::TxBusy) && (node.poll() == odx::Status::TxBusy);
                           all_busy_cmd.store(busy, std::memory_order_release);
                           cmd_checked.store(true, std::memory_order_release);
                           return odx::Status::Ok;
                       }),
              odx::Status::Ok);

    ASSERT_EQ(node.listen_and_start("127.0.0.1", 0U), odx::Status::Ok);
    odx::SocketLink host(2U);
    ASSERT_EQ(host.connect_and_start("127.0.0.1", node.tcp_port()), odx::Status::Ok);

    EXPECT_EQ(host.param_set("kp", 5.5F), odx::Status::Ok);
    EXPECT_EQ(host.cmd("sync_op", 1), odx::Status::Ok);
    EXPECT_TRUE(pw_checked.load(std::memory_order_acquire));
    EXPECT_TRUE(all_busy_pw.load(std::memory_order_acquire));
    EXPECT_TRUE(cmd_checked.load(std::memory_order_acquire));
    EXPECT_TRUE(all_busy_cmd.load(std::memory_order_acquire));

    host.stop();
    node.stop();
}

TEST(SocketLinkConc, TypedStreamIdsOwnedParamsAnd64BitCatalogLimits) {
    odx::SocketLink node(1U);
    EXPECT_EQ(node.connect("", 9000U), odx::Status::InvalidArg);
    EXPECT_EQ(node.param_val<double>(1U, "nan_p", std::numeric_limits<double>::quiet_NaN()), odx::Status::NotFinite);
    EXPECT_EQ(node.param_val<int32_t>(2U, "oob", 50, 0, 10), odx::Status::OutOfRange);
    EXPECT_EQ(node.param_val<int32_t>(3U, "bad_rng", 5, 10, 0), odx::Status::InvalidArg);

    const int64_t lo64 = INT64_MIN + 7;
    const int64_t hi64 = INT64_MAX - 9;
    const uint64_t ulo = (1ULL << 53U) + 99ULL;
    const uint64_t uhi = UINT64_MAX - 3ULL;
    ASSERT_EQ(node.param_val<int64_t>(4U, "i64_p", 123, lo64, hi64), odx::Status::Ok);
    ASSERT_EQ(node.param_val<uint64_t>(5U, "u64_p", ulo + 1ULL, ulo, uhi), odx::Status::Ok);
    ASSERT_EQ(node.stream_reg<float>(10U, "temp_c", 0U, 0.0F), odx::Status::Ok);
    ASSERT_EQ(node.listen_and_start("127.0.0.1", 0U), odx::Status::Ok);

    int64_t li64 = 0;
    EXPECT_EQ(node.local_param_get(4U, li64), odx::Status::Ok);
    EXPECT_EQ(li64, 123);
    EXPECT_EQ(node.local_param_get("i64_p", li64), odx::Status::Ok);

    odx::SocketLink host(2U);
    std::atomic<uint32_t> by_id_hits{0U};
    std::atomic<uint32_t> by_name_hits{0U};
    host.on_stream<float>(10U, [&](float v) {
        if (std::fabs(v - 41.25F) < 1e-4F) { by_id_hits.fetch_add(1U, std::memory_order_release); }
    });
    host.on_stream<float>("temp_c", [&](float v) {
        if (std::fabs(v - 41.25F) < 1e-4F) { by_name_hits.fetch_add(1U, std::memory_order_release); }
    });

    ASSERT_EQ(host.connect_and_start("127.0.0.1", node.tcp_port()), odx::Status::Ok);
    auto r4 = host.find_remote("i64_p");
    auto r5 = host.find_remote("u64_p");
    ASSERT_TRUE(r4.has_value());
    ASSERT_TRUE(r5.has_value());
    EXPECT_EQ(r4->min_val.v.i64, lo64);
    EXPECT_EQ(r4->max_val.v.i64, hi64);
    EXPECT_EQ(r5->min_val.v.u64, ulo);
    EXPECT_EQ(r5->max_val.v.u64, uhi);

    ASSERT_EQ(node.stream("temp_c", 41.25F), odx::Status::Ok);
    ASSERT_EQ(node.log("hello log"), odx::Status::Ok);
    auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
    while (
        ((by_id_hits.load(std::memory_order_acquire) == 0U) || (by_name_hits.load(std::memory_order_acquire) == 0U)) &&
        (std::chrono::steady_clock::now() < dl)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_GE(by_id_hits.load(std::memory_order_acquire), 1U);
    EXPECT_GE(by_name_hits.load(std::memory_order_acquire), 1U);

    float last_t = 0.0F;
    EXPECT_EQ(host.stream_last("temp_c", last_t), odx::Status::Ok);
    EXPECT_NEAR(last_t, 41.25F, 1e-4F);

    /* Unregister by-id handler cleanly */
    host.on_stream<float>(10U, std::function<void(float)>{});
    host.stop();
    node.stop();
}

TEST(SocketLinkConc, MultiThreadedConcurrentRpcsAndEmptyLinkCallbackGuard) {
    odx::Link<4, 4, 2920, 1460> bare;
    auto dummy_tx = +[](void *, const uint8_t *, uint16_t len) -> int32_t { return static_cast<int32_t>(len); };
    auto dummy_tick = +[](void *) -> uint32_t { return 10U; };
    odx_dgram_io_t uio{dummy_tx, dummy_tick, nullptr};
    odx_pipe_io_t tio{dummy_tx, dummy_tick, nullptr};
    odx::NoopLinkHandler noop{};
    ASSERT_EQ(bare.init(uio, nullptr, tio, nullptr, noop, 1U, 0x1111U), odx::Status::Ok);
    EXPECT_EQ(bare.raw()->session.effective_max_frame, ODX_DEFAULT_FRAME_SIZE);
    EXPECT_EQ(bare.raw()->dgram_rx.effective_max_frame, ODX_DEFAULT_FRAME_SIZE);
    /* Empty std::function & null function-ptr callbacks on odx::Link must not crash/throw */
    bare.raw()->session.pending_req.active = false;
    std::function<void(const odx::CmdResult &)> empty_cmd_cb;
    std::function<void(odx::Status, const odx::LinkHelloInfo &)> empty_hl_cb;
    std::function<void(odx::Status, uint16_t, const odx_link_val_t *)> empty_pg_cb;
    std::function<void(const odx_link_remote_item_t &)> empty_bi_cb;
    std::function<void(odx::Status, uint16_t, uint16_t)> empty_bd_cb;
    (void)bare.hello_req_async(100U, empty_hl_cb);
    bare.cancel_pending_schema(odx::Status::Timeout);
    (void)bare.param_get_async(1U, 100U, empty_pg_cb);
    bare.cancel_pending_schema(odx::Status::Timeout);
    (void)bare.browse_async(0U, 100U, empty_bi_cb, empty_bd_cb);
    odx_link_remote_item_t fake_it{};
    bare.raw()->on_browse_item(bare.raw()->pending_schema_ctx, &fake_it);
    bare.cancel_pending_schema(odx::Status::Timeout);
    (void)bare.cmd_send(20U, 1, false, 100U, empty_cmd_cb);
    bare.abort_txn(odx::Status::Timeout);
    void (*null_cmd_fn)(const odx::CmdResult &) = nullptr;
    (void)bare.cmd_send(20U, 1, false, 100U, null_cmd_fn);
    bare.cancel_txn();
    bare.abort_txn(odx::Status::Timeout);

    odx::Link<4, 4, 2920, 1460> bare_dgram;
    ASSERT_EQ(bare_dgram.init_dgram(uio, nullptr, noop, 3U, 0x3333U), odx::Status::Ok);
    bare_dgram.cancel_txn();
    bare_dgram.abort_txn(odx::Status::Io);

    /* Synchronous re-arm inside abort_txn callback must keep newly armed slot intact */
    bool rearmed = false;
    bool second_done = false;
    ASSERT_EQ(bare.cmd_send(20U, 1, false, 100U,
                            [&](const odx::CmdResult &) {
                                rearmed = true;
                                (void)bare.cmd_send(20U, 2, false, 100U,
                                                    [&](const odx::CmdResult &) { second_done = true; });
                            }),
              odx::Status::Ok);
    bare.abort_txn(odx::Status::Timeout);
    EXPECT_TRUE(rearmed);
    EXPECT_TRUE(bare.txn_busy());
    bare.abort_txn(odx::Status::Timeout);
    EXPECT_TRUE(second_done);

    odx_sock_tcp_t raw_tcp{};
    raw_tcp.fd = -1;
    EXPECT_EQ(odx_sock_tcp_connect(&raw_tcp, "", 9000U, 100U), ODX_ERR_INVALID_ARG);

    odx::SocketLink node(1U);
    ASSERT_EQ(node.param_val<int32_t>(1U, "val", 0, -1000, 1000, odx::Access::ReadWriteSbo), odx::Status::Ok);
    ASSERT_EQ(node.cmd(20U, "ping", [](int64_t) { return odx::Status::Ok; }), odx::Status::Ok);
    ASSERT_EQ(node.listen_and_start("127.0.0.1", 0U), odx::Status::Ok);

    odx::SocketLink host(2U);
    ASSERT_EQ(host.connect_and_start("127.0.0.1", node.tcp_port()), odx::Status::Ok);
    EXPECT_EQ(host.remote_hello().peer_dgram_max_frame, ODX_SOCK_DEFAULT_UDP_FRAME);
    EXPECT_EQ(host.remote_hello().peer_pipe_max_frame, ODX_SOCK_DEFAULT_TCP_FRAME);

    std::atomic<uint32_t> ok_cnt{0U};
    auto worker = [&](int base) {
        for (int i = 0; i < 15; ++i) {
            if ((host.param_set("val", base + i) == odx::Status::Ok) &&
                (host.cmd("ping", base + i) == odx::Status::Ok)) {
                int32_t read_v = 0;
                if (host.param_get("val", read_v) == odx::Status::Ok) {
                    ok_cnt.fetch_add(1U, std::memory_order_relaxed);
                }
            }
        }
    };
    std::thread t1(worker, 100);
    std::thread t2(worker, 200);
    t1.join();
    t2.join();
    EXPECT_EQ(ok_cnt.load(std::memory_order_relaxed), 30U);

    host.stop();
    node.stop();
}

TEST(SocketLinkConc, CrossKindSameNameLookupAndStreamTypeConversion) {
    odx::SocketLink node(1U);
    std::atomic<int64_t> mode_cmd{0};
    ASSERT_EQ(node.param_val<float>(30U, "mode", 1.5F, 0.0F, 100.0F, odx::Access::ReadWriteSbo), odx::Status::Ok);
    ASSERT_EQ(node.stream_reg<float>(31U, "mode", 0U, 2.0F), odx::Status::Ok);
    ASSERT_EQ(node.cmd(32U, "mode",
                       [&](int64_t a) {
                           mode_cmd.store(a, std::memory_order_release);
                           return odx::Status::Ok;
                       }),
              odx::Status::Ok);
    ASSERT_EQ(node.param_val<int32_t>(40U, "rx_dup", 7), odx::Status::Ok);
    ASSERT_EQ(node.listen_and_start("127.0.0.1", 0U), odx::Status::Ok);

    odx::SocketLink host(2U);
    std::atomic<float> rx_dup_var{0.0F};
    ASSERT_EQ(host.stream_bind_rx<float>(41U, "rx_dup", rx_dup_var), odx::Status::Ok);
    std::atomic<uint8_t> mode_wire_type{0U};
    std::atomic<bool> got_mode{false};
    std::atomic<bool> got_rx{false};
    host.on_stream([&](uint16_t id, uint32_t, const odx_link_val_t &v) {
        if (id == 31U) {
            mode_wire_type.store(v.type, std::memory_order_release);
        } else if (id == 41U) {
            got_rx.store(true, std::memory_order_release);
        }
    });
    host.on_stream<float>("mode", [&](float v) {
        if (std::fabs(v - 36.5F) < 1e-4F) { got_mode.store(true, std::memory_order_release); }
    });

    ASSERT_EQ(host.connect_and_start("127.0.0.1", node.tcp_port()), odx::Status::Ok);
    auto rp = host.find_remote("mode", odx::LinkKind::Param);
    auto rs = host.find_remote("mode", odx::LinkKind::Stream);
    auto rc = host.find_remote("mode", odx::LinkKind::Cmd);
    ASSERT_TRUE(rp.has_value());
    ASSERT_TRUE(rs.has_value());
    ASSERT_TRUE(rc.has_value());
    EXPECT_EQ(rp->id, 30U);
    EXPECT_EQ(rs->id, 31U);
    EXPECT_EQ(rc->id, 32U);

    float got_p = 0.0F;
    EXPECT_EQ(host.param_set("mode", 12.25), odx::Status::Ok);
    EXPECT_EQ(host.param_get("mode", got_p), odx::Status::Ok);
    EXPECT_NEAR(got_p, 12.25F, 1e-4F);
    EXPECT_EQ(host.cmd("mode", 99), odx::Status::Ok);
    EXPECT_EQ(mode_cmd.load(std::memory_order_acquire), 99);

    /* Pushing double literal to named F32 stream must wire-encode as ODX_VAL_F32 */
    ASSERT_EQ(node.stream("mode", 36.5), odx::Status::Ok);
    ASSERT_EQ(node.stream<float>(41U, 19.25F), odx::Status::Ok);
    float last_m = 0.0F;
    float last_rx = 0.0F;
    auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
    while ((!got_mode.load(std::memory_order_acquire) || !got_rx.load(std::memory_order_acquire) ||
            (host.stream_last("rx_dup", last_rx) != odx::Status::Ok)) &&
           (std::chrono::steady_clock::now() < dl)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_TRUE(got_mode.load(std::memory_order_acquire));
    EXPECT_TRUE(got_rx.load(std::memory_order_acquire));
    EXPECT_EQ(mode_wire_type.load(std::memory_order_acquire), static_cast<uint8_t>(ODX_VAL_F32));

    EXPECT_EQ(host.stream_last("mode", last_m), odx::Status::Ok);
    EXPECT_NEAR(last_m, 36.5F, 1e-4F);
    EXPECT_EQ(host.stream_last("rx_dup", last_rx), odx::Status::Ok);
    EXPECT_NEAR(last_rx, 19.25F, 1e-4F);
    EXPECT_NEAR(rx_dup_var.load(std::memory_order_acquire), 19.25F, 1e-4F);

    host.stop();
    node.stop();
}

TEST(SocketLinkConc, UnifiedTcpOnlyModeWithSmallMtuEndToEnd) {
    odx::SocketLinkOptions opts{};
    opts.enable_udp = false;
    opts.max_frame_size = 256U;

    odx::SocketLink node(1U, 0x5101U, opts);
    odx::SocketLink host(2U, 0x5102U, opts);

    std::atomic<float> kp{1.0F};
    std::atomic<int64_t> cmd_val{0};
    ASSERT_EQ(node.param<float>(1U, "kp", kp, 0.0F, 50.0F, odx::Access::ReadWriteSbo), odx::Status::Ok);
    ASSERT_EQ(node.stream_reg<float>(2U, "temp", 0U, 21.0F), odx::Status::Ok);
    ASSERT_EQ(node.cmd(3U, "cal",
                       [&](int64_t a) {
                           cmd_val.store(a, std::memory_order_release);
                           return odx::Status::Ok;
                       }),
              odx::Status::Ok);

    std::atomic<bool> got_s{false};
    std::atomic<bool> got_l{false};
    host.on_stream<float>("temp", [&](float v) {
        if (std::fabs(v - 44.5F) < 1e-4F) { got_s.store(true, std::memory_order_release); }
    });
    host.on_log([&](odx::LogLevel, uint32_t, std::string_view m) {
        if (m == "tcp unified") { got_l.store(true, std::memory_order_release); }
    });

    ASSERT_EQ(node.listen_and_start("127.0.0.1", 0U), odx::Status::Ok);
    EXPECT_EQ(node.udp_port(), 0U);
    ASSERT_EQ(host.connect_and_start("127.0.0.1", node.tcp_port()), odx::Status::Ok);
    EXPECT_EQ(host.udp_port(), 0U);
    EXPECT_FALSE(host.has_udp_peer());

    ASSERT_EQ(host.param_set("kp", 9.5F), odx::Status::Ok);
    float kp_out = 0.0F;
    ASSERT_EQ(host.param_get("kp", kp_out), odx::Status::Ok);
    EXPECT_NEAR(kp_out, 9.5F, 1e-4F);
    ASSERT_EQ(host.cmd("cal", 33), odx::Status::Ok);
    EXPECT_EQ(cmd_val.load(std::memory_order_acquire), 33);
    ASSERT_EQ(node.stream("temp", 44.5F), odx::Status::Ok);
    ASSERT_EQ(node.log(odx::LogLevel::Info, "tcp unified"), odx::Status::Ok);

    auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
    while ((!got_s.load(std::memory_order_acquire) || !got_l.load(std::memory_order_acquire)) &&
           (std::chrono::steady_clock::now() < dl)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_TRUE(got_s.load(std::memory_order_acquire));
    EXPECT_TRUE(got_l.load(std::memory_order_acquire));

    host.stop();
    node.stop();
}

TEST(SocketLinkConc, IdleTcpOnlyListenerWithPeriodicStreamEmitsZeroErrors) {
    odx::SocketLinkOptions opts{};
    opts.enable_udp = false;
    opts.max_frame_size = 256U;

    odx::SocketLink node(1U, 0x5201U, opts);
    odx::SocketLink host(2U, 0x5202U, opts);
    std::atomic<int> err_cnt{0};
    std::atomic<int64_t> cmd_val{0};
    std::atomic<bool> got_stream{false};
    node.on_comm_error([&](odx::Status) { err_cnt.fetch_add(1, std::memory_order_relaxed); });
    ASSERT_EQ(node.stream_reg<float>(2U, "temp", 5U, 27.5F), odx::Status::Ok);
    ASSERT_EQ(node.cmd_bind(3U, "cal",
                            [&](int64_t a) {
                                cmd_val.store(a, std::memory_order_release);
                                return odx::Status::Ok;
                            }),
              odx::Status::Ok);

    ASSERT_EQ(node.listen_and_start("127.0.0.1", 0U), odx::Status::Ok);
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    EXPECT_EQ(err_cnt.load(std::memory_order_acquire), 0);

    host.on_stream<float>("temp", [&](float v) {
        if (std::fabs(v - 27.5F) < 1e-4F) { got_stream.store(true, std::memory_order_release); }
    });
    ASSERT_EQ(host.connect_and_start("127.0.0.1", node.tcp_port()), odx::Status::Ok);
    EXPECT_EQ(host.cmd("cal", 42), odx::Status::Ok);
    EXPECT_EQ(cmd_val.load(std::memory_order_acquire), 42);
    auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
    while (!got_stream.load(std::memory_order_acquire) && (std::chrono::steady_clock::now() < dl)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_TRUE(got_stream.load(std::memory_order_acquire));
    EXPECT_EQ(err_cnt.load(std::memory_order_acquire), 0);

    host.stop();
    node.stop();
}

TEST(SocketLinkConc, CallbackStopAndAddressingParity) {
    odx::SocketLinkOptions opts{};
    opts.enable_udp = false;
    odx::SocketLink node(1U, 0x5301U, opts);
    odx::SocketLink host(2U, 0x5302U, opts);
    ASSERT_EQ(node.stream_reg<float>(2U, "temp", 5U, 12.5F), odx::Status::Ok);
    EXPECT_EQ(node.set_kind_unit(2U, odx::LinkKind::Stream, odx::Unit::Celsius), odx::Status::Ok);
    ASSERT_EQ(node.listen_and_start("127.0.0.1", 0U), odx::Status::Ok);
    std::atomic<bool> stopped_in_cb{false};
    host.on_stream<float>("temp", [&](float) {
        host.stop();
        stopped_in_cb.store(true, std::memory_order_release);
    });
    host.set_dst_node_id(1U);
    EXPECT_EQ(host.dst_node_id(), 1U);
    host.select_peer(1U);
    EXPECT_EQ(host.dgram_packets_lost(), 0ULL);
    ASSERT_EQ(host.connect_and_start("127.0.0.1", node.tcp_port()), odx::Status::Ok);
    auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
    while (!stopped_in_cb.load(std::memory_order_acquire) && (std::chrono::steady_clock::now() < dl)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_TRUE(stopped_in_cb.load(std::memory_order_acquire));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    host.stop();
    node.stop();
}

} /* namespace */
