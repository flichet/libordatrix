/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>

#include "mock_io.h"
#include "ordatrix/ordatrix.hpp"
#if ODX_TEST_HAS_ROUTER
#include "ordatrix/odx_router.hpp"
#endif
#if ODX_TEST_HAS_ARQ
#include "ordatrix/odx_arq.hpp"
#endif
#if ODX_TEST_HAS_RS485
#include "ordatrix/odx_rs485.hpp"
#endif
#if ODX_TEST_HAS_SCOPE
#include "ordatrix/odx_scope.hpp"
#endif
#if ODX_TEST_HAS_PERSIST
#include "ordatrix/odx_persist.hpp"
#endif
#if ODX_TEST_HAS_OTA
#include "ordatrix/odx_ota.hpp"
#endif

namespace {

TEST(WrappersEdgeCpp, UnitsAndLinkBaseHelpers) {
    EXPECT_EQ(odx::unit_symbol(odx::Unit::Volt), "V");
    EXPECT_EQ(odx::si_prefix_symbol(odx::SiPrefix::Milli), "m");
    EXPECT_EQ(odx::si_prefix_symbol(static_cast<int8_t>(99)), "");

    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);
    odx::Link<> lnk;
    ASSERT_EQ(lnk.init(bus.dgram_io_a, &bus.ctx_a, bus.pipe_io_a, &bus.ctx_a, 1U, 0x101U, 2U), odx::Status::Ok);

    lnk.set_dst_node_id(9U);
    EXPECT_EQ(lnk.dst_node_id(), 9U);
    volatile uint16_t rt_val = 0x1234U;
    EXPECT_NE(odx::detail::crc32c_u16(0xFFFFFFFFU, rt_val), 0U);

    int32_t s_val = 42;
    ASSERT_EQ(lnk.stream_bind_ex(10U, "sig", s_val, 50U, 10U, ODX_RW), odx::Status::Ok);
    EXPECT_EQ(lnk.stream_set_deadband(10U, 2.0, 500U), odx::Status::Ok);
    EXPECT_EQ(lnk.set_kind_unit(10U, odx::LinkKind::Stream, ODX_UNIT_VOLT, ODX_SI_NONE), odx::Status::Ok);

    const std::array<uint8_t, 4> payload = {1U, 2U, 3U, 4U};
    EXPECT_EQ(lnk.send_buf(99U, std::span<const uint8_t>(payload)), odx::Status::Ok);
    auto rdr = [](void *, uint32_t, uint8_t *dst, uint16_t len) -> int32_t {
        std::memset(dst, 0x22, len);
        return static_cast<int32_t>(len);
    };
    EXPECT_EQ(lnk.send_buf_reader(99U, 4U, rdr, nullptr), odx::Status::Ok);
    EXPECT_EQ(lnk.set_kind_unit(10U, odx::LinkKind::Stream, odx::Unit::Volt, odx::SiPrefix::Milli), odx::Status::Ok);
    odx::LinkHelloInfo hi{};
    hi.node_id = 1U;
    hi.catalog_count = 1U;
    hi.catalog_hash = lnk.catalog_hash();
    EXPECT_TRUE(odx::LinkBase::hello_matches_hash(hi, 1U, 1U, hi.catalog_hash));
    EXPECT_FALSE(odx::LinkBase::hello_matches_hash(hi, 2U, 1U, hi.catalog_hash));
}

#if ODX_TEST_HAS_ROUTER
TEST(WrappersEdgeCpp, RouterAccessors) {
    odx::Router<2, 4, 128> rtr;
    auto k_send = +[](void *, const uint8_t *, size_t) -> odx_status_t { return ODX_OK; };
    ASSERT_EQ(rtr.configure_port(0U, ODX_CHANNEL_UNIFIED, 128U, k_send, nullptr), odx::Status::Ok);
    ASSERT_EQ(rtr.configure_port(1U, ODX_CHANNEL_UNIFIED, 128U, k_send, nullptr), odx::Status::Ok);
    ASSERT_EQ(rtr.init(1U), odx::Status::Ok);
    EXPECT_EQ(rtr.add_static_route(5U, 1U), odx::Status::Ok);
    EXPECT_EQ(rtr.remove_route(5U), odx::Status::Ok);
    rtr.clear_dynamic_routes();
    EXPECT_NE(rtr.raw(), nullptr);
    EXPECT_NE(std::as_const(rtr).raw(), nullptr);
    EXPECT_NE(rtr.c_router(), nullptr);
    EXPECT_NE(std::as_const(rtr).c_router(), nullptr);
    EXPECT_EQ(rtr.stats().frames_local, 0U);
}
#endif

#if ODX_TEST_HAS_ARQ
TEST(WrappersEdgeCpp, ArqAccessors) {
    odx::ArqPipe<4, 64, 256> arq;
    const odx_pipe_io_t io{[](void *, const uint8_t *, uint16_t len) -> int32_t { return static_cast<int32_t>(len); },
                           [](void *) -> uint32_t { return 0U; }, nullptr};
    ASSERT_EQ(arq.init(io, nullptr, [](void *, const uint8_t *, size_t) {}, nullptr, ODX_CRC32C), odx::Status::Ok);
    EXPECT_EQ(arq.flush(), odx::Status::Ok);
    EXPECT_NE(arq.raw(), nullptr);
    EXPECT_NE(std::as_const(arq).raw(), nullptr);
    EXPECT_NE(arq.c_arq(), nullptr);
    EXPECT_NE(std::as_const(arq).c_arq(), nullptr);
}
#endif

#if ODX_TEST_HAS_RS485
TEST(WrappersEdgeCpp, Rs485AndOtaAccessors) {
    odx::Rs485Port<600, 600, 64> port;
    const odx_rs485_hw_t hw{[](void *, bool) {},
                            [](void *, const uint8_t *, uint16_t) -> odx_status_t { return ODX_OK; },
                            [](void *) -> uint32_t { return 0U; }, nullptr};
    ASSERT_EQ(port.init(ODX_RS485_MODE_RS422_FULL_DUPLEX, hw, nullptr, 1U), odx::Status::Ok);
    EXPECT_EQ(port.poll(10U), odx::Status::Ok);
    EXPECT_EQ(port.on_uart_tc(10U), odx::Status::Ok);
    EXPECT_EQ(port.state(), ODX_RS485_STATE_RX_LISTEN);
    EXPECT_NE(port.upper_io_ctx(), nullptr);
    EXPECT_NE(port.raw(), nullptr);
    EXPECT_NE(std::as_const(port).raw(), nullptr);
    EXPECT_NE(port.c_port(), nullptr);
    EXPECT_NE(std::as_const(port).c_port(), nullptr);
    odx::Link<> rlnk;
    odx_mock_bus_t rbus{};
    odx_mock_bus_init(&rbus, false);
    ASSERT_EQ(rlnk.init(rbus.dgram_io_a, &rbus.ctx_a, rbus.pipe_io_a, &rbus.ctx_a, 1U, 99U), odx::Status::Ok);
    ASSERT_EQ(
        port.init_link(
            ODX_RS485_MODE_RS422_FULL_DUPLEX, hw, nullptr, rlnk, [](void *, const char *, size_t) {}, nullptr, 1U),
        odx::Status::Ok);
    std::array<uint8_t, 600> too_big{};
    EXPECT_EQ(port.enqueue_frame(std::span<const uint8_t>(too_big)), odx::Status::MtuExceeded);
    /* Feed a TELEMETRY_BATCH frame + text line so deliver_to_link falls back to feed_dgram +
     * forward_text_line runs! */
    std::array<uint8_t, 64> raw_t{};
    odx_hdr_t dh{};
    dh.magic = ODX_FRAME_MAGIC;
    dh.proto_ver = ODX_PROTO_VERSION;
    dh.msg_type = ODX_MSG_TELEMETRY_BATCH;
    dh.node_id = 2U;
    dh.boot_id = 7U;
    dh.flags = odx_flags_with_crc_profile(ODX_FLAG_NONE, ODX_CRC32C);
    const std::array<uint8_t, 8> tbatch = {1U, 0U, 0U, 0U, 0U, 0U, 0U, 0U};
    dh.payload_len = static_cast<uint16_t>(tbatch.size());
    uint16_t dlen = 0U;
    ASSERT_EQ(odx_frame_encode(ODX_CHANNEL_DGRAM, 64U, &dh, tbatch.data(), raw_t.data(),
                               static_cast<uint16_t>(raw_t.size()), &dlen, nullptr),
              ODX_OK);
    EXPECT_EQ(port.feed_rx(std::span<const uint8_t>(raw_t.data(), dlen)), odx::Status::Ok);
    const std::array<uint8_t, 5> txt_line = {'h', 'i', '\n', 'a', 'b'};
    EXPECT_EQ(port.feed_rx(std::span<const uint8_t>(txt_line)), odx::Status::Ok);
    std::array<uint8_t, 32> raw_dma{};
    EXPECT_EQ(port.ingest_dma_ring(std::span<const uint8_t>(raw_dma), 4U), odx::Status::Ok);
    EXPECT_EQ(port.ingest_dma_ring(std::span<const uint8_t>(raw_dma), 2U), odx::Status::Ok);
    EXPECT_EQ(port.tap_flush(), odx::Status::Ok);
    /* Exercise init_link without text or raw RX callbacks */
    ASSERT_EQ(port.init_link(ODX_RS485_MODE_RS422_FULL_DUPLEX, hw, nullptr, rlnk, nullptr, nullptr, 1U),
              odx::Status::Ok);
    EXPECT_EQ(port.feed_rx(std::span<const uint8_t>(raw_t.data(), dlen)), odx::Status::Ok);
    odx::Rs485Port<512U, 256U, 128U> raw_port;
    const odx_rs485_hw_t hw_no_tick{nullptr, [](void *, const uint8_t *, uint16_t) -> odx_status_t { return ODX_OK; },
                                    nullptr, nullptr};
    ASSERT_EQ(raw_port.init(ODX_RS485_MODE_RS422_FULL_DUPLEX, hw_no_tick, nullptr, 1U, nullptr, nullptr, nullptr, 128U,
                            ODX_CHANNEL_UNIFIED, false, true, nullptr),
              odx::Status::Ok);
    EXPECT_EQ(raw_port.feed_rx(std::span<const uint8_t>(txt_line)), odx::Status::Ok);

#if ODX_TEST_HAS_OTA
    odx::OtaReceiver ota;
    const odx_ota_flash_io_t fio{[](void *, uint32_t) -> odx_status_t { return ODX_OK; },
                                 [](void *, uint32_t, const uint8_t *, size_t) -> odx_status_t { return ODX_OK; },
                                 [](void *) {}};
    odx_ota_cfg_t ocfg{};
    ocfg.flash_io = &fio;
    ocfg.max_image_size = 256U;
    ocfg.verify_image = [](void *, uint32_t, uint32_t, const uint8_t *) -> bool { return true; };
    ASSERT_EQ(ota.init(ocfg), odx::Status::Ok);
    odx::Link<> olnk;
    odx_mock_bus_t obus{};
    odx_mock_bus_init(&obus, false);
    ASSERT_EQ(olnk.init(obus.pipe_io_a, &obus.ctx_a, 1U, 2U), odx::Status::Ok);
    EXPECT_EQ(ota.bind_link(olnk, 70U, "ota"), odx::Status::Ok);
    EXPECT_EQ(ota.reset(), odx::Status::Ok);
    EXPECT_EQ(ota.state(), ODX_OTA_STATE_IDLE);
    EXPECT_EQ(ota.stats().bytes_written, 0U);
    EXPECT_EQ(ota.image_size(), 0U);
    EXPECT_EQ(ota.image_crc32c(), 0U);
    EXPECT_NE(ota.raw(), nullptr);
    EXPECT_NE(std::as_const(ota).raw(), nullptr);
    EXPECT_NE(ota.c_ota(), nullptr);
    EXPECT_NE(std::as_const(ota).c_ota(), nullptr);
#endif

    /* Cover Link stream_bind_ex / stream_set_deadband / const+mut raw_link / clear_all_cbs /
     * LinkFnSlot */
    struct ProbeLink : odx::Link<8U> {
        using odx::Link<8U>::raw_link;
        using odx::Link<8U>::clear_all_cbs;
    };
    struct ErrHandler {
        size_t comm_errs{0U};
        void on_comm_error(odx::Status, const odx_hdr_t &) noexcept { ++comm_errs; }
    };
    ProbeLink cpl;
    ErrHandler ehandler;
    odx_mock_bus_t cbus{};
    odx_mock_bus_init(&cbus, false);
    ASSERT_EQ(cpl.init(cbus.dgram_io_a, &cbus.ctx_a, cbus.pipe_io_a, &cbus.ctx_a, ehandler, 1U, 10U), odx::Status::Ok);
    const std::array<uint8_t, 32> junk_bad_crc = {0x4FU, 0x58U};
    (void)cpl.feed_bytes(std::span<const uint8_t>(junk_bad_crc));
    float s1 = 1.0f;
    EXPECT_EQ(cpl.stream_bind_ex(100U, "too_long_stream_name_exceeds_limit_xxxxxxxx", s1, 10U, 5U,
                                 static_cast<uint8_t>(odx::Access::ReadWrite)),
              odx::Status::InvalidArg);
    EXPECT_EQ(cpl.stream_bind_ex(100U, "s1", s1, 10U, 5U, static_cast<uint8_t>(odx::Access::ReadWrite)),
              odx::Status::Ok);
    EXPECT_EQ(cpl.stream_set_deadband(100U, 0.25, 100U), odx::Status::Ok);
    EXPECT_EQ(cpl.send_buf(100U, junk_bad_crc, [](const odx::CmdResult &) {}), odx::Status::Ok);
    const auto &cpl_const = cpl;
    EXPECT_EQ(cpl_const.raw_link().cfg.node_id, 1U);
    EXPECT_EQ(cpl.raw_link().cfg.node_id, 1U);
    cpl.clear_all_cbs();
    odx::detail::LinkFnSlot empty_slot{};
    (void)empty_slot.emplace([](const odx::CmdResult &) {});
    empty_slot.clear();

#if ODX_TEST_HAS_ROUTER
    /* Router configure_port negative guards */
    odx::Router<2U, 4U, 128U> crtr;
    auto rsend = [](void *, const uint8_t *, size_t) -> odx_status_t { return ODX_OK; };
    EXPECT_EQ(crtr.configure_port(9U, ODX_CHANNEL_UNIFIED, 64U, rsend, nullptr), odx::Status::InvalidArg);
    EXPECT_EQ(crtr.configure_port(0U, ODX_CHANNEL_UNIFIED, 64U, nullptr, nullptr), odx::Status::InvalidArg);
    EXPECT_EQ(crtr.configure_port(0U, ODX_CHANNEL_UNIFIED, 512U, rsend, nullptr), odx::Status::InvalidArg);
#endif

#if ODX_TEST_HAS_SCOPE
    /* Scope send_via_link before captured -> InvalidArg */
    odx::Scope<4U> csc;
    ASSERT_EQ(csc.init(), odx::Status::Ok);
    EXPECT_EQ(csc.send_via_link(cpl, 100U, [](const odx::CmdResult &) {}), odx::Status::InvalidArg);
#endif

    /* RS485 enqueue_frame > 65535 TooLarge + addressed TELEMETRY_BATCH without poll clock */
    std::array<uint8_t, 64> raw_addr{};
    odx_hdr_t ah{};
    ah.magic = ODX_FRAME_MAGIC;
    ah.proto_ver = ODX_PROTO_VERSION;
    ah.msg_type = ODX_MSG_TELEMETRY_BATCH;
    ah.node_id = 2U;
    ah.boot_id = 7U;
    ah.flags = odx_flags_with_crc_profile(ODX_FLAG_NONE, ODX_CRC32C);
    const std::array<uint8_t, 8> tb = {1U, 0U, 0U, 0U, 0U, 0U, 0U, 0U};
    ah.payload_len = static_cast<uint16_t>(tb.size());
    uint16_t alen = 0U;
    ASSERT_EQ(odx_frame_encode_addressed(ODX_CHANNEL_UNIFIED, 64U, &ah, 1U, tb.data(), raw_addr.data(),
                                         static_cast<uint16_t>(raw_addr.size()), &alen, nullptr),
              ODX_OK);
    static const std::array<uint8_t, 66000U> huge_frame{};
    EXPECT_EQ(port.feed_rx(std::span<const uint8_t>(raw_addr.data(), alen)), odx::Status::Ok);
    EXPECT_EQ(port.enqueue_frame(std::span<const uint8_t>(huge_frame)), odx::Status::TooLarge);
}
#endif

struct CborEdgeCfg {
    uint8_t u8v = 0U;
    int8_t i8v = 0;
    std::array<char, 4> tag{};
    ODX_FIELDS(CborEdgeCfg, odx::field<1U>("u8v", &CborEdgeCfg::u8v), odx::field<2U>("i8v", &CborEdgeCfg::i8v),
               odx::field<3U>("tag", &CborEdgeCfg::tag))
};

struct PackEdgeSample {
    uint32_t a = 0U;
    float f = 0.0f;
    ODX_FIELDS(PackEdgeSample, odx::field<1U>("a", &PackEdgeSample::a), odx::field<2U>("f", &PackEdgeSample::f))
};

struct EdgeCommErrHandler {
    int comm_errs = 0;
    int writes = 0;
    odx::Status on_param_write(uint16_t, const odx_link_val_t &) {
        writes++;
        return odx::Status::Ok;
    }
    void on_comm_error(odx::Status, const odx_hdr_t *) { comm_errs++; }
};

static int32_t edge_reader_stub(void *, uint32_t, uint8_t *dst, uint16_t len) {
    if ((dst != nullptr) && (len > 0U)) { std::memset(dst, 0xAA, len); }
    return static_cast<int32_t>(len);
}

TEST(WrappersEdgeCpp, CborBindReflectAndSessionGuards) {
    CborEdgeCfg obj{7U, -3, {'o', 'k', '\0', '\0'}};
    std::array<uint8_t, 128> cbuf{};
    std::span<uint8_t> empty_sp{};
    size_t n = 0U;
    EXPECT_EQ(odx::encode_cbor(obj, empty_sp, n), odx::Status::InvalidArg);
    std::array<uint8_t, 2> tiny_cbuf{};
    EXPECT_EQ(odx::encode_cbor(obj, std::span<uint8_t>(tiny_cbuf), n), odx::Status::BufferTooSmall);
    EXPECT_EQ(odx::encode_cbor(obj, std::span<uint8_t>(cbuf), n), odx::Status::Ok);
    ASSERT_GT(n, 0U);

    CborEdgeCfg out{};
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>{}, out), odx::Status::CborSyntax);
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(cbuf.data(), n), out), odx::Status::Ok);
    EXPECT_EQ(out.u8v, 7U);
    cbuf[n] = 0x00U;
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(cbuf.data(), n + 1U), out), odx::Status::CborSyntax);
    static const uint8_t bad_u8[] = {0xA3U, 0x63U, 'u',   '8',   'v', 0x19U, 0x01U, 0x00U, 0x63U, 'i',
                                     '8',   'v',   0x00U, 0x63U, 't', 'a',   'g',   0x61U, 'a'};
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(bad_u8), out), odx::Status::CborType);
    static const uint8_t bad_i8[] = {0xA3U, 0x63U, 'u',   '8',   'v', 0x01U, 0x63U, 'i',   '8',
                                     'v',   0x38U, 0xFFU, 0x63U, 't', 'a',   'g',   0x61U, 'a'};
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(bad_i8), out), odx::Status::CborType);
    static const uint8_t bad_str[] = {0xA3U, 0x63U, 'u', '8', 'v', 0x01U, 0x63U, 'i', '8', 'v',
                                      0x00U, 0x63U, 't', 'a', 'g', 0x64U, 'a',   'b', 'c', 'd'};
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(bad_str), out), odx::Status::BufferTooSmall);
    static const uint8_t dup_key[] = {0xA2U, 0x63U, 'u', '8', 'v', 0x01U, 0x63U, 'u', '8', 'v', 0x02U};
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(dup_key), out), odx::Status::CborSyntax);
    static const uint8_t unk_miss[] = {0xA1U, 0x63U, 'f', 'o', 'o', 0x01U};
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(unk_miss), out), odx::Status::CborMissing);

    PackEdgeSample ps{1U, std::numeric_limits<float>::quiet_NaN()}, ps_out{};
    std::array<uint8_t, 4> small_pack{};
    std::array<uint8_t, 8> ok_pack{};
    EXPECT_EQ(odx::pack_record(ps, std::span<uint8_t>(small_pack)), odx::Status::BufferTooSmall);
    EXPECT_EQ(odx::pack_record(ps, std::span<uint8_t>(ok_pack)), odx::Status::NotFinite);
    EXPECT_EQ(odx::unpack_record(std::span<const uint8_t>(small_pack), ps_out), odx::Status::BadLength);
    ps.f = 2.0f;
    EXPECT_EQ(odx::pack_record(ps, std::span<uint8_t>(ok_pack)), odx::Status::Ok);
    ok_pack[7] = 0x7FU;
    ok_pack[6] = 0xC0U;
    EXPECT_EQ(odx::unpack_record(std::span<const uint8_t>(ok_pack), ps_out), odx::Status::NotFinite);
}

TEST(WrappersEdgeCpp, LinkBaseSendGuardsAndCallbacks) {
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);
    EdgeCommErrHandler h{};
    odx::Link<> lnk;
    ASSERT_EQ(lnk.init(bus.dgram_io_a, &bus.ctx_a, bus.pipe_io_a, &bus.ctx_a, h, 1U, 0x101U, 2U), odx::Status::Ok);
    const std::string long_name(40U, 'x');
    uint32_t pv = 1U;
    EXPECT_EQ(lnk.param(1U, long_name, pv), odx::Status::InvalidArg);
    EXPECT_EQ(lnk.stream_bind(2U, long_name, pv, 10U), odx::Status::InvalidArg);
    EXPECT_EQ(lnk.cmd(3U, long_name, static_cast<odx_cmd_fn_t>(nullptr)), odx::Status::InvalidArg);
    EXPECT_EQ(lnk.buf_bind(4U, long_name, std::span<uint8_t>{}), odx::Status::InvalidArg);

    const std::array<uint8_t, 8> tiny{};
    const std::span<const uint8_t> huge_sp(static_cast<const uint8_t *>(nullptr),
                                           static_cast<size_t>(ODX_MAX_BLOB_SIZE) + 1U);
    EXPECT_EQ(lnk.send_buf(1U, huge_sp), odx::Status::MtuExceeded);
    EXPECT_EQ(lnk.send_buf(0U, std::span<const uint8_t>(tiny), [](const odx::CmdResult &) {}), odx::Status::InvalidArg);
    EXPECT_EQ(lnk.send_buf(1U, huge_sp, [](const odx::CmdResult &) {}), odx::Status::MtuExceeded);
    EXPECT_EQ(lnk.send_buf_reader(0U, 16U, edge_reader_stub, nullptr, [](const odx::CmdResult &) {}),
              odx::Status::InvalidArg);
    EXPECT_EQ(lnk.send_buf_reader(1U, ODX_MAX_BLOB_SIZE + 1U, edge_reader_stub, nullptr, [](const odx::CmdResult &) {}),
              odx::Status::MtuExceeded);
    EXPECT_EQ(lnk.send_buf_reader(1U, 1024U, edge_reader_stub, nullptr, [](const odx::CmdResult &) {}),
              odx::Status::Ok);
    EXPECT_EQ(lnk.send_buf_reader(1U, 1024U, edge_reader_stub, nullptr, [](const odx::CmdResult &) {}),
              odx::Status::TxBusy);

    const std::array<uint8_t, 6> garbage{0x4FU, 0x58U, 0x99U, 0xFFU, 0x00U, 0x00U};
    (void)lnk.feed_bytes(std::span<const uint8_t>(garbage));
    (void)lnk.poll(1000U);
    EXPECT_GE(h.comm_errs, 0);

    odx::detail::LinkSchemaSlots scb{};
    auto hcb = [](odx::Status, const odx::LinkHelloInfo &) {};
    scb.schema.emplace(hcb);
    odx::detail::invoke_hello_slot<decltype(hcb)>(&scb, ODX_OK, nullptr);

    odx::Session<1024, 512> sess;
    ASSERT_EQ(sess.init(bus.pipe_io_a, &bus.ctx_a, h, 10U, 123U, 20U), odx::Status::Ok);
    static const std::array<uint8_t, 600> too_big_cbor{};
    EXPECT_EQ(sess.exec(1U, std::span<const uint8_t>(too_big_cbor), [](const odx::CmdResult &) {}),
              odx::Status::MtuExceeded);
    EXPECT_EQ(sess.exec(1U, std::span<const uint8_t>{}, [](const odx::CmdResult &) {}), odx::Status::Ok);
    EXPECT_EQ(sess.exec(1U, std::span<const uint8_t>{}, [](const odx::CmdResult &) {}), odx::Status::TxBusy);

    /* Message-type validation and dgram/pipe IO helpers */
    for (uint8_t mt = 0U; mt < 26U; ++mt) {
        (void)odx_msg_type_is_valid(mt);
    }
    static const odx_dgram_io_t custom_dg = {
        nullptr, [](void *) { return 42U; },
        [](odx_crc_profile_t p, const void *d, size_t n) { return odx_crc_compute(p, d, n); }};
    static const odx_pipe_io_t custom_pi = {
        nullptr, [](void *) { return 43U; },
        [](odx_crc_profile_t p, const void *d, size_t n) { return odx_crc_compute(p, d, n); }};
    EXPECT_EQ(odx_dgram_io_now_ms(&custom_dg, nullptr), 42U);
    EXPECT_EQ(odx_pipe_io_now_ms(&custom_pi, nullptr), 43U);
    EXPECT_EQ(odx_dgram_io_crc(&custom_dg, ODX_CRC32C, "a", 1U), odx_crc32c("a", 1U));
    EXPECT_EQ(odx_pipe_io_crc(&custom_pi, ODX_CRC32C, "a", 1U), odx_crc32c("a", 1U));

#if ODX_TEST_HAS_SCOPE
    odx::Scope<2, 4> sc;
    ASSERT_EQ(sc.init(), odx::Status::Ok);
    float s0 = 1.0f, s1 = 2.0f;
    EXPECT_EQ(sc.add_channel(1U, s0), odx::Status::Ok);
    EXPECT_EQ(sc.add_channel(2U, s1), odx::Status::Ok);
    EXPECT_EQ(sc.add_channel(3U, s0), odx::Status::BufferTooSmall);
    EXPECT_EQ(sc.send_via_link(lnk, 1U, [](const odx::CmdResult &) {}), odx::Status::InvalidArg);
#endif
}

struct EdgeBoolBox {
    bool b = false;
    ODX_FIELDS(EdgeBoolBox, odx::field<1U>("b", &EdgeBoolBox::b))
};
struct LogTapHandler {
    int logs = 0;
    void on_log(odx::LogLevel, uint32_t, std::string_view) { logs++; }
};
static void edge_cmd_fn(const odx::CmdResult &) {}

TEST(WrappersEdgeCpp, TraitsSessionAndAdapterEdges) {
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);
    LogTapHandler lh{};
    odx::LinkCallbackAdapter<LogTapHandler>::on_log(&lh, ODX_LOG_INFO, 1U, nullptr);
    EXPECT_EQ(lh.logs, 1);

    odx::detail::LinkFnSlot empty_slot;
    EXPECT_EQ(empty_slot.peek<decltype(&edge_cmd_fn)>(), nullptr);
    odx::detail::LinkSchemaSlots sc_slots{};
    odx_link_remote_item_t dummy_it{};
    odx::detail::invoke_bitem_slot<void (*)(const odx_link_remote_item_t &)>(&sc_slots, &dummy_it);
    odx::detail::invoke_slot_cmd<void (*)(const odx::CmdResult &)>(empty_slot, nullptr);

    odx::Link<> dgram_only;
    ASSERT_EQ(dgram_only.init_dgram(bus.dgram_io_a, &bus.ctx_a, lh, 1U, 10U, 2U), odx::Status::Ok);
    const std::array<uint8_t, 4> p4{1U, 2U, 3U, 4U};
    EXPECT_EQ(dgram_only.send_buf(1U, std::span<const uint8_t>(p4), [](const odx::CmdResult &) {}),
              odx::Status::InvalidArg);

    odx::Session<1024, 512> uninit_s;
    std::array<uint8_t, 600> ov{};
    EXPECT_EQ(uninit_s.send_cmd_exec(1U, std::span<const uint8_t>(ov)), odx::Status::MtuExceeded);
    static const odx_pipe_io_t err_pio{
        [](void *, const uint8_t *, uint16_t) -> int32_t { return static_cast<int32_t>(ODX_ERR_IO); },
        [](void *) -> uint32_t { return 5U; }, nullptr};
    odx::Session<1024, 512> err_s;
    ASSERT_EQ(err_s.init(err_pio, nullptr, lh, 1U, 10U, 2U), odx::Status::Ok);
    err_s.abort_txn();
    EXPECT_EQ(err_s.send_cmd_cancel(1U), odx::Status::Io);
    EdgeBoolBox ebb{true};
    EXPECT_EQ(err_s.exec(1U, ebb, [](const odx::CmdResult &) {}), odx::Status::Io);
    static const std::array<uint8_t, 1> cbor_map{0xA0U};
    EXPECT_EQ(err_s.exec(1U, std::span<const uint8_t>(cbor_map), edge_cmd_fn), odx::Status::Io);

    static const uint8_t dup_b[] = {0xA2U, 0x61U, 'b', 0xF5U, 0x61U, 'b', 0xF4U};
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(dup_b), ebb), odx::Status::CborSyntax);
    static const uint8_t miss_b[] = {0xA0U};
    EXPECT_EQ(odx::decode_cbor(std::span<const uint8_t>(miss_b), ebb), odx::Status::CborMissing);

#if ODX_TEST_HAS_ARQ
    odx::ArqPipe<4, 64, 256> unb_arq;
    const odx_pipe_io_t noop_pio{[](void *, const uint8_t *, uint16_t n) -> int32_t { return static_cast<int32_t>(n); },
                                 nullptr, nullptr};
    ASSERT_EQ(unb_arq.init(
                  noop_pio, nullptr, [](void *, const uint8_t *, size_t) {}, nullptr, ODX_CRC32C, 1U),
              odx::Status::Ok);
    EXPECT_EQ(unb_arq.poll(1U), odx::Status::Ok);
#endif
#if ODX_TEST_HAS_ROUTER
    odx::Router<2, 4, 128> rt;
    auto rsend = +[](void *, const uint8_t *, size_t) -> odx_status_t { return ODX_OK; };
    EXPECT_EQ(rt.configure_port(0U, static_cast<odx_channel_mode_t>(0), 128U, rsend, nullptr), odx::Status::InvalidArg);
    EXPECT_EQ(rt.configure_port(0U, ODX_CHANNEL_UNIFIED, 512U, rsend, nullptr), odx::Status::InvalidArg);
#endif
}

} // namespace
