/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <string>

extern "C" {
#include "mock_io.h"
}
#include "ordatrix/ordatrix.hpp"

namespace {

int32_t g_pipe_rc_cpp = 0;

int32_t failing_send_pipe(void *ctx, const uint8_t *data, uint16_t len) {
    (void)ctx;
    (void)data;
    return (g_pipe_rc_cpp < 0) ? g_pipe_rc_cpp : static_cast<int32_t>(len);
}

int32_t ok_send_dgram(void *ctx, const uint8_t *frame, uint16_t len) {
    (void)ctx;
    (void)frame;
    return static_cast<int32_t>(len);
}

uint32_t fixed_tick(void *ctx) {
    (void)ctx;
    return 100U;
}

} // namespace

TEST(CppLinkEdge, DgramOnlyInitFeedOverflowEmptyLogAndStreamLastErrors) {
    odx::Link<4U, 4U> dgram_only;
    odx::NoopLinkHandler noop{};
    odx_dgram_io_t uio{ok_send_dgram, fixed_tick, nullptr};
    ASSERT_EQ(dgram_only.init_dgram(uio, nullptr, noop, 1U, 0x1010U), odx::Status::Ok);
    EXPECT_FALSE(dgram_only.txn_busy());
    EXPECT_FALSE(dgram_only.schema_busy());
    EXPECT_EQ(dgram_only.pipe_tx_queued(), 0U);
    EXPECT_EQ(dgram_only.poll(100U), odx::Status::Ok);

    static const uint8_t dummy_byte = 0U;
    std::span<const uint8_t> oversized(&dummy_byte, 65536U);
    EXPECT_EQ(dgram_only.feed_dgram(oversized, 100U), odx::Status::BadLength);

    EXPECT_EQ(dgram_only.log(odx::LogLevel::Info, ""), odx::Status::Ok);
    std::string long_msg(ODX_LINK_LOG_MAX_TEXT + 5U, 'a');
    EXPECT_EQ(dgram_only.log(odx::LogLevel::Info, long_msg), odx::Status::MtuExceeded);
    EXPECT_EQ(dgram_only.log(odx::LogLevel::Info, std::string_view("hello", 5U)), odx::Status::Ok);
    int32_t bounded = 5;
    EXPECT_EQ(dgram_only.param(6U, "bounded", bounded, int32_t{0}, int32_t{10}), odx::Status::Ok);
    std::string long_name(ODX_LINK_NAME_MAX + 2U, 'n');
    EXPECT_EQ(dgram_only.param(7U, long_name, bounded), odx::Status::InvalidArg);

    float fv = 0.0f;
    int32_t iv = 0;
    EXPECT_EQ(dgram_only.stream_last<float>(1U, fv), odx::Status::SchemaUnknown);
    EXPECT_EQ(dgram_only.stream_last_convert<int32_t>(1U, iv), odx::Status::SchemaUnknown);

    // Inject a cached sample to cover stream_last / stream_last_convert unboxing error & success
    odx_link_t *raw = dgram_only.raw();
    uint8_t pl[24]{};
    odx_le_write_u16(&pl[0], 12U);
    odx_le_write_u16(&pl[2], 1U);
    odx_le_write_u32(&pl[4], 0U);
    odx_le_write_u32(&pl[8], 100U);
    odx_le_write_u16(&pl[12], 5U);
    pl[14] = ODX_VAL_I64;
    pl[15] = 0U;
    odx_le_write_i64(&pl[16], 42);
    odx_hdr_t uh{};
    uh.magic = ODX_FRAME_MAGIC;
    uh.proto_ver = ODX_PROTO_VERSION;
    uh.msg_type = ODX_MSG_TELEMETRY_BATCH;
    uh.node_id = 2U;
    uh.boot_id = 0x22U;
    uh.seq_or_req_id = 1U;
    uh.tick_ms = 100U;
    uh.schema_or_cmd = ODX_LINK_SCHEMA_STREAM;
    uh.payload_len = 24U;
    uint8_t uf[ODX_DEFAULT_FRAME_SIZE]{};
    uint16_t ufl = 0U;
    ASSERT_EQ(odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &uh, pl, uf, sizeof(uf), &ufl, nullptr), ODX_OK);
    ASSERT_EQ(dgram_only.feed_dgram(std::span<const uint8_t>(uf, ufl), 100U), odx::Status::Ok);

    EXPECT_EQ(dgram_only.stream_last<float>(5U, fv), odx::Status::CborType);
    EXPECT_EQ(dgram_only.stream_last_convert<int32_t>(5U, iv), odx::Status::Ok);
    EXPECT_EQ(iv, 42);
    // Out-of-range i64 -> overflow in val_convert for int32_t
    raw->cfg.rx_cache[0].value.v.i64 = INT64_MAX;
    EXPECT_EQ(dgram_only.stream_last_convert<int32_t>(5U, iv), odx::Status::Rejected);
}

TEST(CppLinkEdge, SendFailuresBrowseBusyAndNullHelloCancellation) {
    odx::Link<8U, 4U> link;
    odx_dgram_io_t uio{ok_send_dgram, fixed_tick, nullptr};
    odx_pipe_io_t tio{failing_send_pipe, fixed_tick, nullptr};
    g_pipe_rc_cpp = ODX_ERR_IO;
    ASSERT_EQ(link.init(uio, nullptr, tio, nullptr, 1U, 0x2020U), odx::Status::Ok);

    EXPECT_EQ(link.param_set(1U, int32_t{7}, false, 100U, [](const odx::CmdResult &) {}), odx::Status::Io);
    EXPECT_EQ(link.cmd_send(20U, 1, false, 100U, [](const odx::CmdResult &) {}), odx::Status::Io);
    EXPECT_EQ(link.send_hello_ep(5000U, 100U, [](const odx::CmdResult &) {}), odx::Status::Io);
    EXPECT_EQ(link.param_get_async(1U, 100U, [](odx::Status, uint16_t, const odx_link_val_t *) {}), odx::Status::Io);
    EXPECT_EQ(link.hello_req_async(100U, [](odx::Status, const odx::LinkHelloInfo &) {}), odx::Status::Io);
    EXPECT_EQ(link.browse_async(
                  0U, 100U, [](const odx_link_remote_item_t &) {}, [](odx::Status, uint16_t, uint16_t) {}),
              odx::Status::Io);

    // Succeeding send + busy cmd/browse + null hello_req cancellation + empty browse response
    g_pipe_rc_cpp = 0;
    EXPECT_EQ(link.cmd_send(20U, 0, false, 100U, [](const odx::CmdResult &) {}), odx::Status::Ok);
    EXPECT_TRUE(link.txn_busy());
    EXPECT_EQ(link.cmd_send(20U, 0, false, 100U, [](const odx::CmdResult &) {}), odx::Status::TxBusy);
    odx_session_cancel_txn(&link.raw()->session);
    bool hello_called = false;
    odx::Status hello_st = odx::Status::Ok;
    ASSERT_EQ(link.hello_req_async(100U,
                                   [&](odx::Status st, const odx::LinkHelloInfo &info) {
                                       hello_called = true;
                                       hello_st = st;
                                       EXPECT_EQ(info.node_id, 0U);
                                   }),
              odx::Status::Ok);
    EXPECT_TRUE(link.schema_busy());
    EXPECT_EQ(link.browse_async(
                  0U, 100U, [](const odx_link_remote_item_t &) {}, [](odx::Status, uint16_t, uint16_t) {}),
              odx::Status::TxBusy);
    link.cancel_pending_schema(odx::Status::Timeout);
    EXPECT_TRUE(hello_called);
    EXPECT_EQ(hello_st, odx::Status::Timeout);

    link.raw()->session.pending_req.active = false;
    uint16_t items_seen = 0U;
    bool browse_done = false;
    ASSERT_EQ(link.browse_async(
                  0U, 100U, [&](const odx_link_remote_item_t &) { items_seen++; },
                  [&](odx::Status st, uint16_t tot, uint16_t) {
                      browse_done = true;
                      EXPECT_EQ(st, odx::Status::Ok);
                      EXPECT_EQ(tot, 0U);
                  }),
              odx::Status::Ok);
    link.raw()->session.pending_req.active = false;
    uint8_t cbuf[32]{};
    odx_cbor_enc_t enc{};
    odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&enc, 3U);
    odx_cbor_enc_cstr(&enc, "total");
    odx_cbor_enc_uint(&enc, 0U);
    odx_cbor_enc_cstr(&enc, "next");
    odx_cbor_enc_uint(&enc, 0U);
    odx_cbor_enc_cstr(&enc, "items");
    odx_cbor_enc_array(&enc, 0U);
    odx_hdr_t rh{};
    rh.magic = ODX_FRAME_MAGIC;
    rh.proto_ver = ODX_PROTO_VERSION;
    rh.msg_type = ODX_MSG_SCHEMA_RESP;
    rh.flags = ODX_FLAG_IS_RESPONSE;
    rh.seq_or_req_id = link.raw()->pending_schema_req_id;
    rh.schema_or_cmd = ODX_LINK_SYS_BROWSE_MASK;
    rh.payload_len = static_cast<uint16_t>(odx_cbor_enc_size(&enc));
    link.raw()->pipe_cbs.on_schema_resp(link.raw(), &rh, cbuf, rh.payload_len);
    EXPECT_TRUE(browse_done);
    EXPECT_EQ(items_seen, 0U);
}

TEST(CppLinkEdge, UnifiedModeAndAdaptiveSessionDgramWrappers) {
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);

    struct UnifiedHandler {
        bool got_stream{false};
        float val{0.0F};
        void on_stream(uint16_t id, uint32_t, const odx_link_val_t &v) {
            if ((id == 10U) && (v.type == ODX_VAL_F32)) {
                got_stream = true;
                val = v.v.f32;
            }
        }
    } node_h, host_h;

    odx::Link<8U, 4U, 512U, 256U> node;
    odx::Link<8U, 4U, 512U, 256U> host;
    ASSERT_EQ(node.init_unified(bus.pipe_io_a, &bus.ctx_a, node_h, 1U, 0x1111U, ODX_NODE_ID_ANY, 500U, 0U, 0U, 200U,
                                500U, 0U, 0U, 256U),
              odx::Status::Ok);
    ASSERT_EQ(host.init_unified(bus.pipe_io_b, &bus.ctx_b, 2U, 0x2222U, ODX_NODE_ID_ANY, 256U), odx::Status::Ok);
    ASSERT_EQ(
        host.init_unified(bus.pipe_io_b, &bus.ctx_b, host_h, 2U, 0x2222U, 1U, 500U, 0U, 0U, 200U, 500U, 0U, 0U, 256U),
        odx::Status::Ok);

    EXPECT_TRUE(node.unified_mode());
    EXPECT_TRUE(host.unified_mode());
    EXPECT_EQ(node.pipe_tx_queued(), 0U);
    EXPECT_EQ(node.dgram_packets_lost(), 0U);
    EXPECT_EQ(node.remote_dgram_ep(), 0U);
    node.set_local_dgram_ep(0U);

    static const uint8_t dummy_byte = 0U;
    std::span<const uint8_t> oversized(&dummy_byte, 65536U);
    EXPECT_EQ(host.feed_dgram(oversized, 10U), odx::Status::BadLength);

    bool hello_done = false;
    EXPECT_EQ(
        host.send_hello_ep(0U, 200U, [&](const odx::CmdResult &res) { hello_done = (res.status == odx::Status::Ok); }),
        odx::Status::Ok);

    ASSERT_EQ(node.stream(10U, 19.75F, 50U), odx::Status::Ok);
    ASSERT_EQ(node.stream_flush(), odx::Status::Ok);

    uint8_t wire[512]{};
    for (int i = 0; i < 8; ++i) {
        size_t n = odx_mock_pipe_pop(&bus.pipe_a_to_b, wire, sizeof(wire));
        if (n > 0U) { EXPECT_EQ(host.feed_pipe(std::span<const uint8_t>(wire, n)), odx::Status::Ok); }
        n = odx_mock_pipe_pop(&bus.pipe_b_to_a, wire, sizeof(wire));
        if (n > 0U) { EXPECT_EQ(node.feed_bytes(std::span<const uint8_t>(wire, n)), odx::Status::Ok); }
        EXPECT_EQ(node.poll(bus.now_ms), odx::Status::Ok);
        EXPECT_EQ(host.poll(bus.now_ms), odx::Status::Ok);
        odx_mock_bus_advance_ms(&bus, 2U);
    }
    EXPECT_TRUE(hello_done);
    EXPECT_TRUE(host_h.got_stream);
    EXPECT_NEAR(host_h.val, 19.75F, 1e-4F);

    /* Session & DgramTx/DgramRx wrappers with custom small max_frame_size */
    struct SimpleHandler {
        bool rx_ok{false};
        void on_telemetry(const odx_hdr_t &, std::span<const uint8_t> rec) { rx_ok = (rec.size() == 4U); }
    } sh;

    odx::Session<512U, 256U> sess;
    ASSERT_EQ(
        sess.init(bus.pipe_io_a, &bus.ctx_a, sh, 1U, 0x33U, ODX_NODE_ID_ANY, 200U, 500U, 0U, 0U, 256U, true, nullptr),
        odx::Status::Ok);
    EXPECT_EQ(sess.send_raw_frame(oversized), odx::Status::MtuExceeded);
    uint8_t raw_dgram[64]{};
    uint16_t raw_len = 0U;
    odx_hdr_t dh{
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_TELEMETRY_BATCH, 1U, ODX_FLAG_NONE, 0x33U, 1U, 10U, 1U, 4U};
    uint8_t pl4[4] = {1U, 2U, 3U, 4U};
    ASSERT_EQ(odx_frame_encode(ODX_CHANNEL_DGRAM, 256U, &dh, pl4, raw_dgram, sizeof(raw_dgram), &raw_len, nullptr),
              ODX_OK);
    EXPECT_EQ(sess.send_raw_frame(std::span<const uint8_t>(raw_dgram, raw_len)), odx::Status::Ok);

    odx::DgramTx dtx;
    odx::DgramRx<256U> drx;
    ASSERT_EQ(dtx.init(bus.dgram_io_a, &bus.ctx_a, 1U, 0x44U, 0U, 0U, 128U), odx::Status::Ok);
    ASSERT_EQ(drx.init(bus.dgram_io_b, sh, 1U, 0U, 128U), odx::Status::Ok);
    EXPECT_EQ(dtx.push(1U, 10U, oversized), odx::Status::MtuExceeded);
    EXPECT_EQ(drx.feed(oversized, 10U), odx::Status::MtuExceeded);
    ASSERT_EQ(dtx.push(1U, 10U, std::span<const uint8_t>(pl4, sizeof(pl4))), odx::Status::Ok);
    ASSERT_EQ(dtx.flush(), odx::Status::Ok);
    uint8_t dpkt[256]{};
    uint16_t dlen = 0U;
    ASSERT_TRUE(odx_mock_dgram_pop(&bus.dgram_a_to_b, dpkt, &dlen));
    EXPECT_LE(dlen, 128U);
    ASSERT_EQ(drx.feed(std::span<const uint8_t>(dpkt, dlen), 11U), odx::Status::Ok);
    EXPECT_TRUE(sh.rx_ok);
}

TEST(CppLinkEdge, GuardsLogBindRxAndConvertBranches) {
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);

    struct EmptyH {
        uint32_t rx_u32{0U};
    } eh;

    odx::Link<4U, 2U, 512U, 256U> lnk;
    ASSERT_EQ(lnk.init_unified(bus.pipe_io_a, &bus.ctx_a, eh, 1U, 0x55U, 2U, 500U, 0U, 0U, 200U, 500U, 0U, 0U, 256U),
              odx::Status::Ok);

    EXPECT_EQ(lnk.log_at(odx::LogLevel::Info, 10U, ""), odx::Status::Ok);
    char big_msg[ODX_LINK_LOG_MAX_TEXT + 4U]{};
    std::memset(big_msg, 'x', sizeof(big_msg));
    EXPECT_EQ(lnk.log(odx::LogLevel::Warn, std::string_view(big_msg, ODX_LINK_LOG_MAX_TEXT + 1U)),
              odx::Status::MtuExceeded);
    EXPECT_EQ(lnk.stream_bind_rx(1U, "this_stream_name_exceeds_thirty_two_chars_limit", eh.rx_u32),
              odx::Status::InvalidArg);
    EXPECT_EQ(lnk.stream_bind_rx(1U, "rx_u32", eh.rx_u32), odx::Status::Ok);

    uint32_t missing_u32 = 0U;
    double missing_d = 0.0;
    EXPECT_NE(lnk.stream_last(99U, missing_u32), odx::Status::Ok);
    EXPECT_NE(lnk.stream_last_convert<double>(99U, missing_d), odx::Status::Ok);

    lnk.cancel_txn();
    lnk.abort_txn(odx::Status::Timeout);

    odx_dgram_io_t empty_io{};
    odx::DgramTx bad_dtx;
    EXPECT_EQ(bad_dtx.init(empty_io, nullptr, 1U, 1U), odx::Status::InvalidArg);
}

TEST(CppLinkEdge, UnifiedInitAliasAndNoHandlerMaxFrame) {
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);

    struct NoopH {
    } eh;
    odx::Link<4U, 2U, 512U, 512U> lu1, lu2, ld;

    EXPECT_EQ(lu1.init(bus.pipe_io_a, &bus.ctx_a, eh, 1U, 0x61U, 2U, 500U, 0U, 0U, 200U, 500U, 0U, 0U, 128U),
              odx::Status::Ok);
    EXPECT_TRUE(lu1.unified_mode());
    EXPECT_EQ(lu1.raw()->session.effective_max_frame, 128U);

    EXPECT_EQ(lu2.init(bus.pipe_io_b, &bus.ctx_b, 2U, 0x62U, 1U, 128U), odx::Status::Ok);
    EXPECT_TRUE(lu2.unified_mode());
    EXPECT_EQ(lu2.raw()->session.effective_max_frame, 128U);

    EXPECT_EQ(
        ld.init(bus.dgram_io_a, &bus.ctx_a, bus.pipe_io_a, &bus.ctx_a, 3U, 0x63U, ODX_NODE_ID_ANY, 0U, 128U, 128U),
        odx::Status::Ok);
    EXPECT_FALSE(ld.unified_mode());
    EXPECT_EQ(ld.raw()->dgram_tx.effective_max_frame, 128U);
    EXPECT_EQ(ld.raw()->session.effective_max_frame, 128U);
}

struct NullableFunctor {
    bool alive = false;
    explicit operator bool() const noexcept { return alive; }
    void operator()() const noexcept {}
};

TEST(CppLinkEdge, SendReaderSmallBusyAndCancelBusyBranches) {
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);
    odx::Link<> lnk;
    ASSERT_EQ(lnk.init(bus.dgram_io_a, &bus.ctx_a, bus.pipe_io_a, &bus.ctx_a, 1U, 0x70U, 2U), odx::Status::Ok);

    NullableFunctor dead{false};
    odx::detail::invoke_callable(dead);
    NullableFunctor live{true};
    odx::detail::invoke_callable(live);
    auto noop_ptr = +[]() {};
    odx::detail::invoke_callable(noop_ptr);

    /* send_buf_reader small payload (<= effective_max_payload) with IO error */
    auto rdr_ok = [](void *, uint32_t, uint8_t *dst, uint16_t len) -> int32_t {
        std::memset(dst, 0x33, len);
        return static_cast<int32_t>(len);
    };
    bus.pipe_a_to_b.force_error = static_cast<int32_t>(ODX_ERR_IO);
    EXPECT_EQ(lnk.send_buf_reader(1U, 8U, +rdr_ok, nullptr, [](const odx::CmdResult &) {}), odx::Status::Io);
    bus.pipe_a_to_b.force_error = 0;

    /* send_buf_reader long TX active -> second call returns Busy (odx_cpp_link_traits.hpp:431) */
    EXPECT_EQ(lnk.send_buf_reader(1U, 800U, +rdr_ok, nullptr, [](const odx::CmdResult &) {}), odx::Status::Ok);
    EXPECT_EQ(lnk.send_buf_reader(1U, 800U, +rdr_ok, nullptr, [](const odx::CmdResult &) {}), odx::Status::Busy);

    /* abort_txn while pipe_a_to_b forces error keeps or clears cleanly */
    EXPECT_EQ(lnk.cmd_send(1U, 0, false, 100U, [](const odx::CmdResult &) {}), odx::Status::Ok);
    lnk.abort_txn(odx::Status::Timeout);
}
