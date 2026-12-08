/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "mock_io.h"
#include "ordatrix/ordatrix.hpp"

#ifdef ODX_TEST_HAS_SOCKET
#include "ordatrix/odx_socket.hpp"
#endif
#ifdef ODX_TEST_HAS_SERIAL
#include "ordatrix/odx_serial.hpp"
#endif
#ifdef ODX_TEST_HAS_AMP_SHM
#include "ordatrix/odx_amp_shm.hpp"
#endif
#ifdef ODX_TEST_HAS_RS485
#include "ordatrix/odx_rs485_node.hpp"
#endif
#ifdef ODX_TEST_HAS_SCOPE
#include "ordatrix/odx_scope.hpp"
#endif
#ifdef ODX_TEST_HAS_PERSIST
#include "ordatrix/odx_persist.hpp"
#endif
#ifdef ODX_TEST_HAS_OTA
#include "ordatrix/odx_ota.hpp"
#endif

namespace {

enum class ObMode : uint8_t { Stop = 0U, Auto = 1U, Manual = 2U };
ODX_ENUM(ObMode, Stop, Auto, Manual);

void pump_links(odx_mock_bus_t &bus, odx::LinkBase &a, odx::LinkBase &b, int steps = 20) {
    std::array<uint8_t, ODX_MAX_FRAME_SIZE + 16U> buf{};
    for (int i = 0; i < steps; ++i) {
        size_t n = odx_mock_pipe_pop(&bus.pipe_a_to_b, buf.data(), buf.size());
        if (n > 0U) { (void)b.feed_bytes(std::span<const uint8_t>(buf.data(), n)); }
        n = odx_mock_pipe_pop(&bus.pipe_b_to_a, buf.data(), buf.size());
        if (n > 0U) { (void)a.feed_bytes(std::span<const uint8_t>(buf.data(), n)); }
        uint16_t dlen = 0U;
        while (odx_mock_dgram_pop(&bus.dgram_a_to_b, buf.data(), &dlen)) {
            (void)b.feed_dgram(std::span<const uint8_t>(buf.data(), dlen), bus.now_ms);
        }
        while (odx_mock_dgram_pop(&bus.dgram_b_to_a, buf.data(), &dlen)) {
            (void)a.feed_dgram(std::span<const uint8_t>(buf.data(), dlen), bus.now_ms);
        }
        (void)a.poll();
        (void)b.poll();
        odx_mock_bus_advance_ms(&bus, 1U);
    }
}

TEST(OneButtonCpp, StatusStringsResultAndModeFlagsProtection) {
    EXPECT_STREQ(odx::to_string(odx::Status::Ok), "OK");
    EXPECT_STREQ(odx::to_string(odx::Status::ReadOnly), "READ_ONLY");
    EXPECT_STREQ(odx::to_string(odx::Status::OutOfRange), "OUT_OF_RANGE");
    EXPECT_STREQ(odx::to_string(static_cast<odx::Status>(-777)), "UNKNOWN");

    odx::Result<int16_t> r{odx::Status::Ok, -123};
    EXPECT_TRUE(r.ok());
    EXPECT_TRUE(static_cast<bool>(r));
    EXPECT_EQ(r.value, -123);
    EXPECT_EQ(*r, -123);
    EXPECT_EQ(r.value_or(0), -123);
    const odx::Result<int16_t> err_r{odx::Status::Timeout, 5};
    EXPECT_EQ(err_r.value_or(-9), -9);

    odx::ModeFlags mf = odx::ModeFlags::ReadWrite;
    mf |= odx::ModeFlags::Sbo;
    EXPECT_EQ(odx::Sbo, odx::DoubleConfirm);
    EXPECT_EQ((odx::ModeFlags::ReadWrite & odx::ModeFlags::Sbo), odx::ModeFlags::Fast);
    odx::ModeFlags mf_disjoint = odx::ModeFlags::ReadWrite;
    mf_disjoint &= odx::ModeFlags::Sbo;
    EXPECT_EQ(mf_disjoint, odx::ModeFlags::Fast);
    EXPECT_TRUE((mf & odx::ModeFlags::Sbo) != odx::ModeFlags::Fast);

    odx::Link<16, 16> node;
    float kp = 1.0F;
    EXPECT_NE(node.param(kp, "sbo", odx::ModeFlags::ReadWrite | odx::ModeFlags::Sbo), odx::Status::Ok);
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);
    ASSERT_EQ(node.start(bus.transport_a, &bus.ctx_a), odx::Status::Ok);
    EXPECT_NE(node.raw()->session.cfg.boot_id, 0U);
    EXPECT_EQ(node.raw()->cfg.node_id, 1U);

    /* Raw legacy ODX_* access bits passed via ModeFlags must be rejected */
    EXPECT_EQ(node.param(kp, "bad1", static_cast<odx::ModeFlags>(ODX_LINK_SBO)), odx::Status::InvalidArg);
    EXPECT_EQ(node.param(kp, "bad2", static_cast<odx::ModeFlags>(0x8000U)), odx::Status::InvalidArg);
    EXPECT_EQ(node.param(kp, "bad3", static_cast<odx::ModeFlags>(0x8040U)), odx::Status::InvalidArg);
    EXPECT_EQ(node.param(kp, "good_sbo", mf), odx::Status::Ok);
}

TEST(OneButtonCpp, NarrowIntegersAndAsyncLinkVerbs) {
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);
    odx::Link<32, 32> srv;
    odx::Link<32, 32> cli;
    ASSERT_EQ(srv.start(bus.transport_a, &bus.ctx_a, odx::LinkOptions{.node_id = 10U}), odx::Status::Ok);
    ASSERT_EQ(cli.start(bus.transport_b, &bus.ctx_b, odx::LinkOptions{.node_id = 20U}), odx::Status::Ok);

    int8_t i8v = -10;
    uint8_t u8v = 200U;
    int16_t i16v = -3000;
    uint16_t u16v = 40000U;
    int8_t rxi8 = 0;
    uint16_t rxu16 = 0U;
    int64_t last_arg = 0;

    ASSERT_EQ(srv.param(i8v, "i8p"), odx::Status::Ok);
    ASSERT_EQ(srv.param(u8v, "u8p"), odx::Status::Ok);
    ASSERT_EQ(srv.param(i16v, "i16p"), odx::Status::Ok);
    ASSERT_EQ(srv.param(u16v, "u16p", odx::Sbo), odx::Status::Ok);
    ASSERT_EQ(srv.stream(i8v, "i8s", odx::Reliable), odx::Status::Ok);
    ASSERT_EQ(srv.stream(u16v, "u16s", odx::Reliable), odx::Status::Ok);
    ASSERT_EQ(cli.stream_rx(rxi8, "i8s"), odx::Status::Ok);
    ASSERT_EQ(cli.stream_rx(rxu16, "u16s"), odx::Status::Ok);
    ASSERT_EQ(srv.cmd(
                  "bump",
                  [&](int64_t a) {
                      last_arg = a;
                      return odx::Status::Ok;
                  },
                  odx::Sbo),
              odx::Status::Ok);

    ASSERT_EQ(srv.push("i8s", int8_t{-99}), odx::Status::Ok);
    ASSERT_EQ(srv.push("u16s", uint16_t{65000U}), odx::Status::Ok);
    pump_links(bus, srv, cli);
    EXPECT_EQ(rxi8, -99);
    EXPECT_EQ(rxu16, 65000U);

    odx::Status set_st = odx::Status::Timeout;
    ASSERT_EQ(cli.set_async(
                  "u16p", uint16_t{55555U}, [&](const odx::CmdResult &r) { set_st = r.status; }, odx::Sbo),
              odx::Status::Ok);
    pump_links(bus, srv, cli);
    EXPECT_EQ(set_st, odx::Status::Ok);
    EXPECT_EQ(u16v, 55555U);

    /* Overflow unboxing for int8_t returns OutOfRange */
    odx::LinkValueTraits<int8_t>::unbox(odx::LinkValueTraits<int32_t>::box(200), rxi8);
    EXPECT_EQ(odx::LinkValueTraits<int8_t>::unbox(odx::LinkValueTraits<int32_t>::box(200), rxi8),
              odx::Status::OutOfRange);
    EXPECT_EQ(odx::LinkValueTraits<uint8_t>::unbox(odx::LinkValueTraits<float>::box(1.0F), u8v), odx::Status::CborType);

    uint16_t got_u16 = 0U;
    odx::Status get_st = odx::Status::Timeout;
    ASSERT_EQ(cli.get_async<uint16_t>("u16p",
                                      [&](odx::Status st, uint16_t v) {
                                          get_st = st;
                                          got_u16 = v;
                                      }),
              odx::Status::Ok);
    pump_links(bus, srv, cli);
    EXPECT_EQ(get_st, odx::Status::Ok);
    EXPECT_EQ(got_u16, 55555U);

    odx::Status cal_st = odx::Status::Timeout;
    ASSERT_EQ(cli.call_async("bump", 314, [&](const odx::CmdResult &r) { cal_st = r.status; }), odx::Status::Ok);
    pump_links(bus, srv, cli);
    EXPECT_EQ(cal_st, odx::Status::Ok);
    EXPECT_EQ(last_arg, 314);
}

#if defined(ODX_TEST_HAS_SOCKET) && defined(ODX_TEST_HAS_OTA) && defined(ODX_TEST_HAS_PERSIST) &&                      \
    defined(ODX_TEST_HAS_SCOPE)
struct TestNvStore {
    std::array<std::vector<uint8_t>, 2> slots{std::vector<uint8_t>(1024U, 0xFFU), std::vector<uint8_t>(1024U, 0xFFU)};
};

odx_status_t nv_read(void *ctx, uint8_t slot, uint32_t off, uint8_t *dst, size_t len) {
    auto *st = static_cast<TestNvStore *>(ctx);
    if ((slot >= 2U) || (off + len > st->slots[slot].size())) { return ODX_ERR_INVALID_ARG; }
    std::memcpy(dst, st->slots[slot].data() + off, len);
    return ODX_OK;
}

odx_status_t nv_write(void *ctx, uint8_t slot, const uint8_t *src, size_t len) {
    auto *st = static_cast<TestNvStore *>(ctx);
    if ((slot >= 2U) || (len > st->slots[slot].size())) { return ODX_ERR_INVALID_ARG; }
    std::fill(st->slots[slot].begin(), st->slots[slot].end(), 0xFFU);
    std::memcpy(st->slots[slot].data(), src, len);
    return ODX_OK;
}

struct TestFlash {
    std::vector<uint8_t> mem{};
    std::atomic<bool> erased{false};
    std::atomic<bool> committed{false};
};

odx_status_t fl_erase(void *ctx, uint32_t sz) {
    auto *f = static_cast<TestFlash *>(ctx);
    f->mem.assign(sz, 0xFFU);
    f->erased.store(true, std::memory_order_release);
    return ODX_OK;
}
odx_status_t fl_write(void *ctx, uint32_t off, const uint8_t *d, size_t len) {
    auto *f = static_cast<TestFlash *>(ctx);
    if ((off + len) > f->mem.size()) { return ODX_ERR_INVALID_ARG; }
    std::memcpy(f->mem.data() + off, d, len);
    return ODX_OK;
}
void fl_abort(void *ctx) { static_cast<TestFlash *>(ctx)->erased.store(false, std::memory_order_release); }
bool verify_sig(void *, uint32_t, uint32_t, const uint8_t *) { return true; }
void on_ota_commit(void *ctx, uint32_t, uint32_t) {
    static_cast<TestFlash *>(ctx)->committed.store(true, std::memory_order_release);
}

TEST(OneButtonCpp, SocketEndToEndVerbsOtaPersistAndScope) {
    odx::SocketLink node(odx::SocketLinkOptions{.auto_worker = true});
    std::atomic<int16_t> gain{42};
    std::atomic<ObMode> mode{ObMode::Stop};
    std::atomic<int64_t> cal_val{0};
    std::atomic<int8_t> ro_i8{9};

    ASSERT_EQ(node.param(gain, "gain", int16_t{-100}, int16_t{100}, odx::Sbo), odx::Status::Ok);
    ASSERT_EQ(node.param(mode, "mode"), odx::Status::Ok);
    ASSERT_EQ(node.param(ro_i8, "ro_i8", odx::ModeFlags::ReadOnly), odx::Status::Ok);
    ASSERT_EQ(node.cmd(
                  "cal",
                  [&](int64_t a) {
                      cal_val.store(a);
                      return odx::Status::Ok;
                  },
                  odx::Sbo),
              odx::Status::Ok);

    TestNvStore nv{};
    const odx_persist_nv_io_t nv_io{nv_read, nv_write, nullptr};
    odx::Persist<1024U> persist;
    ASSERT_EQ(persist.init(nv_io, &nv), odx::Status::Ok);
    ASSERT_EQ(persist.bind(node, "nv"), odx::Status::Ok);
    std::atomic<bool> reent_ok{false};
    ASSERT_EQ(node.cmd("reent_chk",
                       [&](int64_t) {
                           const bool s1 = (persist.save(node) == odx::Status::TxBusy);
                           const bool s2 = (persist.load(node) == odx::Status::TxBusy);
                           const bool s3 = (node.with_raw_link([](odx_link_t &) { return odx::Status::Ok; }) ==
                                            odx::Status::TxBusy);
                           reent_ok.store(s1 && s2 && s3, std::memory_order_release);
                           return odx::Status::Ok;
                       }),
              odx::Status::Ok);

    TestFlash flash{};
    const odx_ota_flash_io_t fio{fl_erase, fl_write, fl_abort};
    odx_ota_cfg_t ocfg{};
    ocfg.flash_io = &fio;
    ocfg.flash_ctx = &flash;
    ocfg.max_image_size = 4096U;
    ocfg.require_sbo_commit = true;
    ocfg.verify_image = verify_sig;
    ocfg.on_commit = on_ota_commit;
    ocfg.app_ctx = &flash;
    odx::OtaReceiver ota;
    ASSERT_EQ(ota.init(ocfg), odx::Status::Ok);
    ASSERT_EQ(ota.bind(node, "fw_ota"), odx::Status::Ok);
    ASSERT_EQ(ota.bind_commit(node, "fw_commit"), odx::Status::Ok);

    std::array<uint8_t, 512> scope_rx{};
    std::atomic<size_t> scope_rx_len{0U};
    EXPECT_EQ(node.buf_bind("bad_buf_sbo", scope_rx, odx::ModeFlags::Sbo), odx::Status::InvalidArg);
    EXPECT_EQ(node.buf_bind("bad_buf_conflict", scope_rx, odx::ModeFlags::ReadOnly | odx::ModeFlags::ReadWrite),
              odx::Status::InvalidArg);
    ASSERT_EQ(node.buf_bind(
                  "scope_rx", scope_rx, odx::ModeFlags::ReadWrite,
                  [](void *ctx, uint16_t, const uint8_t *, size_t len, odx_status_t st) {
                      if (st == ODX_OK) {
                          static_cast<std::atomic<size_t> *>(ctx)->store(len, std::memory_order_release);
                      }
                  },
                  &scope_rx_len),
              odx::Status::Ok);

    std::atomic<uint32_t> sym_blob_len{0U};
    ASSERT_EQ(node.blob_bind_sink(
                  "sym_blob", [](void *, uint16_t, uint32_t, const uint8_t *, uint16_t) { return ODX_OK; },
                  [](void *ctx, uint16_t, uint32_t total, uint32_t) {
                      static_cast<std::atomic<uint32_t> *>(ctx)->store(total, std::memory_order_release);
                      return ODX_OK;
                  },
                  nullptr, &sym_blob_len),
              odx::Status::Ok);

    ASSERT_EQ(node.listen("127.0.0.1", 0U), odx::Status::Ok);

    odx::SocketLink host(odx::SocketLinkOptions{.auto_worker = true});
    ASSERT_EQ(host.connect("127.0.0.1", node.tcp_port()), odx::Status::Ok);

    EXPECT_EQ(host.set("gain", int16_t{75}), odx::Status::Ok);
    const auto rg = host.get<int16_t>("gain");
    EXPECT_TRUE(rg.ok());
    EXPECT_EQ(*rg, 75);
    EXPECT_EQ(host.get_or<int16_t>("missing_x", int16_t{-7}), -7);
    EXPECT_EQ(host.set("gain", int16_t{200}), odx::Status::OutOfRange);
    EXPECT_EQ(host.set("ro_i8", int8_t{1}), odx::Status::ReadOnly);
    EXPECT_EQ(host.set("mode", "Manual"), odx::Status::Ok);
    EXPECT_EQ(mode.load(), ObMode::Manual);
    EXPECT_EQ(host.call("cal", 99, odx::Sbo), odx::Status::Ok);
    EXPECT_EQ(cal_val.load(), 99);

    /* Persist save & load roundtrip via RPC, const SocketLink&, atomic no-clobber, and reentrancy */
    EXPECT_EQ(host.call("nv", 0, odx::Sbo), odx::Status::Ok);
    gain.store(12);
    EXPECT_EQ(persist.save(node), odx::Status::Ok);
    gain.store(0);
    odx_persist_report_t rep{};
    EXPECT_EQ(persist.load(node, &rep), odx::Status::Ok);
    EXPECT_EQ(gain.load(), 12);

    const odx::SocketLink &cref = node;
    gain.store(17);
    EXPECT_EQ(persist.save(cref), odx::Status::Ok);
    EXPECT_TRUE(cref.with_raw_link([](const odx_link_t &raw) { return raw.entry_count > 0U; }));
    gain.store(0);
    EXPECT_EQ(persist.load(node, &rep), odx::Status::Ok);
    EXPECT_EQ(gain.load(), 17);

    /* Read-only mutable with_raw_link must not clobber concurrent std::atomic store */
    EXPECT_TRUE(node.with_raw_link([&](odx_link_t &raw) {
        gain.store(33, std::memory_order_relaxed);
        return raw.entry_count > 0U;
    }));
    EXPECT_EQ(gain.load(std::memory_order_acquire), 33);

    EXPECT_EQ(host.call("reent_chk", 0), odx::Status::Ok);
    EXPECT_TRUE(reent_ok.load(std::memory_order_acquire));

    /* Stream raw OTA image via host.send("fw_ota", ...) */
    std::vector<uint8_t> payload{0x11U, 0x22U, 0x33U, 0x44U, 0x55U};
    EXPECT_EQ(host.send("fw_ota", payload), odx::Status::Ok);
    EXPECT_EQ(node.with_raw_link([&](odx_link_t &) { return ota.state(); }), ODX_OTA_STATE_VERIFIED);
    EXPECT_EQ(node.with_raw_link([&](odx_link_t &) { return ota.image_size(); }), payload.size());
    EXPECT_TRUE(flash.erased.load(std::memory_order_acquire));
    EXPECT_EQ(host.call("fw_commit", odx::Sbo), odx::Status::Ok);
    EXPECT_TRUE(flash.committed.load(std::memory_order_acquire));

    /* Scope capturing int8_t & uint16_t sent via scope.send(host, "scope_rx") */
    odx::Scope<4, 8> sc;
    ASSERT_EQ(sc.init(), odx::Status::Ok);
    int8_t s_i8 = -12;
    uint16_t s_u16 = 500U;
    ASSERT_EQ(sc.add_channel(1U, s_i8), odx::Status::Ok);
    ASSERT_EQ(sc.add_channel(2U, s_u16), odx::Status::Ok);
    odx_scope_trig_cfg_t tcfg{};
    tcfg.mode = ODX_SCOPE_TRIG_MANUAL;
    tcfg.decimation = 1U;
    tcfg.pre_trigger_samples = 1U;
    ASSERT_EQ(sc.arm(tcfg), odx::Status::Ok);
    ASSERT_EQ(sc.tick(10U), odx::Status::Ok);
    ASSERT_EQ(sc.force_trigger(), odx::Status::Ok);
    for (uint32_t t = 20U; (t < 100U) && (sc.state() != ODX_SCOPE_STATE_CAPTURED); t += 10U) {
        ASSERT_EQ(sc.tick(t), odx::Status::Ok);
    }
    EXPECT_EQ(sc.state(), ODX_SCOPE_STATE_CAPTURED);
    EXPECT_EQ(sc.send(host, "scope_rx"), odx::Status::Ok);
    EXPECT_GT(scope_rx_len.load(std::memory_order_acquire), 0U);

    /* Symbolic send_reader on SocketLink */
    static constexpr std::array<uint8_t, 5U> kRdrData{1U, 2U, 3U, 4U, 5U};
    auto rdr_fn = [](void *ctx, uint32_t off, uint8_t *dst, uint16_t len) -> int32_t {
        const auto *arr = static_cast<const std::array<uint8_t, 5U> *>(ctx);
        if (off >= arr->size()) { return 0; }
        const uint16_t n =
            (static_cast<uint32_t>(len) > (arr->size() - off)) ? static_cast<uint16_t>(arr->size() - off) : len;
        std::memcpy(dst, arr->data() + off, n);
        return static_cast<int32_t>(n);
    };
    EXPECT_EQ(host.send_reader("sym_blob", static_cast<uint32_t>(kRdrData.size()), rdr_fn,
                               const_cast<std::array<uint8_t, 5U> *>(&kRdrData)),
              odx::Status::Ok);
    EXPECT_EQ(sym_blob_len.load(std::memory_order_acquire), 5U);

    host.stop();
    node.stop();
}
#endif

#if defined(ODX_TEST_HAS_AMP_SHM) && defined(ODX_TEST_HAS_RS485)
TEST(OneButtonCpp, FacadeStartPollSymmetry) {
    alignas(64) std::array<uint8_t, 4096U> shm{};
    ASSERT_EQ(odx::AmpShmEndpoint::format(shm.data(), static_cast<uint32_t>(shm.size())), odx::Status::Ok);
    odx::AmpShmLink<16, 16> a;
    odx::AmpShmLink<16, 16> b;
    ASSERT_EQ(a.start(shm.data(), static_cast<uint32_t>(shm.size()), ODX_AMP_ROLE_CORE0, uint16_t{1U}, uint32_t{0x11U}),
              odx::Status::Ok);
    ASSERT_EQ(b.start(shm.data(), static_cast<uint32_t>(shm.size()), ODX_AMP_ROLE_CORE1, uint16_t{2U}, uint32_t{0x22U}),
              odx::Status::Ok);
    int8_t tx_v = -3;
    int8_t rx_v = 0;
    ASSERT_EQ(a.param(tx_v, "v", odx::Sbo), odx::Status::Ok);
    ASSERT_EQ(
        b.blob_bind_sink("link_blob", [](void *, uint16_t, uint32_t, const uint8_t *, uint16_t) { return ODX_OK; }),
        odx::Status::Ok);
    static constexpr std::array<uint8_t, 4U> kAsyncRdr{9U, 8U, 7U, 6U};
    auto async_rdr = [](void *ctx, uint32_t off, uint8_t *dst, uint16_t len) -> int32_t {
        const auto *arr = static_cast<const std::array<uint8_t, 4U> *>(ctx);
        if (off >= arr->size()) { return 0; }
        const uint16_t n =
            (static_cast<uint32_t>(len) > (arr->size() - off)) ? static_cast<uint16_t>(arr->size() - off) : len;
        std::memcpy(dst, arr->data() + off, n);
        return static_cast<int32_t>(n);
    };
    EXPECT_EQ(a.send_reader_async("link_blob", 4U, async_rdr, const_cast<std::array<uint8_t, 4U> *>(&kAsyncRdr)),
              odx::Status::Ok);
    ASSERT_EQ(b.stream_rx(rx_v, "sv"), odx::Status::Ok);
    ASSERT_EQ(a.stream(tx_v, "sv", odx::Reliable), odx::Status::Ok);
    ASSERT_EQ(a.push("sv", int8_t{-44}), odx::Status::Ok);
    for (int i = 0; i < 8; ++i) {
        ASSERT_EQ(a.poll(), odx::Status::Ok);
        ASSERT_EQ(b.poll(), odx::Status::Ok);
    }
    EXPECT_EQ(rx_v, -44);

    static uint32_t s_tick = 10U;
    static const odx_rs485_hw_t hw_stub{
        [](void *, bool) {},
        [](void *, const uint8_t *, uint16_t) -> odx_status_t { return ODX_OK; },
        [](void *) -> uint32_t { return s_tick; },
        nullptr,
    };
    odx::Rs485Node<> rs;
    ASSERT_EQ(rs.start(hw_stub, nullptr, odx::Rs485NodeOptions{.mode = ODX_RS485_MODE_RS485_SLAVE}), odx::Status::Ok);
    EXPECT_EQ(rs.raw()->cfg.node_id, 1U);
    EXPECT_NE(rs.raw()->session.cfg.boot_id, 0U);
    EXPECT_EQ(rs.poll(), odx::Status::Ok);
    EXPECT_EQ(
        rs.blob_bind_sink("rs_blob", [](void *, uint16_t, uint32_t, const uint8_t *, uint16_t) { return ODX_OK; }),
        odx::Status::Ok);
    EXPECT_EQ(rs.send_reader_async("rs_blob", 4U, async_rdr, const_cast<std::array<uint8_t, 4U> *>(&kAsyncRdr)),
              odx::Status::Ok);
    EXPECT_EQ(a.send_buf_reader(0U, 4U, async_rdr, nullptr, nullptr, nullptr, ODX_QOS_BULK), odx::Status::InvalidArg);
    EXPECT_EQ(rs.send_buf_reader(0U, 4U, async_rdr, nullptr), odx::Status::InvalidArg);
}
#endif

} /* namespace */
