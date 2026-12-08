/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <vector>

#include "mock_io.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/ordatrix.hpp"
#if !defined(ODX_HAS_MODULE_GUARDS) || defined(ODX_TEST_HAS_SCOPE)
#define ODX_MOD_SCOPE 1
#include "ordatrix/odx_scope.hpp"
enum class ScopeNarrowU8 : uint8_t { Idle = 1U, Run = 2U };
ODX_ENUM(ScopeNarrowU8, Idle, Run);
enum class ScopeNarrowI16 : int16_t { Neg = -7, Pos = 11 };
ODX_ENUM(ScopeNarrowI16, Neg, Pos);
#else
#define ODX_MOD_SCOPE 0
#endif
#if !defined(ODX_HAS_MODULE_GUARDS) || defined(ODX_TEST_HAS_PERSIST)
#define ODX_MOD_PERSIST 1
#include "ordatrix/odx_persist.hpp"
#else
#define ODX_MOD_PERSIST 0
#endif
#if !defined(ODX_HAS_MODULE_GUARDS) || defined(ODX_TEST_HAS_OTA)
#define ODX_MOD_OTA 1
#include "ordatrix/odx_ota.hpp"
#else
#define ODX_MOD_OTA 0
#endif

namespace {

#if ODX_MOD_SCOPE
using ScopeType = odx::Scope<4U, 16U>;
static_assert(!std::is_copy_constructible_v<ScopeType>);
static_assert(!std::is_copy_assignable_v<ScopeType>);
static_assert(!std::is_move_constructible_v<ScopeType>);
static_assert(!std::is_move_assignable_v<ScopeType>);
#endif

#if ODX_MOD_PERSIST
using PersistType = odx::Persist<512U>;
static_assert(!std::is_copy_constructible_v<PersistType>);
static_assert(!std::is_copy_assignable_v<PersistType>);
static_assert(!std::is_move_constructible_v<PersistType>);
static_assert(!std::is_move_assignable_v<PersistType>);
#endif

#if ODX_MOD_OTA
static_assert(!std::is_copy_constructible_v<odx::OtaReceiver>);
static_assert(!std::is_copy_assignable_v<odx::OtaReceiver>);
static_assert(!std::is_move_constructible_v<odx::OtaReceiver>);
static_assert(!std::is_move_assignable_v<odx::OtaReceiver>);
#endif

struct CppModuleApp {
    odx_status_t on_cmd_exec(uint16_t, std::span<const uint8_t>) noexcept { return ODX_OK; }
};

#if ODX_MOD_PERSIST
struct NvSim {
    std::array<std::vector<uint8_t>, 2U> slots;
    NvSim() {
        slots[0].assign(512U, 0xFFU);
        slots[1].assign(512U, 0xFFU);
    }
};

odx_status_t nv_read(void *ctx, uint8_t slot, uint32_t offset, uint8_t *dst, size_t len) {
    auto *nv = static_cast<NvSim *>(ctx);
    if ((slot > 1U) || ((static_cast<size_t>(offset) + len) > nv->slots[slot].size())) { return ODX_ERR_INVALID_ARG; }
    std::memcpy(dst, nv->slots[slot].data() + offset, len);
    return ODX_OK;
}

odx_status_t nv_erase_write(void *ctx, uint8_t slot, const uint8_t *src, size_t len) {
    auto *nv = static_cast<NvSim *>(ctx);
    if ((slot > 1U) || (len > nv->slots[slot].size())) { return ODX_ERR_INVALID_ARG; }
    std::fill(nv->slots[slot].begin(), nv->slots[slot].end(), 0xFFU);
    std::memcpy(nv->slots[slot].data(), src, len);
    return ODX_OK;
}
#endif

#if ODX_MOD_OTA
struct OtaSim {
    std::vector<uint8_t> flash;
    bool erased = false;
    bool aborted = false;
    bool allow_sig = true;
    uint32_t committed_fw = 0U;
    uint32_t commit_calls = 0U;
};

odx_status_t ota_erase(void *ctx, uint32_t size) {
    auto *o = static_cast<OtaSim *>(ctx);
    o->flash.assign(size, 0xFFU);
    o->erased = true;
    o->aborted = false;
    return ODX_OK;
}

odx_status_t ota_write(void *ctx, uint32_t offset, const uint8_t *data, size_t len) {
    auto *o = static_cast<OtaSim *>(ctx);
    if ((static_cast<size_t>(offset) + len) > o->flash.size()) { return ODX_ERR_INVALID_ARG; }
    std::memcpy(o->flash.data() + offset, data, len);
    return ODX_OK;
}

void ota_abort(void *ctx) {
    auto *o = static_cast<OtaSim *>(ctx);
    o->aborted = true;
    std::fill(o->flash.begin(), o->flash.end(), 0xFFU);
}

bool ota_verify(void *ctx, uint32_t img_sz, uint32_t calc_crc, const uint8_t *) {
    auto *o = static_cast<OtaSim *>(ctx);
    return o->allow_sig && (img_sz > 0U) && (calc_crc != 0U);
}

void ota_on_commit(void *ctx, uint32_t img_sz, uint32_t) {
    auto *o = static_cast<OtaSim *>(ctx);
    o->commit_calls++;
    o->committed_fw = img_sz;
}
#endif

TEST(McuModulesCpp, ScopePersistAndOtaEndToEndOverLink) {
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);

    CppModuleApp n_app{}, h_app{};
    odx::Link<16U, 8U, 4096U, 4096U> node{};
    odx::Link<16U, 8U, 4096U, 4096U> host{};
    ASSERT_EQ(node.init(bus.transport_a, &bus.ctx_a, n_app, 1U, 0x1001U, 2U, 0U, 1024U, 1024U), odx::Status::Ok);
    ASSERT_EQ(host.init(bus.transport_b, &bus.ctx_b, h_app, 2U, 0x2002U, 1U, 0U, 1024U, 1024U), odx::Status::Ok);

    auto pump = [&](int steps) {
        for (int i = 0; i < steps; ++i) {
            odx_mock_bus_advance_ms(&bus, 1U);
            ASSERT_EQ(node.poll(bus.now_ms), odx::Status::Ok);
            ASSERT_EQ(host.poll(bus.now_ms), odx::Status::Ok);
        }
    };

    /* Connect host -> node */
    bool connected = false;
    ASSERT_EQ(host.connect_async(
                  500U, [&](odx::Status st, const odx::LinkHelloInfo &) { connected = (st == odx::Status::Ok); }),
              odx::Status::Ok);
    pump(12);
    ASSERT_TRUE(connected);

    /* 1. Persist A/B over C++ Link command */
#if ODX_MOD_PERSIST
    float kp = 2.5F;
    int32_t mode = 7;
    ASSERT_EQ(node.param<float>(1U, "kp", kp, 0.0F, 100.0F, odx::Access::ReadWrite), odx::Status::Ok);
    ASSERT_EQ(node.param<int32_t>(2U, "mode", mode, 0, 10, odx::Access::ReadWrite), odx::Status::Ok);

    NvSim nv{};
    const odx_persist_nv_io_t nv_io{nv_read, nv_erase_write, nullptr};
    PersistType persist{};
    ASSERT_EQ(persist.init(nv_io, &nv), odx::Status::Ok);
    ASSERT_EQ(persist.bind_cmd(node, 10U, "nv_cmd"), odx::Status::Ok);

    bool cmd_ok = false;
    ASSERT_EQ(host.cmd_send(10U, 0, false, 500U, [&](const odx::CmdResult &r) { cmd_ok = r.ok(); }), odx::Status::Ok);
    pump(12);
    ASSERT_TRUE(cmd_ok);

    kp = 99.0F;
    mode = 1;
    cmd_ok = false;
    ASSERT_EQ(host.cmd_send(10U, 1, false, 500U, [&](const odx::CmdResult &r) { cmd_ok = r.ok(); }), odx::Status::Ok);
    pump(12);
    ASSERT_TRUE(cmd_ok);
    EXPECT_FLOAT_EQ(kp, 2.5F);
    EXPECT_EQ(mode, 7);
#endif

    /* 2. Scope capture and zero-copy BLOB transfer */
#if ODX_MOD_SCOPE
    ScopeType scope{};
    ASSERT_EQ(scope.init(), odx::Status::Ok);
    float sig = 0.0F;
    uint32_t cnt = 0U;
    ASSERT_EQ(scope.add_channel(101U, sig), odx::Status::Ok);
    ASSERT_EQ(scope.add_channel(102U, cnt), odx::Status::Ok);
    odx_scope_trig_cfg_t tcfg{};
    tcfg.mode = ODX_SCOPE_TRIG_RISING;
    tcfg.channel_idx = 0U;
    tcfg.thresh_a = 5.0;
    tcfg.decimation = 1U;
    tcfg.pre_trigger_samples = 4U;
    ASSERT_EQ(scope.arm(tcfg), odx::Status::Ok);

    for (uint32_t i = 0U; i < 24U; ++i) {
        /* Raw pointers captured by scope.add_channel(); clang-analyzer misses cross-TU reads. */
        sig = static_cast<float>(i); /* NOLINT(clang-analyzer-deadcode.DeadStores) */
        cnt = i * 10U;               /* NOLINT(clang-analyzer-deadcode.DeadStores) */
        ASSERT_EQ(scope.tick(1000U + i), odx::Status::Ok);
    }
    ASSERT_EQ(scope.state(), ODX_SCOPE_STATE_CAPTURED);

    std::array<uint8_t, 2048U> scope_rx{};
    size_t scope_rx_len = 0U;
    bool scope_rx_done = false;
    struct ScopeCap {
        bool *done;
        size_t *len;
    } scap{&scope_rx_done, &scope_rx_len};
    ASSERT_EQ(host.buf_bind(
                  20U, "scope_rx", scope_rx, ODX_RW,
                  [](void *c, uint16_t, const uint8_t *, size_t l, odx_status_t st) {
                      if (st == ODX_OK) {
                          auto *p = static_cast<ScopeCap *>(c);
                          *p->done = true;
                          *p->len = l;
                      }
                  },
                  &scap),
              odx::Status::Ok);

    bool scope_tx_done = false;
    ASSERT_EQ(scope.send_via_link(node, 20U, [&](const odx::CmdResult &r) { scope_tx_done = r.ok(); }),
              odx::Status::Ok);
    pump(24);
    EXPECT_TRUE(scope_tx_done);
    EXPECT_TRUE(scope_rx_done);
    EXPECT_EQ(scope_rx_len, scope.export_size());
#endif

    /* 3. Signed OTA receiver + SBO commit over C++ Link */
#if ODX_MOD_OTA
    OtaSim osim{};
    const odx_ota_flash_io_t fio{ota_erase, ota_write, ota_abort};
    odx_ota_cfg_t ocfg{};
    ocfg.flash_io = &fio;
    ocfg.flash_ctx = &osim;
    ocfg.max_image_size = 2048U;
    ocfg.require_sbo_commit = true;
    ocfg.verify_image = ota_verify;
    ocfg.crypto_ctx = &osim;
    ocfg.on_commit = ota_on_commit;
    ocfg.app_ctx = &osim;

    odx::OtaReceiver ota{};
    ASSERT_EQ(ota.init(ocfg), odx::Status::Ok);
    ASSERT_EQ(ota.bind_link(node, 30U, "ota"), odx::Status::Ok);
    ASSERT_EQ(ota.bind_commit_cmd(node, 31U, "ota_commit"), odx::Status::Ok);

    std::array<uint8_t, 512U> img{};
    for (size_t i = 0U; i < img.size(); ++i) {
        img[i] = static_cast<uint8_t>(i ^ 0x5AU);
    }

    bool ota_sent = false;
    ASSERT_EQ(host.send_buf(30U, img, [&](const odx::CmdResult &r) { ota_sent = r.ok(); }), odx::Status::Ok);
    pump(24);
    ASSERT_TRUE(ota_sent);
    EXPECT_EQ(ota.state(), ODX_OTA_STATE_VERIFIED);
    EXPECT_EQ(ota.image_size(), img.size());
    EXPECT_EQ(ota.image_crc32c(), odx_crc32c(img.data(), img.size()));
    EXPECT_EQ(osim.commit_calls, 0U);
    EXPECT_EQ(std::memcmp(osim.flash.data(), img.data(), img.size()), 0);

    bool commit_ok = false;
    ASSERT_EQ(host.cmd_send(31U, 0, true, 500U, [&](const odx::CmdResult &r) { commit_ok = r.ok(); }), odx::Status::Ok);
    pump(12);
    EXPECT_TRUE(commit_ok);
    EXPECT_EQ(ota.state(), ODX_OTA_STATE_COMMITTED);
    EXPECT_EQ(osim.commit_calls, 1U);
    EXPECT_EQ(osim.committed_fw, img.size());
#endif
}

TEST(McuModulesCpp, OverflowAndFailClosedBounds) {
#if ODX_MOD_SCOPE
    std::array<uint8_t, 64U> dummy_buf{};
    odx_scope_t sc{};
    odx_scope_cfg_t ovf_cfg{dummy_buf.data(), SIZE_MAX, 0x40000001U};
    EXPECT_EQ(odx_scope_init(&sc, &ovf_cfg), ODX_ERR_INVALID_ARG);

    const uint32_t max_rows = (ODX_MAX_BLOB_SIZE - ODX_SCOPE_HDR_SIZE) / ODX_SCOPE_TS_SIZE;
    odx_scope_cfg_t ok_cfg{dummy_buf.data(), SIZE_MAX, max_rows};
    ASSERT_EQ(odx_scope_init(&sc, &ok_cfg), ODX_OK);
    float f = 0.0F;
    EXPECT_EQ(odx_scope_add_channel(&sc, 1U, ODX_VAL_F32, &f), ODX_ERR_TOO_LARGE);
#endif

#if ODX_MOD_OTA
    OtaSim osim{};
    const odx_ota_flash_io_t fio{ota_erase, ota_write, ota_abort};
    odx_ota_cfg_t ocfg{};
    ocfg.flash_io = &fio;
    ocfg.flash_ctx = &osim;
    ocfg.max_image_size = 64U;
    ocfg.verify_image = ota_verify;
    ocfg.crypto_ctx = &osim;
    odx::OtaReceiver ota{};
    ASSERT_EQ(ota.init(ocfg), odx::Status::Ok);

    std::array<uint8_t, 128U> over{};
    EXPECT_EQ(odx_ota_on_chunk(ota.c_ota(), 1U, 0U, over.data(), static_cast<uint16_t>(over.size())),
              ODX_ERR_TOO_LARGE);
    EXPECT_EQ(ota.state(), ODX_OTA_STATE_REJECTED);
    EXPECT_FALSE(osim.erased);
#endif
}

struct TelemetryCmdArgs {
    float gain;
    int32_t mode;
    ODX_FIELDS(TelemetryCmdArgs, odx::field<1>("gain", &TelemetryCmdArgs::gain),
               odx::field<2>("mode", &TelemetryCmdArgs::mode))
};

TEST(McuModulesCpp, UniformWrappersExecFillAndCallbacks) {
    struct SrvHandler {
        int32_t last_cmd{0};
        uint16_t buf_id{0U};
        uint16_t buf_len{0U};
        odx_status_t on_cmd_exec(uint16_t id, std::span<const uint8_t>) {
            last_cmd = static_cast<int32_t>(id);
            return ODX_OK;
        }
        odx_status_t on_cmd_prepare(uint16_t, std::span<const uint8_t>) { return ODX_OK; }
        odx_status_t on_cmd_commit(uint16_t) { return ODX_OK; }
        odx_status_t on_buf_single(const odx_hdr_t &h, std::span<const uint8_t> data) {
            buf_id = h.schema_or_cmd;
            buf_len = static_cast<uint16_t>(data.size());
            return ODX_OK;
        }
    };
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);
    SrvHandler srv_h{}, cli_h{};
    odx::Session<ODX_SESSION_MIN_RX_BUF, ODX_SESSION_MIN_TX_BUF> s_srv{}, s_cli{};
    ASSERT_EQ(s_srv.init(bus.pipe_io_a, &bus.ctx_a, srv_h, 1U, 10U, 2U), odx::Status::Ok);
    ASSERT_EQ(s_cli.init(bus.pipe_io_b, &bus.ctx_b, cli_h, 2U, 20U, 1U), odx::Status::Ok);
    const auto *cs_cli = &s_cli;
    EXPECT_EQ(cs_cli->raw(), s_cli.raw());

    bool cmd_done = false;
    TelemetryCmdArgs p{3.5F, 4};
    ASSERT_EQ(s_cli.exec(12U, p, [&](const odx::CmdResult &r) { cmd_done = r.ok(); }, 500U), odx::Status::Ok);
    std::array<uint8_t, 8U> sbuf{1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};
    ASSERT_EQ(odx_session_send_frame(s_cli.raw(), ODX_MSG_BUF_SINGLE, ODX_FLAG_NONE, 99U, 1U, 7U, sbuf.data(),
                                     static_cast<uint16_t>(sbuf.size())),
              ODX_OK);
    for (int i = 0; i < 6; ++i) {
        std::array<uint8_t, 512U> tmp{};
        while (true) {
            size_t n = odx_mock_pipe_pop(&bus.pipe_b_to_a, tmp.data(), tmp.size());
            if (n == 0U) { break; }
            ASSERT_EQ(s_srv.feed(std::span<const uint8_t>(tmp.data(), n)), odx::Status::Ok);
        }
        while (true) {
            size_t n = odx_mock_pipe_pop(&bus.pipe_a_to_b, tmp.data(), tmp.size());
            if (n == 0U) { break; }
            ASSERT_EQ(s_cli.feed(std::span<const uint8_t>(tmp.data(), n)), odx::Status::Ok);
        }
        ASSERT_EQ(s_srv.poll(static_cast<uint32_t>(i * 5)), odx::Status::Ok);
        ASSERT_EQ(s_cli.poll(static_cast<uint32_t>(i * 5 + 1)), odx::Status::Ok);
    }
    EXPECT_TRUE(cmd_done);
    EXPECT_EQ(srv_h.last_cmd, 12);
    EXPECT_EQ(srv_h.buf_id, 7U);
    EXPECT_EQ(srv_h.buf_len, 8U);

    odx::DgramTx<256U> dtx{};
    odx::DgramRx<256U> drx{};
    const auto *cdtx = &dtx;
    const auto *cdrx = &drx;
    EXPECT_EQ(cdtx->raw(), dtx.raw());
    EXPECT_EQ(cdrx->raw(), drx.raw());

    std::array<uint8_t, 32U> payload{};
    odx::BlobTx btx{};
    ASSERT_EQ(btx.init(s_cli, 5U, payload), odx::Status::Ok);
    const auto *cbtx = &btx;
    EXPECT_EQ(cbtx->raw(), btx.raw());
    EXPECT_GT(cbtx->raw()->chunk_size, 0U);

#if ODX_MOD_SCOPE
    odx::Scope<1U, 8U> sc{};
    ASSERT_EQ(sc.init(), odx::Status::Ok);
    float a = 1.0F, b = 2.0F;
    EXPECT_EQ(sc.add_channel(1U, a), odx::Status::Ok);
    EXPECT_EQ(sc.add_channel(2U, b), odx::Status::BufferTooSmall);
    const auto *csc = &sc;
    EXPECT_EQ(csc->raw(), sc.raw());
    EXPECT_EQ(csc->c_scope(), sc.c_scope());

    ScopeNarrowU8 ne = ScopeNarrowU8::Run;
    ScopeNarrowI16 ni = ScopeNarrowI16::Neg;
    odx::Scope<3U, 8U> nsc{};
    ASSERT_EQ(nsc.init(), odx::Status::Ok);
    EXPECT_EQ(nsc.add_channel(9U, ne), odx::Status::Ok);
    EXPECT_EQ(nsc.add_channel(10U, ni), odx::Status::Ok);
    const odx_scope_trig_cfg_t man{ODX_SCOPE_TRIG_MANUAL, 0U, 0.0, 0.0, 1U, 1U};
    ASSERT_EQ(nsc.arm(man), odx::Status::Ok);
    EXPECT_EQ(nsc.tick(120U), odx::Status::Ok);
    EXPECT_EQ(nsc.force_trigger(), odx::Status::Ok);
    for (uint32_t t = 121U; t < 130U; ++t) {
        EXPECT_EQ(nsc.tick(t), odx::Status::Ok);
    }
    EXPECT_EQ(nsc.c_scope()->state, ODX_SCOPE_STATE_CAPTURED);
    uint8_t cap_buf[256]{};
    const uint32_t exp_sz = odx_scope_export_size(nsc.c_scope());
    EXPECT_GT(exp_sz, 0U);
    EXPECT_GT(odx_scope_read_chunk(nsc.c_scope(), 0U, cap_buf, static_cast<uint16_t>(sizeof(cap_buf))), 0);

    uint32_t post_cap_u32 = 42U;
    ne = ScopeNarrowU8::Idle;
    ni = ScopeNarrowI16::Pos;
    EXPECT_EQ(nsc.add_channel(11U, post_cap_u32), odx::Status::Ok);
    EXPECT_EQ(nsc.state(), ODX_SCOPE_STATE_IDLE);
    ASSERT_EQ(nsc.arm(man), odx::Status::Ok);
    EXPECT_EQ(nsc.tick(200U), odx::Status::Ok);
    EXPECT_EQ(nsc.force_trigger(), odx::Status::Ok);
    for (uint32_t t = 201U; t < 210U; ++t) {
        EXPECT_EQ(nsc.tick(t), odx::Status::Ok);
    }
    EXPECT_EQ(nsc.state(), ODX_SCOPE_STATE_CAPTURED);
    const uint32_t row_off = static_cast<uint32_t>(ODX_SCOPE_HDR_SIZE + (3U * 4U));
    ASSERT_GE(odx_scope_read_chunk(nsc.c_scope(), row_off, cap_buf, static_cast<uint16_t>(sizeof(cap_buf))), 16);
    EXPECT_EQ(cap_buf[4], static_cast<uint8_t>(ScopeNarrowU8::Idle));
    EXPECT_EQ(cap_buf[12], 42U);
    EXPECT_EQ(ne, ScopeNarrowU8::Idle);
    EXPECT_EQ(ni, ScopeNarrowI16::Pos);
#endif

    odx_link_remote_item_t ri{};
    ri.id = 1U;
    ri.kind = static_cast<uint8_t>(ODX_LINK_KIND_STREAM);
    ri.val_type = static_cast<uint8_t>(ODX_VAL_F32);
    ri.period_ms = 20U;
    ri.min_period_ms = 5U;
    odx::LinkRemoteEntry rem = odx::LinkRemoteEntry::from_c(ri);
    EXPECT_EQ(rem.min_period_ms, 5U);
}

} // namespace
