/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>

#include "mock_io.h"
#include "ordatrix/ordatrix.hpp"
#if ODX_TEST_HAS_RS485
#include "ordatrix/odx_rs485.hpp"
#endif

namespace {

struct AllCborTypes {
    bool b = false;
    uint16_t u16 = 0U;
    int16_t i16 = 0;
    float f32 = 0.0f;
    double f64 = 0.0;
    std::array<uint8_t, 4> bytes{};
    std::array<char, 4> text{};
    ODX_FIELDS(AllCborTypes, odx::field<1U>("b", &AllCborTypes::b), odx::field<2U>("u16", &AllCborTypes::u16),
               odx::field<3U>("i16", &AllCborTypes::i16), odx::field<4U>("f32", &AllCborTypes::f32),
               odx::field<5U>("f64", &AllCborTypes::f64), odx::field<6U>("bytes", &AllCborTypes::bytes),
               odx::field<7U>("text", &AllCborTypes::text))
};

struct MinLinkHandler {
    int errs = 0;
    void on_comm_error(odx::Status) { errs++; }
};

TEST(CppValidation, CborAllTypesAndErrors) {
    AllCborTypes v{true, 42U, -7, 1.5f, 2.5, {1U, 2U, 3U, 4U}, {'a', 'b', '\0', '\0'}};
    std::array<uint8_t, 256> buf{};
    size_t n = 0U;
    ASSERT_EQ(odx::encode_cbor(v, std::span<uint8_t>(buf), n), odx::Status::Ok);
    AllCborTypes out{};
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(buf.data(), n), out), odx::Status::Ok);
    EXPECT_EQ(out.u16, 42U);
    EXPECT_EQ(out.text[0], 'a');

    /* Wrong CBOR types for u16, i16, f32, f64, bytes, wrong bytes len, duplicate bool key */
    static const uint8_t bad_bytes_len[] = {0xA2U, 0x65U, 'b',   'y',   't', 'e',  's',
                                            0x42U, 0x01U, 0x02U, 0x61U, 'b', 0xF5U};
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(bad_bytes_len), out), odx::Status::BadLength);
    static const uint8_t bad_bytes_type[] = {0xA1U, 0x65U, 'b', 'y', 't', 'e', 's', 0x01U};
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(bad_bytes_type), out), odx::Status::CborType);
    static const uint8_t bad_f32_type[] = {0xA1U, 0x63U, 'f', '3', '2', 0x61U, 'x'};
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(bad_f32_type), out), odx::Status::CborType);
    static const uint8_t bad_str_type[] = {0xA1U, 0x64U, 't', 'e', 'x', 't', 0x01U};
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(bad_str_type), out), odx::Status::CborType);
    static const uint8_t dup_bool[] = {0xA2U, 0x61U, 'b', 0xF5U, 0x61U, 'b', 0xF4U};
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(dup_bool), out), odx::Status::CborSyntax);
    static const uint8_t not_map[] = {0x01U};
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(not_map), out), odx::Status::CborType);
    static const uint8_t bad_key[] = {0xA1U, 0x01U, 0x01U};
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(bad_key), out), odx::Status::CborType);

    AllCborTypes full_tag{true, 1U, 2, 1.0f, 2.0, {1U, 2U, 3U, 4U}, {'x', 'y', 'z', 'w'}};
    EXPECT_EQ(odx::encode_cbor(full_tag, std::span<uint8_t>(buf), n), odx::Status::Ok);
}

TEST(CppValidation, LinkVariantsSlotsAndSessionFill) {
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);
    MinLinkHandler mh{};

    /* Zero-entry + non-dgram link variants exercise template branches in odx_cpp_link.hpp */
    odx::Link<0, 0> zero_lnk;
    ASSERT_EQ(zero_lnk.init_dgram(bus.dgram_io_a, &bus.ctx_a, mh, 1U, 100U, 2U), odx::Status::Ok);
    EXPECT_EQ(zero_lnk.send_buf(1U, std::span<const uint8_t>{}, [](const odx::CmdResult &) {}),
              odx::Status::InvalidArg);

    odx::Link<8, 4> no_dg_lnk;
    ASSERT_EQ(no_dg_lnk.init_pipe(bus.pipe_io_a, &bus.ctx_a, mh, 1U, 101U, 2U), odx::Status::Ok);
    static const odx_transport_t tr{
        [](void *, const uint8_t *, uint16_t n) -> int32_t { return static_cast<int32_t>(n); },
        [](void *, const uint8_t *, uint16_t n) -> int32_t { return static_cast<int32_t>(n); },
        nullptr,
        [](void *) -> uint32_t { return 10U; },
        nullptr,
        nullptr,
        ODX_TRANSPORT_CAP_NONE};
    ASSERT_EQ(no_dg_lnk.init(tr, nullptr, mh, 1U, 101U, 2U, 0U, 0U, 0U, odx::CrcProfile::Crc32c, false),
              odx::Status::Ok);

    odx::Link<> lnk;
    ASSERT_EQ(lnk.init(bus.dgram_io_a, &bus.ctx_a, bus.pipe_io_a, &bus.ctx_a, mh, 1U, 102U, 2U), odx::Status::Ok);
    float rx_s = 0.0f;
    EXPECT_EQ(lnk.stream_bind_rx(1U, std::string(40U, 'n'), rx_s), odx::Status::InvalidArg);
    EXPECT_EQ(lnk.stream_bind_ex(2U, std::string(40U, 'n'), rx_s, 10U, 10U, ODX_RW), odx::Status::InvalidArg);

    const std::array<uint8_t, 4> p4{1U, 2U, 3U, 4U};
    for (int i = 0; i < 4; ++i) {
        EXPECT_EQ(lnk.send_buf(1U, std::span<const uint8_t>(p4), [](const odx::CmdResult &) {}), odx::Status::Ok);
    }
    EXPECT_EQ(lnk.send_buf(1U, std::span<const uint8_t>(p4), [](const odx::CmdResult &) {}), odx::Status::TxBusy);

    const std::span<const uint8_t> bad_null(static_cast<const uint8_t *>(nullptr), 4U);
    EXPECT_EQ(lnk.send_buf(1U, bad_null, [](const odx::CmdResult &) {}), odx::Status::InvalidArg);
    EXPECT_EQ(lnk.browse_async(
                  0U, 100U, [](const odx_link_remote_item_t &) {}, [](odx::Status, uint16_t, uint16_t) {}),
              odx::Status::Ok);
    EXPECT_EQ(lnk.param_get_async(1U, 100U, [](odx::Status, uint16_t, const odx_link_val_t *) {}), odx::Status::TxBusy);
    EXPECT_EQ(lnk.browse_async(
                  0U, 100U, [](const odx_link_remote_item_t &) {}, [](odx::Status, uint16_t, uint16_t) {}),
              odx::Status::TxBusy);

    odx::detail::invoke_callable(static_cast<void (*)(odx::Status)>(nullptr), odx::Status::Ok);
    odx::detail::LinkSchemaSlots sslots{};
    auto pg_fn = [](odx::Status, uint16_t, const odx_link_val_t *) {};
    sslots.schema.emplace(pg_fn);
    odx::detail::invoke_pget_slot<decltype(pg_fn)>(&sslots, ODX_ERR_IO, 1U, nullptr);
    auto bi_fn = [](const odx_link_remote_item_t &) {};
    sslots.item.emplace(bi_fn);
    odx::detail::invoke_bitem_slot<decltype(bi_fn)>(&sslots, nullptr);

    odx::Session<1024, 512> sess;
    ASSERT_EQ(sess.init(bus.pipe_io_a, &bus.ctx_a, mh, 10U, 200U, 20U), odx::Status::Ok);
    EXPECT_EQ(sess.send_cmd_prepare(1U, std::span<const uint8_t>(std::array<uint8_t, 600>{})),
              odx::Status::MtuExceeded);
    EXPECT_EQ(sess.exec(1U, std::span<const uint8_t>{}, [](const odx::CmdResult &) {}), odx::Status::Ok);
    EXPECT_EQ(sess.exec_critical(1U, std::span<const uint8_t>{}, [](const odx::CmdResult &) {}), odx::Status::TxBusy);
}

#if ODX_TEST_HAS_RS485
struct RsTestHw {
    uint32_t tick = 77U;
};
static void rsw_de(void *, bool) {}
static odx_status_t rsw_dma(void *, const uint8_t *, uint16_t) { return ODX_OK; }
static uint32_t rsw_tick(void *ctx) { return static_cast<RsTestHw *>(ctx)->tick; }

TEST(CppValidation, Rs485PortForwardDgramAndText) {
    RsTestHw rhw{};
    odx_rs485_hw_t hw{rsw_de, rsw_dma, rsw_tick, nullptr};
    odx::Rs485Port<600, 512, 32> port;
    int text_cnt = 0;
    auto on_txt = [](void *ctx, const char *, size_t) { (*static_cast<int *>(ctx))++; };

    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);
    MinLinkHandler mh{};
    odx::Link<> lnk;
    ASSERT_EQ(lnk.init_dgram(bus.dgram_io_a, &bus.ctx_a, mh, 1U, 100U, 2U), odx::Status::Ok);
    ASSERT_EQ(port.init_link(ODX_RS485_MODE_RS422_FULL_DUPLEX, hw, &rhw, lnk, on_txt, &text_cnt), odx::Status::Ok);

    static const uint8_t line[] = {'o', 'k', '\n'};
    EXPECT_EQ(port.feed_rx(std::span<const uint8_t>(line)), odx::Status::Ok);
    EXPECT_EQ(text_cnt, 1);

    std::array<uint8_t, 64> raw_dg{};
    odx_hdr_t dh{};
    dh.magic = ODX_FRAME_MAGIC;
    dh.proto_ver = ODX_PROTO_VERSION;
    dh.msg_type = ODX_MSG_TELEMETRY_BATCH;
    dh.node_id = 2U;
    dh.boot_id = 5U;
    dh.flags = odx_flags_with_crc_profile(ODX_FLAG_NONE, ODX_CRC32C);
    const std::array<uint8_t, 8> tb = {1U, 0U, 0U, 0U, 0U, 0U, 0U, 0U};
    dh.payload_len = static_cast<uint16_t>(tb.size());
    uint16_t dlen = 0U;
    ASSERT_EQ(odx_frame_encode_addressed(ODX_CHANNEL_UNIFIED, 512U, &dh, 1U, tb.data(), raw_dg.data(),
                                         static_cast<uint16_t>(raw_dg.size()), &dlen, nullptr),
              ODX_OK);
    EXPECT_EQ(port.feed_rx(std::span<const uint8_t>(raw_dg.data(), dlen)), odx::Status::Ok);

    /* Clockless hw fallback inside deliver_to_link */
    odx_rs485_hw_t hw_noclk{rsw_de, rsw_dma, nullptr, nullptr};
    ASSERT_EQ(port.init_link(ODX_RS485_MODE_RS422_FULL_DUPLEX, hw_noclk, &rhw, lnk, nullptr, nullptr), odx::Status::Ok);
    EXPECT_EQ(port.poll(123U), odx::Status::Ok);
    EXPECT_EQ(port.feed_rx(std::span<const uint8_t>(raw_dg.data(), dlen)), odx::Status::Ok);
    EXPECT_NE(port.enqueue_frame(std::span<const uint8_t>(raw_dg.data(), 2U)), odx::Status::Ok);
    EXPECT_EQ(port.poll(124U), odx::Status::Ok);

    /* C++ Link blob_bind_sink long name (>max name len -> InvalidArg), send_buf_reader id=0 & long
     * xfer + txn cleanup */
    char long_name[80];
    std::memset(long_name, 'n', sizeof(long_name) - 1U);
    long_name[sizeof(long_name) - 1U] = '\0';
    EXPECT_EQ(lnk.blob_bind_sink(10U, long_name, nullptr), odx::Status::InvalidArg);

    odx::Link<> plnk;
    ASSERT_EQ(plnk.init_pipe(bus.pipe_io_a, &bus.ctx_a, mh, 1U, 100U, 2U), odx::Status::Ok);
    auto rdr = [](void *, uint32_t, uint8_t *dst, uint16_t len) -> int32_t {
        std::memset(dst, 0x11, len);
        return static_cast<int32_t>(len);
    };
    EXPECT_EQ(plnk.send_buf_reader(0U, 10U, +rdr, nullptr, [](const odx::CmdResult &) {}), odx::Status::InvalidArg);
    EXPECT_EQ(plnk.send_buf_reader(1U, 1024U, +rdr, nullptr, [](const odx::CmdResult &) {}), odx::Status::Ok);
    EXPECT_EQ(plnk.poll(200U), odx::Status::Ok);
    plnk.cancel_txn();
    EXPECT_EQ(plnk.poll(201U), odx::Status::Ok);

    /* Corrupt CRC datagram under clockless hw and empty-callback line termination */
    std::array<uint8_t, 64> bad_dg = raw_dg;
    bad_dg[dlen - 1U] ^= 0xFFU;
    EXPECT_EQ(port.feed_rx(std::span<const uint8_t>(bad_dg.data(), dlen)), odx::Status::Ok);
    EXPECT_EQ(port.feed_rx(std::span<const uint8_t>(line)), odx::Status::Ok);

    /* Session::send_cmd_prepare busy & IO failure + CBOR empty text & trailing extra map pair */
    static const odx_pipe_io_t err_pio{
        [](void *, const uint8_t *, uint16_t) -> int32_t { return static_cast<int32_t>(ODX_ERR_IO); },
        [](void *) -> uint32_t { return 10U; }, nullptr};
    odx::Session<1024, 512> esess;
    ASSERT_EQ(esess.init(err_pio, nullptr, mh, 10U, 200U, 20U), odx::Status::Ok);
    EXPECT_EQ(esess.exec(1U, std::span<const uint8_t>{}, [](const odx::CmdResult &) {}), odx::Status::Io);
    AllCborTypes empty_txt{false, 0U, 0, 0.0f, 0.0, {}, {}};
    std::array<uint8_t, 128> ebuf{};
    size_t en = 0U;
    EXPECT_EQ(odx::encode_cbor(empty_txt, std::span<uint8_t>(ebuf), en), odx::Status::Ok);
    static const uint8_t trail[] = {0xA0U, 0x01U};
    AllCborTypes tmp_out{};
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(trail), tmp_out), odx::Status::CborSyntax);
    static const uint8_t unk_key[] = {0xA1U, 0x63U, 'x', 'y', 'z', 0x01U};
    EXPECT_NE(odx::decode_cbor(std::span<const uint8_t>(unk_key), tmp_out), odx::Status::Ok);

    /* odx::Link::init(transport) all 3 partial transport capability combinations +
     * param_get/stream_reg errors */
    static const odx_transport_t tr_d_only{
        [](void *, const uint8_t *, uint16_t n) -> int32_t { return static_cast<int32_t>(n); },
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        ODX_TRANSPORT_CAP_NONE};
    static const odx_transport_t tr_p_only{
        nullptr,
        [](void *, const uint8_t *, uint16_t n) -> int32_t { return static_cast<int32_t>(n); },
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        ODX_TRANSPORT_CAP_NONE};
    static const odx_transport_t tr_none{nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, ODX_TRANSPORT_CAP_NONE};
    odx::Link<> tlnk;
    EXPECT_EQ(tlnk.init(tr_d_only, nullptr, mh, 1U, 100U), odx::Status::Ok);
    EXPECT_EQ(tlnk.init(tr_p_only, nullptr, mh, 1U, 100U), odx::Status::Ok);
    EXPECT_EQ(tlnk.init(tr_none, nullptr, mh, 1U, 100U), odx::Status::Ok);

    /* RS485 deliver_to_link dgram error under hw_noclk (expected_node_id mismatch on bound link) */
    EXPECT_EQ(lnk.init_dgram(bus.dgram_io_a, &bus.ctx_a, mh, 1U, 100U, 99U), odx::Status::Ok);
    EXPECT_EQ(port.feed_rx(std::span<const uint8_t>(raw_dg.data(), dlen)), odx::Status::Ok);

    /* Session busy + oversized CBOR + null function pointer */
    EXPECT_EQ(esess.exec(1U, static_cast<void (*)(const odx::CmdResult &)>(nullptr)), odx::Status::Io);
    odx::Session<1024, 512> bsess;
    ASSERT_EQ(bsess.init(bus.pipe_io_a, &bus.ctx_a, mh, 10U, 200U, 20U), odx::Status::Ok);
    std::array<uint8_t, 600> huge_cbor{};
    huge_cbor[0] = 0x59U;
    huge_cbor[1] = 0x02U;
    huge_cbor[2] = 0x55U;
    EXPECT_EQ(bsess.exec(1U, std::span<const uint8_t>(huge_cbor), [](const odx::CmdResult &) {}),
              odx::Status::MtuExceeded);
}
#endif

struct TagOnlyCbor {
    std::array<char, 8> tag{};
    ODX_FIELDS(TagOnlyCbor, odx::field<1U>("tag", &TagOnlyCbor::tag))
};

TEST(CppValidation, CborBoundsAndSessionEdgeCases) {
    /* Empty string (n == 0) */
    TagOnlyCbor eb{};
    std::array<uint8_t, 64> ebuf{};
    size_t en = 0U;
    ASSERT_EQ(odx::encode_cbor(eb, std::span<uint8_t>(ebuf), en), odx::Status::Ok);
    TagOnlyCbor eb_out{{'z', 'z', '\0'}};
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(ebuf.data(), en), eb_out), odx::Status::Ok);
    EXPECT_EQ(eb_out.tag[0], '\0');

    AllCborTypes out{};
    /* u16 overflow (70000 = 0x1A 0x00011170) */
    static const uint8_t bad_u16[] = {0xA1U, 0x63U, 'u', '1', '6', 0x1AU, 0x00U, 0x01U, 0x11U, 0x70U};
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(bad_u16), out), odx::Status::CborType);
    /* i16 underflow (-40000 = -1 - 39999 = 0x39 0x9C3F) & overflow (+40000 = 0x19 0x9C40) */
    static const uint8_t low_i16[] = {0xA1U, 0x63U, 'i', '1', '6', 0x39U, 0x9CU, 0x3FU};
    static const uint8_t hi_i16[] = {0xA1U, 0x63U, 'i', '1', '6', 0x19U, 0x9CU, 0x40U};
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(low_i16), out), odx::Status::CborType);
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(hi_i16), out), odx::Status::CborType);
    /* text too long for char[4] & embedded NUL */
    static const uint8_t long_txt[] = {0xA1U, 0x64U, 't', 'e', 'x', 't', 0x64U, 'a', 'b', 'c', 'd'};
    static const uint8_t nul_txt[] = {0xA1U, 0x64U, 't', 'e', 'x', 't', 0x63U, 'a', 0x00U, 'b'};
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(long_txt), out), odx::Status::BufferTooSmall);
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(nul_txt), out), odx::Status::CborSyntax);

    /* Session small-buffer encode fail + send_cmd_exec/prepare MtuExceeded + txn_busy + abort +
     * cancel */
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);
    MinLinkHandler mh{};
    odx::Session<128, 64> small_s;
    ASSERT_EQ(small_s.init(bus.pipe_io_a, &bus.ctx_a, mh, 1U, 100U, 2U, ODX_SBO_DEFAULT_TTL_MS, 0U, 0U, 0U,
                           ODX_MIN_FRAME_SIZE),
              odx::Status::Ok);
    std::array<uint8_t, 50> over_pay{};
    EXPECT_EQ(small_s.send_cmd_exec(1U, std::span<const uint8_t>(over_pay)), odx::Status::MtuExceeded);
    EXPECT_EQ(small_s.send_cmd_prepare(1U, std::span<const uint8_t>(over_pay)), odx::Status::MtuExceeded);
    AllCborTypes big_obj{true, 7U, -3, 1.0f, 2.0, {1U, 2U, 3U, 4U}, {'a', 'b', '\0', '\0'}};
    EXPECT_EQ(small_s.exec(1U, big_obj, [](const odx::CmdResult &) {}), odx::Status::MtuExceeded);

    odx::Session<1024, 512> sess;
    ASSERT_EQ(sess.init(bus.pipe_io_a, &bus.ctx_a, mh, 1U, 100U, 2U), odx::Status::Ok);
    int cb_cnt = 0;
    ASSERT_EQ(sess.exec(1U,
                        [&](const odx::CmdResult &r) {
                            (void)r;
                            cb_cnt++;
                        }),
              odx::Status::Ok);
    EXPECT_EQ(sess.exec(1U, big_obj, [](const odx::CmdResult &) {}), odx::Status::TxBusy);
    sess.abort_txn(odx::Status::Timeout);
    EXPECT_EQ(cb_cnt, 1);
    EXPECT_EQ(sess.send_cmd_cancel(1U), odx::Status::Ok);
}

TEST(CppValidation, LinkBaseMethodsAndRs485Clockful) {
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);
    MinLinkHandler mh{};
    odx::Link<> a;
    odx::Link<> b;
    ASSERT_EQ(a.init(bus.dgram_io_a, &bus.ctx_a, bus.pipe_io_a, &bus.ctx_a, mh, 1U, 100U, 2U), odx::Status::Ok);
    ASSERT_EQ(b.init(bus.dgram_io_b, &bus.ctx_b, bus.pipe_io_b, &bus.ctx_b, mh, 2U, 200U, 1U), odx::Status::Ok);

    char long_name[ODX_LINK_NAME_MAX + 4U]{};
    std::memset(long_name, 'k', sizeof(long_name) - 1U);
    uint32_t u32_val = 42U;
    uint32_t rx_val = 0U;
    EXPECT_EQ(a.stream_bind(1U, long_name, u32_val, 0U), odx::Status::InvalidArg);
    EXPECT_EQ(a.stream_bind_ex(1U, long_name, u32_val, 0U, 0U, ODX_ACCESS_RO), odx::Status::InvalidArg);
    EXPECT_EQ(a.stream_bind_rx(1U, long_name, rx_val), odx::Status::InvalidArg);
    EXPECT_EQ(a.cmd(1U, long_name, static_cast<odx_cmd_fn_t>(nullptr)), odx::Status::InvalidArg);

    ASSERT_EQ(b.param(10U, "rpm", u32_val, 0U, 1000U, odx::Access::ReadWriteSbo), odx::Status::Ok);
    ASSERT_EQ(b.set_kind_unit(10U, odx::LinkKind::Param, ODX_UNIT_VOLT, -3), odx::Status::Ok);
    ASSERT_EQ(a.stream_bind_rx(20U, "rx_u", rx_val), odx::Status::Ok);

    uint32_t out_u = 0U;
    float out_f = 0.0f;
    bool out_b = false;
    EXPECT_EQ(a.stream_last(99U, out_u), odx::Status::SchemaUnknown);
    EXPECT_EQ(a.stream_last_convert(99U, out_u), odx::Status::SchemaUnknown);
    odx_link_val_t lv{};
    lv.type = ODX_VAL_U32;
    lv.v.u32 = 500U;
    ASSERT_EQ(odx_link_stream_val(b.raw(), 20U, &lv, 10U), ODX_OK);
    for (int i = 0; i < 6; ++i) {
        odx_mock_bus_advance_ms(&bus, 5U);
        uint8_t d[256];
        uint16_t dl = 0U;
        while (odx_mock_dgram_pop(&bus.dgram_b_to_a, d, &dl)) {
            (void)a.feed_dgram(std::span<const uint8_t>(d, dl), bus.now_ms);
        }
        (void)a.poll(bus.now_ms);
        (void)b.poll(bus.now_ms);
    }
    EXPECT_EQ(a.stream_last(20U, out_u), odx::Status::Ok);
    EXPECT_EQ(out_u, 500U);
    EXPECT_EQ(a.stream_last(20U, out_f), odx::Status::CborType);
    EXPECT_EQ(a.stream_last_convert(20U, out_b), odx::Status::CborType);
    EXPECT_EQ(a.log(odx::LogLevel::Info, std::string_view{}), odx::Status::Ok);
    EXPECT_EQ(a.log_at(odx::LogLevel::Warn, 5U, std::string_view{}), odx::Status::Ok);

    /* Pump pipe handshake + param_get_async + send_buf + short send_buf_reader */
    auto pump = [&]() {
        for (int step = 0; step < 12; ++step) {
            odx_mock_bus_advance_ms(&bus, 2U);
            uint8_t buf[512];
            size_t n = odx_mock_pipe_pop(&bus.pipe_a_to_b, buf, sizeof(buf));
            if (n > 0U) { (void)b.feed_bytes(std::span<const uint8_t>(buf, n)); }
            n = odx_mock_pipe_pop(&bus.pipe_b_to_a, buf, sizeof(buf));
            if (n > 0U) { (void)a.feed_bytes(std::span<const uint8_t>(buf, n)); }
            (void)a.poll(bus.now_ms);
            (void)b.poll(bus.now_ms);
        }
    };
    pump();

    int gets = 0;
    EXPECT_EQ(a.param_get_async(10U, 200U,
                                [&](odx::Status st, uint16_t pid, const odx_link_val_t *pv) {
                                    EXPECT_EQ(pid, 10U);
                                    if ((st == odx::Status::Ok) && (pv != nullptr)) {
                                        EXPECT_EQ(pv->v.u32, 42U);
                                        gets++;
                                    }
                                }),
              odx::Status::Ok);
    pump();
    EXPECT_EQ(gets, 1);

    EXPECT_EQ(a.param_get_async(99U, 200U,
                                [&](odx::Status st, uint16_t, const odx_link_val_t *) {
                                    EXPECT_EQ(st, odx::Status::SchemaUnknown);
                                    gets++;
                                }),
              odx::Status::Ok);
    pump();
    EXPECT_EQ(gets, 2);

    std::array<uint8_t, 8> tiny_buf{1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};
    EXPECT_EQ(a.send_buf(0U, std::span<const uint8_t>(tiny_buf), [](const odx::CmdResult &) {}),
              odx::Status::InvalidArg);
    auto rdr = [](void *, uint32_t off, uint8_t *dst, uint16_t len) -> int32_t {
        std::memset(dst, static_cast<int>(0x20U + off), len);
        return static_cast<int32_t>(len);
    };
    EXPECT_EQ(a.send_buf_reader(1U, 8U, +rdr, nullptr, [](const odx::CmdResult &) {}), odx::Status::Ok);
    pump();

#if ODX_TEST_HAS_RS485
    odx_rs485_hw_t hw{};
    hw.set_de = [](void *, bool) {};
    hw.uart_dma_tx_start = [](void *, const uint8_t *, uint16_t) -> odx_status_t { return ODX_OK; };
    hw.get_tick_ms = [](void *) -> uint32_t { return 42U; };

    odx::Link<> uninit_slave;
    odx::Rs485Port<> slave_bad;
    EXPECT_EQ(slave_bad.init_link(ODX_RS485_MODE_RS485_SLAVE, hw, nullptr, uninit_slave, nullptr, nullptr),
              odx::Status::InvalidArg);

    odx::Link<> dlnk;
    ASSERT_EQ(dlnk.init_dgram(bus.dgram_io_a, &bus.ctx_a, mh, 10U, 100U, 20U), odx::Status::Ok);
    odx::Rs485Port<> clk_port;
    ASSERT_EQ(clk_port.init_link(ODX_RS485_MODE_RS422_FULL_DUPLEX, hw, nullptr, dlnk, nullptr, nullptr),
              odx::Status::Ok);
    static const std::array<uint8_t, 65540> too_big{};
    EXPECT_EQ(clk_port.enqueue_frame(std::span<const uint8_t>(too_big), ODX_RS485_PRIO_CONTROL), odx::Status::TooLarge);

    /* Deliver valid non-dgram HEARTBEAT frame -> !is_dgram error path, plus wrong-src dgram */
    auto build_raw = [](uint8_t *out, uint16_t cap, uint16_t *olen, uint8_t mtype, uint16_t nid, const uint8_t *pay,
                        uint16_t plen) {
        odx_hdr_t hdr{};
        hdr.magic = ODX_FRAME_MAGIC;
        hdr.proto_ver = ODX_PROTO_VERSION;
        hdr.msg_type = mtype;
        hdr.node_id = nid;
        hdr.boot_id = 1U;
        hdr.flags = ODX_FLAG_NONE;
        hdr.seq_or_req_id = 1U;
        hdr.payload_len = plen;
        return odx_frame_encode(ODX_CHANNEL_UNIFIED, 512U, &hdr, pay, out, cap, olen, nullptr);
    };
    std::array<uint8_t, 64> hb_f{};
    uint16_t hlen = 0U;
    ASSERT_EQ(build_raw(hb_f.data(), static_cast<uint16_t>(hb_f.size()), &hlen, ODX_MSG_HEARTBEAT, 99U, nullptr, 0U),
              ODX_OK);
    EXPECT_EQ(clk_port.feed_rx(std::span<const uint8_t>(hb_f.data(), hlen)), odx::Status::Ok);

    std::array<uint8_t, 64> dg_f{};
    uint16_t dlen = 0U;
    uint8_t pay[4] = {1U, 2U, 3U, 4U};
    ASSERT_EQ(build_raw(dg_f.data(), static_cast<uint16_t>(dg_f.size()), &dlen, ODX_MSG_TELEMETRY_BATCH, 99U, pay, 4U),
              ODX_OK);
    EXPECT_EQ(clk_port.feed_rx(std::span<const uint8_t>(dg_f.data(), dlen)), odx::Status::Ok);
#endif
}

} // namespace
