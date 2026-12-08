/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include "mock_io.h"
#include "ordatrix/ordatrix.hpp"

#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct LinkCapture {
    bool reject_write{false};
    uint16_t reject_id{0U};
    uint32_t changed_calls{0U};
    uint16_t last_changed_id{0U};
    uint32_t stream_calls{0U};
    uint16_t last_stream_id{0U};
    uint32_t last_stream_tick{0U};
    odx_link_val_t last_stream_val{};
    uint32_t log_calls{0U};
    odx::LogLevel last_log_lvl{odx::LogLevel::Trace};
    uint32_t last_log_tick{0U};
    std::string last_log_text{};
    uint32_t hello_dgram_calls{0U};
    uint16_t last_hello_dgram_port{0U};
    uint32_t reboot_calls{0U};
    uint16_t reboot_nid{0U};
    uint32_t err_calls{0U};
    odx::Status last_err{odx::Status::Ok};

    odx::Status on_param_write(uint16_t id, const odx_link_val_t &) {
        if (reject_write && (id == reject_id)) { return odx::Status::Rejected; }
        return odx::Status::Ok;
    }

    void on_param_changed(uint16_t id, const odx_link_val_t &) {
        changed_calls++;
        last_changed_id = id;
    }

    void on_stream(uint16_t id, uint32_t tick_ms, const odx_link_val_t &v) {
        stream_calls++;
        last_stream_id = id;
        last_stream_tick = tick_ms;
        last_stream_val = v;
    }

    void on_log(odx::LogLevel lvl, uint32_t tick_ms, std::string_view text) {
        log_calls++;
        last_log_lvl = lvl;
        last_log_tick = tick_ms;
        last_log_text.assign(text);
    }

    void on_hello_ep(uint16_t port) {
        hello_dgram_calls++;
        last_hello_dgram_port = port;
    }

    void on_peer_reboot(uint16_t nid, uint32_t, uint32_t) {
        reboot_calls++;
        reboot_nid = nid;
    }

    void on_comm_error(odx::Status err, const odx_hdr_t *) {
        err_calls++;
        last_err = err;
    }
};

struct MinimalErrHandler {
    uint32_t err_calls{0U};
    odx::Status last_err{odx::Status::Ok};
    void on_comm_error(odx::Status err) {
        err_calls++;
        last_err = err;
    }
};

template <typename LinkA, typename LinkB> void pump_both(odx_mock_bus_t &bus, LinkA &node, LinkB &host) {
    uint8_t ubuf[ODX_DEFAULT_FRAME_SIZE + 16U]{};
    uint8_t tbuf[4096U]{};
    for (int iter = 0; iter < 16; ++iter) {
        (void)node.poll(bus.now_ms);
        (void)host.poll(bus.now_ms);
        bool prog = false;
        uint16_t ulen = 0U;
        while (odx_mock_dgram_pop(&bus.dgram_a_to_b, ubuf, &ulen)) {
            EXPECT_EQ(host.feed_dgram(std::span<const uint8_t>(ubuf, ulen), bus.now_ms), odx::Status::Ok);
            prog = true;
        }
        while (odx_mock_dgram_pop(&bus.dgram_b_to_a, ubuf, &ulen)) {
            EXPECT_EQ(node.feed_dgram(std::span<const uint8_t>(ubuf, ulen), bus.now_ms), odx::Status::Ok);
            prog = true;
        }
        size_t tn1 = odx_mock_pipe_pop(&bus.pipe_a_to_b, tbuf, sizeof(tbuf));
        if (tn1 > 0U) {
            EXPECT_EQ(host.feed_bytes(std::span<const uint8_t>(tbuf, tn1)), odx::Status::Ok);
            prog = true;
        }
        size_t tn2 = odx_mock_pipe_pop(&bus.pipe_b_to_a, tbuf, sizeof(tbuf));
        if (tn2 > 0U) {
            EXPECT_EQ(node.feed_bytes(std::span<const uint8_t>(tbuf, tn2)), odx::Status::Ok);
            prog = true;
        }
        if (!prog) { break; }
    }
}

TEST(CppLink, ValueTraitsAndCopyName) {
    {
        auto b = odx::LinkValueTraits<bool>::box(true);
        bool ob = false;
        EXPECT_EQ(odx::LinkValueTraits<bool>::unbox(b, ob), odx::Status::Ok);
        EXPECT_TRUE(ob);
        int32_t wrong = 0;
        EXPECT_EQ(odx::LinkValueTraits<int32_t>::unbox(b, wrong), odx::Status::CborType);
        EXPECT_EQ(odx::LinkValueTraits<bool>::unbox(odx::LinkValueTraits<int32_t>::box(7), ob), odx::Status::CborType);
    }
    {
        int32_t oi32 = 0;
        EXPECT_EQ(odx::LinkValueTraits<int32_t>::unbox(odx::LinkValueTraits<int32_t>::box(-42), oi32), odx::Status::Ok);
        EXPECT_EQ(oi32, -42);

        uint32_t ou32 = 0U;
        EXPECT_EQ(odx::LinkValueTraits<uint32_t>::unbox(odx::LinkValueTraits<uint32_t>::box(99U), ou32),
                  odx::Status::Ok);
        EXPECT_EQ(ou32, 99U);

        int64_t oi64 = 0;
        EXPECT_EQ(odx::LinkValueTraits<int64_t>::unbox(odx::LinkValueTraits<int64_t>::box(-123456), oi64),
                  odx::Status::Ok);
        EXPECT_EQ(oi64, -123456);

        uint64_t ou64 = 0U;
        EXPECT_EQ(odx::LinkValueTraits<uint64_t>::unbox(odx::LinkValueTraits<uint64_t>::box(789U), ou64),
                  odx::Status::Ok);
        EXPECT_EQ(ou64, 789U);

        float of32 = 0.0F;
        EXPECT_EQ(odx::LinkValueTraits<float>::unbox(odx::LinkValueTraits<float>::box(3.5F), of32), odx::Status::Ok);
        EXPECT_FLOAT_EQ(of32, 3.5F);

        double of64 = 0.0;
        EXPECT_EQ(odx::LinkValueTraits<double>::unbox(odx::LinkValueTraits<double>::box(-8.25), of64), odx::Status::Ok);
        EXPECT_DOUBLE_EQ(of64, -8.25);
    }

    char dst[ODX_LINK_NAME_MAX]{};
    EXPECT_TRUE(odx::detail::copy_link_name("", dst));
    EXPECT_EQ(dst[0], '\0');
    EXPECT_TRUE(odx::detail::copy_link_name("kp_gain", dst));
    EXPECT_STREQ(dst, "kp_gain");
    std::string too_long(ODX_LINK_NAME_MAX, 'x');
    EXPECT_FALSE(odx::detail::copy_link_name(too_long, dst));
}

TEST(CppLink, DgramOnlyPipeOnlyAndDefaultInitGuards) {
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);

    MinimalErrHandler eh{};
    odx::Link<8U, 8U> dgram_only{};
    ASSERT_EQ(dgram_only.init_dgram(bus.dgram_io_a, &bus.ctx_a, eh, 1U, 0x1010U, 2U, 5000U), odx::Status::Ok);
    EXPECT_EQ(dgram_only.pipe_tx_queued(), 0U);
    EXPECT_FALSE(dgram_only.txn_busy());
    EXPECT_FALSE(dgram_only.schema_busy());

    std::vector<uint8_t> huge(70000U, 0U);
    EXPECT_EQ(dgram_only.feed_dgram(huge, 0U), odx::Status::BadLength);
    uint8_t junk[32]{0x55U};
    EXPECT_NE(dgram_only.feed_dgram(junk, 0U), odx::Status::Ok);
    EXPECT_GE(eh.err_calls, 1U);

    LinkCapture cap{};
    odx::Link<8U, 8U> pipe_only{};
    ASSERT_EQ(pipe_only.init_pipe(bus.pipe_io_b, &bus.ctx_b, cap, 2U, 0x2020U, 1U), odx::Status::Ok);
    pipe_only.set_local_dgram_ep(41111U);
    pipe_only.set_expected_node_id(1U);
    EXPECT_EQ(pipe_only.raw()->cfg.local_dgram_ep, 41111U);
    EXPECT_EQ(pipe_only.dgram_packets_lost(), 0U);
    EXPECT_EQ(pipe_only.remote_dgram_ep(), 0U);

    odx::Link<8U, 8U> def_link{};
    ASSERT_EQ(def_link.init(bus.dgram_io_a, &bus.ctx_a, bus.pipe_io_a, &bus.ctx_a, 3U, 0x3030U), odx::Status::Ok);
}

TEST(CppLink, ParamsStreamsLogsDiscoveryAndSbo) {
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);

    LinkCapture ncap{};
    LinkCapture hcap{};
    odx::Link<80U, 16U> node{};
    odx::Link<16U, 32U> host{};

    ASSERT_EQ(node.init(bus.dgram_io_a, &bus.ctx_a, bus.pipe_io_a, &bus.ctx_a, ncap, 1U, 0x1111U, 2U, 41001U),
              odx::Status::Ok);
    ASSERT_EQ(host.init(bus.dgram_io_b, &bus.ctx_b, bus.pipe_io_b, &bus.ctx_b, hcap, 2U, 0x2222U, 1U, 42002U),
              odx::Status::Ok);

    int32_t mode = 1;
    uint32_t limit = 100U;
    float kp = 1.5F;
    double trim = 0.25;
    float bound_curr = 2.0F;
    float rx_temp = 0.0F;

    EXPECT_EQ(node.param<int32_t>(1U, "ro_mode", mode, odx::Access::ReadOnly), odx::Status::Ok);
    EXPECT_EQ(node.param<uint32_t>(2U, "rw_limit", &limit, 10U, 500U, odx::Access::ReadWrite), odx::Status::Ok);
    EXPECT_EQ(node.param<float>(3U, "sbo_kp", &kp, 0.0F, 10.0F, odx::Access::ReadWriteSbo), odx::Status::Ok);
    EXPECT_EQ(node.param<double>(4U, "trim", &trim, odx::Access::ReadWrite), odx::Status::Ok);
    EXPECT_EQ(node.param<bool>(5U, "internal_en", odx::Access::ReadWrite), odx::Status::Ok);
    EXPECT_EQ(node.stream_bind<float>(15U, "curr", bound_curr, 25U), odx::Status::Ok);
    EXPECT_EQ(host.stream_bind_rx<float>(10U, "rx_temp", rx_temp), odx::Status::Ok);

    std::string bad_name(ODX_LINK_NAME_MAX, 'z');
    EXPECT_EQ(node.param<int32_t>(6U, bad_name), odx::Status::InvalidArg);
    EXPECT_EQ(node.stream_bind<float>(16U, bad_name, bound_curr, 0U), odx::Status::InvalidArg);
    EXPECT_EQ(host.stream_bind_rx<float>(11U, bad_name, rx_temp), odx::Status::InvalidArg);
    EXPECT_EQ(node.cmd(1U, bad_name, [](void *, int64_t) -> odx_status_t { return ODX_OK; }), odx::Status::InvalidArg);

    int64_t last_cmd_arg = 0;
    auto sbo_cmd = [&](int64_t arg) -> odx::Status {
        last_cmd_arg = arg;
        return (arg == -99) ? odx::Status::Rejected : odx::Status::Ok;
    };
    EXPECT_EQ(node.cmd(1U, "dup_id", sbo_cmd, odx::Access::ReadWrite), odx::Status::InvalidArg);
    EXPECT_EQ(node.cmd(20U, "calibrate", sbo_cmd, odx::Access::ReadWriteSbo), odx::Status::Ok);

    for (uint16_t i = 0U; i < 45U; ++i) {
        std::string nm = "p_" + std::to_string(i);
        ASSERT_EQ(node.param<int32_t>(static_cast<uint16_t>(100U + i), nm, odx::Access::ReadOnly), odx::Status::Ok);
    }
    EXPECT_EQ(node.entry_count(), 52U);
    EXPECT_EQ(node.pub_count(), 52U);

    EXPECT_EQ(node.stream<float>(10U, 42.5F, 100U), odx::Status::Ok);
    EXPECT_EQ(node.stream_flush(), odx::Status::Ok);
    pump_both(bus, node, host);
    EXPECT_FLOAT_EQ(rx_temp, 42.5F);

    float got_f = 0.0F;
    uint32_t got_tick = 0U;
    EXPECT_EQ(host.stream_last<float>(10U, got_f, &got_tick), odx::Status::Ok);
    EXPECT_FLOAT_EQ(got_f, 42.5F);
    EXPECT_EQ(got_tick, 100U);

    double got_d = 0.0;
    EXPECT_EQ(host.stream_last<double>(10U, got_d), odx::Status::CborType);
    EXPECT_EQ(host.stream_last_convert<double>(10U, got_d), odx::Status::Ok);
    EXPECT_DOUBLE_EQ(got_d, 42.5);
    bool got_b = false;
    EXPECT_EQ(host.stream_last_convert<bool>(10U, got_b), odx::Status::CborType);
    EXPECT_EQ(host.stream_last_convert<double>(999U, got_d), odx::Status::SchemaUnknown);

    std::string over_log(ODX_LINK_LOG_MAX_TEXT + 1U, 'A');
    EXPECT_EQ(node.log(odx::LogLevel::Warn, over_log), odx::Status::MtuExceeded);
    EXPECT_EQ(node.log(odx::LogLevel::Warn, "ReadyW"), odx::Status::Ok);
    EXPECT_EQ(node.log_at(odx::LogLevel::Info, 555U, "Ready"), odx::Status::Ok);
    pump_both(bus, node, host);
    EXPECT_EQ(hcap.log_calls, 2U);
    EXPECT_EQ(hcap.last_log_lvl, odx::LogLevel::Info);
    EXPECT_EQ(hcap.last_log_tick, 555U);
    EXPECT_EQ(hcap.last_log_text, "Ready");

    bool hello_done = false;
    odx::LinkHelloInfo hinfo{};
    ASSERT_EQ(host.hello_req_async(500U,
                                   [&](odx::Status st, const odx::LinkHelloInfo &inf) {
                                       EXPECT_EQ(st, odx::Status::Ok);
                                       hello_done = true;
                                       hinfo = inf;
                                   }),
              odx::Status::Ok);
    EXPECT_TRUE(host.schema_busy());
    EXPECT_EQ(host.hello_req_async(500U, [&](odx::Status, const odx::LinkHelloInfo &) {}), odx::Status::TxBusy);
    pump_both(bus, node, host);
    EXPECT_TRUE(hello_done);
    EXPECT_EQ(hinfo.node_id, 1U);
    EXPECT_EQ(hinfo.dgram_ep, 41001U);
    EXPECT_EQ(hinfo.catalog_count, 52U);

    bool hdgram_done = false;
    ASSERT_EQ(host.send_hello_ep(42002U, 500U,
                                 [&](const odx::CmdResult &r) {
                                     EXPECT_TRUE(r.ok());
                                     hdgram_done = true;
                                 }),
              odx::Status::Ok);
    EXPECT_TRUE(host.txn_busy());
    EXPECT_EQ(host.cmd_send(1U, 0, false, 500U, [](const odx::CmdResult &) {}), odx::Status::TxBusy);
    pump_both(bus, node, host);
    EXPECT_TRUE(hdgram_done);
    EXPECT_EQ(ncap.hello_dgram_calls, 1U);
    EXPECT_EQ(ncap.last_hello_dgram_port, 42002U);

    std::vector<odx_link_remote_item_t> items{};
    uint16_t cursor = 0U;
    for (int page = 0; page < 10; ++page) {
        bool bdone = false;
        uint16_t btotal = 0U;
        uint16_t bnext = 0U;
        ASSERT_EQ(host.browse_async(
                      cursor, 500U, [&](const odx_link_remote_item_t &it) { items.push_back(it); },
                      [&](odx::Status st, uint16_t tot, uint16_t nxt) {
                          EXPECT_EQ(st, odx::Status::Ok);
                          bdone = true;
                          btotal = tot;
                          bnext = nxt;
                      }),
                  odx::Status::Ok);
        pump_both(bus, node, host);
        EXPECT_TRUE(bdone);
        if (bnext >= btotal) { break; }
        cursor = bnext;
    }
    EXPECT_EQ(items.size(), 52U);

    /* Bypass SBO -> NACK SboNotArmed; SBO write -> Ok */
    odx::CmdResult cr{};
    ASSERT_EQ(host.param_set<float>(3U, 4.5F, false, 500U, [&](const odx::CmdResult &r) { cr = r; }), odx::Status::Ok);
    pump_both(bus, node, host);
    EXPECT_EQ(cr.status, odx::Status::SboNotArmed);

    ASSERT_EQ(host.param_set<float>(3U, 4.5F, true, 500U, [&](const odx::CmdResult &r) { cr = r; }), odx::Status::Ok);
    pump_both(bus, node, host);
    EXPECT_TRUE(cr.ok());
    EXPECT_FLOAT_EQ(kp, 4.5F);
    EXPECT_EQ(ncap.changed_calls, 1U);

    bool pget_done = false;
    double pget_val = 0.0;
    ASSERT_EQ(host.param_get_async(3U, 500U,
                                   [&](odx::Status st, uint16_t id, const odx_link_val_t *v) {
                                       pget_done = true;
                                       EXPECT_EQ(st, odx::Status::Ok);
                                       EXPECT_EQ(id, 3U);
                                       ASSERT_NE(v, nullptr);
                                       pget_val = v->v.f64;
                                   }),
              odx::Status::Ok);
    pump_both(bus, node, host);
    EXPECT_TRUE(pget_done);
    EXPECT_NEAR(pget_val, 4.5, 0.001);

    ASSERT_EQ(host.cmd_send(20U, 77, true, 500U, [&](const odx::CmdResult &r) { cr = r; }), odx::Status::Ok);
    pump_both(bus, node, host);
    EXPECT_TRUE(cr.ok());
    EXPECT_EQ(last_cmd_arg, 77);

    /* Custom on_param_write reject & cancel_pending_schema */
    ncap.reject_write = true;
    ncap.reject_id = 4U;
    ASSERT_EQ(host.param_set<double>(4U, 9.0, false, 500U, [&](const odx::CmdResult &r) { cr = r; }), odx::Status::Ok);
    pump_both(bus, node, host);
    EXPECT_EQ(cr.status, odx::Status::Rejected);

    bool cancelled = false;
    odx::Status cancel_st = odx::Status::Ok;
    ASSERT_EQ(host.param_get_async(3U, 500U,
                                   [&](odx::Status st, uint16_t, const odx_link_val_t *) {
                                       cancelled = true;
                                       cancel_st = st;
                                   }),
              odx::Status::Ok);
    host.cancel_pending_schema(odx::Status::Timeout);
    EXPECT_TRUE(cancelled);
    EXPECT_EQ(cancel_st, odx::Status::Timeout);
}

TEST(CppLink, FailureGuardsBusyAndRebootCallbacks) {
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);

    LinkCapture hcap{};
    odx::Link<16U, 8U> ulink{};
    ASSERT_EQ(ulink.init_dgram(bus.dgram_io_a, &bus.ctx_a, hcap, 2U, 0x2222U, 1U), odx::Status::Ok);
    EXPECT_EQ(ulink.param_set<int32_t>(1U, 1, false, 100U, [](const odx::CmdResult &) {}), odx::Status::InvalidArg);
    EXPECT_EQ(ulink.cmd_send(1U, 0, false, 100U, [](const odx::CmdResult &) {}), odx::Status::InvalidArg);
    EXPECT_EQ(ulink.send_hello_ep(123U, 100U, [](const odx::CmdResult &) {}), odx::Status::InvalidArg);
    EXPECT_EQ(ulink.param_get_async(1U, 100U, [](odx::Status, uint16_t, const odx_link_val_t *) {}),
              odx::Status::InvalidArg);
    EXPECT_EQ(ulink.hello_req_async(100U, [](odx::Status, const odx::LinkHelloInfo &) {}), odx::Status::InvalidArg);
    EXPECT_EQ(ulink.browse_async(
                  0U, 100U, [](const odx_link_remote_item_t &) {}, [](odx::Status, uint16_t, uint16_t) {}),
              odx::Status::InvalidArg);

    odx::Link<16U, 8U> link{};
    ASSERT_EQ(link.init(bus.dgram_io_b, &bus.ctx_b, bus.pipe_io_b, &bus.ctx_b, hcap, 2U, 0x2222U, 1U), odx::Status::Ok);
    ASSERT_EQ(link.param_get_async(1U, 100U, [](odx::Status, uint16_t, const odx_link_val_t *) {}), odx::Status::Ok);
    EXPECT_EQ(link.param_get_async(1U, 100U, [](odx::Status, uint16_t, const odx_link_val_t *) {}),
              odx::Status::TxBusy);
    EXPECT_EQ(link.browse_async(
                  0U, 100U, [](const odx_link_remote_item_t &) {}, [](odx::Status, uint16_t, uint16_t) {}),
              odx::Status::TxBusy);
    link.cancel_pending_schema(odx::Status::Io);

    /* Trigger peer_reboot via PIPE heartbeats with changing boot_id */
    uint8_t fbuf[ODX_DEFAULT_FRAME_SIZE]{};
    uint16_t flen = 0U;
    odx_hdr_t hb{ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_HEARTBEAT, 1U, 0U, 111U, 1U, 0U, 0U, 0U};
    ASSERT_EQ(odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &hb, nullptr, fbuf, sizeof(fbuf), &flen, nullptr), ODX_OK);
    ASSERT_EQ(link.feed_bytes(std::span<const uint8_t>(fbuf, flen)), odx::Status::Ok);
    hb.boot_id = 222U;
    ASSERT_EQ(odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &hb, nullptr, fbuf, sizeof(fbuf), &flen, nullptr), ODX_OK);
    ASSERT_EQ(link.feed_bytes(std::span<const uint8_t>(fbuf, flen)), odx::Status::Ok);
    EXPECT_EQ(hcap.reboot_calls, 1U);
    EXPECT_EQ(hcap.reboot_nid, 1U);

    /* send_hello_ep busy + NoopLinkHandler full callback defaults */
    ASSERT_EQ(link.send_hello_ep(5000U, 500U, [](const odx::CmdResult &) {}), odx::Status::Ok);
    EXPECT_EQ(link.send_hello_ep(5000U, 500U, [](const odx::CmdResult &) {}), odx::Status::TxBusy);

    odx::Link<8U, 8U> def_a{};
    odx::Link<8U, 8U> def_b{};
    ASSERT_EQ(def_a.init(bus.dgram_io_a, &bus.ctx_a, bus.pipe_io_a, &bus.ctx_a, 1U, 0x1111U, 2U, 41001U),
              odx::Status::Ok);
    ASSERT_EQ(def_b.init(bus.dgram_io_b, &bus.ctx_b, bus.pipe_io_b, &bus.ctx_b, 2U, 0x2222U, 1U, 42002U),
              odx::Status::Ok);
    float kp_noop = 1.0F;
    ASSERT_EQ(def_a.param<float>(1U, "kp", kp_noop, odx::Access::ReadWrite), odx::Status::Ok);
    ASSERT_EQ(def_a.stream<float>(10U, 2.0F, 1U), odx::Status::Ok);
    ASSERT_EQ(def_a.stream_flush(), odx::Status::Ok);
    ASSERT_EQ(def_a.log(odx::LogLevel::Info, "noop"), odx::Status::Ok);
    ASSERT_EQ(def_b.send_hello_ep(42002U, 200U, [](const odx::CmdResult &) {}), odx::Status::Ok);
    pump_both(bus, def_a, def_b);
    ASSERT_EQ(def_b.param_set<float>(1U, 3.0F, false, 200U, [](const odx::CmdResult &) {}), odx::Status::Ok);
    pump_both(bus, def_a, def_b);
    EXPECT_FLOAT_EQ(kp_noop, 3.0F);
}

} /* namespace */
