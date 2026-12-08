/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_amp_shm.hpp"

#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>
#include <vector>

namespace {

TEST(AmpShmCpp, HighLevelParityCrc8FastZeroRttCacheAndNegativeGuards) {
    alignas(64) std::array<uint8_t, 8192> shm{};
    ASSERT_EQ(odx::AmpShmEndpoint::format(shm.data(), static_cast<uint32_t>(shm.size())), odx::Status::Ok);

    using NodeLink = odx::AmpShmLink<16U, 16U, 2048U, 1024U>;
    using HostLink = odx::AmpShmLink<16U, 16U, 2048U, 1024U>;

    struct BufRxCap {
        size_t len{0U};
        std::array<uint8_t, 128> bytes{};
    } buf_cap{};
    auto on_buf = [](void *ctx, uint16_t, const uint8_t *data, size_t len, odx_status_t st) {
        if ((st == ODX_OK) && (data != nullptr) && (len <= 128U)) {
            auto *c = static_cast<BufRxCap *>(ctx);
            c->len = len;
            std::memcpy(c->bytes.data(), data, len);
        }
    };

    float vref = 3.30F;
    float cur = 1.25F;
    int64_t cmd_arg = 0;
    auto cmd_fn = [&](int64_t a) -> odx::Status {
        cmd_arg = a;
        return odx::Status::Ok;
    };
    std::array<uint8_t, 128> rx_buf{};

    auto setup_node = [&](NodeLink &n, uint32_t boot_id, odx::Unit u, odx::SiPrefix pfx) {
        odx::AmpShmLinkOptions nopts{};
        nopts.expected_node_id = 2U;
        nopts.max_frame_size = 1024U;
        ASSERT_EQ(n.init(shm.data(), static_cast<uint32_t>(shm.size()), ODX_AMP_ROLE_CORE0, 1U, boot_id, nopts),
                  odx::Status::Ok);
        ASSERT_EQ(n.param(1U, "vref", vref, 0.0F, 5.0F, odx::Access::ReadWrite), odx::Status::Ok);
        ASSERT_EQ(n.set_unit(1U, u, pfx), odx::Status::Ok);
        ASSERT_EQ(n.stream_bind(2U, "cur", cur, 0U), odx::Status::Ok);
        ASSERT_EQ(n.set_unit(2U, odx::Unit::Ampere), odx::Status::Ok);
        ASSERT_EQ(n.cmd(3U, "reset", cmd_fn, odx::Access::ReadWriteSbo), odx::Status::Ok);
        ASSERT_EQ(n.buf_bind(4U, "cfg", rx_buf, ODX_RW, on_buf, &buf_cap), odx::Status::Ok);
    };

    NodeLink node;
    setup_node(node, 0xA001U, odx::Unit::Volt, odx::SiPrefix::Milli);
    const uint64_t h1 = node.catalog_hash();
    ASSERT_NE(h1, 0ULL);

    HostLink host;
    odx::AmpShmLinkOptions hopts{};
    hopts.expected_node_id = 1U;
    hopts.max_frame_size = 1024U;
    ASSERT_EQ(host.init(shm.data(), static_cast<uint32_t>(shm.size()), ODX_AMP_ROLE_CORE1, 2U, 0xB001U, hopts),
              odx::Status::Ok);

    uint32_t tick = 0U;
    auto pump_until = [&](auto &a, auto &b, const bool &done) {
        for (int i = 0; (i < 64) && !done; ++i) {
            (void)a.step(tick);
            (void)b.step(tick);
            tick += 5U;
        }
    };

    /* 1. Cold discover_async -> Crc8Fast + 1024 B + populated remote_catalog */
    bool d_done = false;
    odx::Status d_st = odx::Status::InvalidArg;
    ASSERT_EQ(host.discover_async(500U,
                                  [&](odx::Status st) {
                                      d_st = st;
                                      d_done = true;
                                  }),
              odx::Status::Ok);
    pump_until(node, host, d_done);
    ASSERT_TRUE(d_done);
    ASSERT_EQ(d_st, odx::Status::Ok);
    EXPECT_EQ(host.catalog_cache_hits(), 0U);
    EXPECT_EQ(host.raw()->active_crc_profile, ODX_CRC8_FAST);
    EXPECT_EQ(node.raw()->active_crc_profile, ODX_CRC8_FAST);
    EXPECT_EQ(host.raw()->negotiated_pipe_mtu, 1024U);
    EXPECT_EQ(node.raw()->negotiated_pipe_mtu, 1024U);
    EXPECT_EQ(host.remote_hello().crc_profile, odx::CrcProfile::Crc8Fast);
    ASSERT_EQ(host.remote_catalog().size(), 4U);

    const odx_link_remote_item_t *rv = host.find_remote("vref");
    ASSERT_NE(rv, nullptr);
    EXPECT_EQ(rv->id, 1U);
    EXPECT_EQ(rv->unit_code, static_cast<uint16_t>(odx::Unit::Volt));
    EXPECT_EQ(rv->si_prefix, static_cast<int8_t>(odx::SiPrefix::Milli));
    ASSERT_NE(host.find_remote(odx::LinkKind::Cmd, "reset"), nullptr);
    ASSERT_NE(host.find_remote(4U), nullptr);
    const uint64_t cold_frames = host.session_stats().frames_rx_ok;

    /* 2. Runtime forwarders: param_set, param_get_async, cmd_send, send_buf */
    bool set_done = false;
    bool get_done = false;
    bool cmd_done = false;
    bool buf_done = false;
    float got_v = 0.0F;
    ASSERT_EQ(host.param_set(1U, 4.15F, false, 500U, [&](const odx::CmdResult &r) { set_done = r.ok(); }),
              odx::Status::Ok);
    pump_until(node, host, set_done);
    ASSERT_TRUE(set_done);
    EXPECT_NEAR(vref, 4.15F, 1e-4F);

    ASSERT_EQ(host.param_get_async(1U, 500U,
                                   [&](odx::Status st, uint16_t id, const odx_link_val_t *val) {
                                       odx_link_val_t conv{};
                                       if (odx::ok(st) && (id == 1U) && (val != nullptr) &&
                                           (odx_link_val_convert(val, ODX_VAL_F32, &conv) == ODX_OK)) {
                                           got_v = conv.v.f32;
                                           get_done = true;
                                       }
                                   }),
              odx::Status::Ok);
    pump_until(node, host, get_done);
    ASSERT_TRUE(get_done);
    EXPECT_NEAR(got_v, 4.15F, 1e-4F);

    ASSERT_EQ(host.cmd_send(3U, 42, true, 500U, [&](const odx::CmdResult &r) { cmd_done = r.ok(); }), odx::Status::Ok);
    pump_until(node, host, cmd_done);
    ASSERT_TRUE(cmd_done);
    EXPECT_EQ(cmd_arg, 42);

    std::array<uint8_t, 96> cfg_tx{};
    for (size_t i = 0U; i < cfg_tx.size(); ++i) {
        cfg_tx[i] = static_cast<uint8_t>(i ^ 0x5AU);
    }
    ASSERT_EQ(host.send_buf(4U, cfg_tx, [&](const odx::CmdResult &r) { buf_done = r.ok(); }), odx::Status::Ok);
    pump_until(node, host, buf_done);
    ASSERT_TRUE(buf_done);
    ASSERT_EQ(buf_cap.len, cfg_tx.size());
    EXPECT_EQ(std::memcmp(buf_cap.bytes.data(), cfg_tx.data(), cfg_tx.size()), 0);

    ASSERT_EQ(node.stream(2U, 2.75F, tick), odx::Status::Ok);
    ASSERT_EQ(node.stream_flush(), odx::Status::Ok);
    float rx_cur = 0.0F;
    bool stream_done = false;
    for (int i = 0; (i < 16) && !stream_done; ++i) {
        (void)node.step(tick);
        (void)host.step(tick);
        tick += 5U;
        if (odx::ok(host.stream_last(2U, rx_cur))) { stream_done = true; }
    }
    ASSERT_TRUE(stream_done);
    EXPECT_NEAR(rx_cur, 2.75F, 1e-4F);

    /* 3. Node reboot + host re-attach with identical schema -> 0-RTT cache HIT (fewer frames, no
     * BROWSE) */
    setup_node(node, 0xA002U, odx::Unit::Volt, odx::SiPrefix::Milli);
    ASSERT_EQ(host.init(shm.data(), static_cast<uint32_t>(shm.size()), ODX_AMP_ROLE_CORE1, 2U, 0xB002U, hopts),
              odx::Status::Ok);
    EXPECT_EQ(node.catalog_hash(), h1);
    const uint64_t before_0rtt = host.session_stats().frames_rx_ok;
    d_done = false;
    ASSERT_EQ(host.discover_async(500U,
                                  [&](odx::Status st) {
                                      d_st = st;
                                      d_done = true;
                                  }),
              odx::Status::Ok);
    pump_until(node, host, d_done);
    ASSERT_TRUE(d_done);
    ASSERT_EQ(d_st, odx::Status::Ok);
    const uint64_t frames_0rtt = host.session_stats().frames_rx_ok - before_0rtt;
    EXPECT_EQ(host.catalog_cache_hits(), 1U);
    EXPECT_LT(frames_0rtt, cold_frames);
    ASSERT_EQ(host.remote_catalog().size(), 4U);

    /* 4. Live node reboot (peer announces boot via heartbeat) + unit change -> hash miss reloads
     * catalog */
    odx::AmpShmLinkOptions nopts_hb{};
    nopts_hb.expected_node_id = 2U;
    nopts_hb.max_frame_size = 1024U;
    nopts_hb.hb_interval_ms = 10U;
    nopts_hb.hb_timeout_ms = 200U;
    ASSERT_EQ(node.init(shm.data(), static_cast<uint32_t>(shm.size()), ODX_AMP_ROLE_CORE0, 1U, 0xA003U, nopts_hb),
              odx::Status::Ok);
    ASSERT_EQ(node.param(1U, "vref", vref, 0.0F, 5.0F, odx::Access::ReadWrite), odx::Status::Ok);
    ASSERT_EQ(node.set_unit(1U, odx::Unit::Watt, odx::SiPrefix::Kilo), odx::Status::Ok);
    ASSERT_EQ(node.stream_bind(2U, "cur", cur, 0U), odx::Status::Ok);
    ASSERT_EQ(node.set_unit(2U, odx::Unit::Ampere), odx::Status::Ok);
    ASSERT_EQ(node.cmd(3U, "reset", cmd_fn, odx::Access::ReadWriteSbo), odx::Status::Ok);
    ASSERT_EQ(node.buf_bind(4U, "cfg", rx_buf, ODX_RW, on_buf, &buf_cap), odx::Status::Ok);
    EXPECT_NE(node.catalog_hash(), h1);
    (void)node.step(tick);
    tick += 15U;
    (void)node.step(tick);
    (void)host.step(tick);
    tick += 5U;
    d_done = false;
    ASSERT_EQ(host.discover_async(500U,
                                  [&](odx::Status st) {
                                      d_st = st;
                                      d_done = true;
                                  }),
              odx::Status::Ok);
    pump_until(node, host, d_done);
    ASSERT_TRUE(d_done);
    ASSERT_EQ(d_st, odx::Status::Ok);
    EXPECT_EQ(host.catalog_cache_hits(), 1U);
    rv = host.find_remote("vref");
    ASSERT_NE(rv, nullptr);
    EXPECT_EQ(rv->unit_code, static_cast<uint16_t>(odx::Unit::Watt));
    EXPECT_EQ(rv->si_prefix, static_cast<int8_t>(odx::SiPrefix::Kilo));

    /* 5. Timeout clears remote_catalog() view cleanly */
    d_done = false;
    ASSERT_EQ(host.discover_async(40U,
                                  [&](odx::Status st) {
                                      d_st = st;
                                      d_done = true;
                                  }),
              odx::Status::Ok);
    for (int i = 0; (i < 32) && !d_done; ++i) {
        (void)host.step(tick);
        tick += 10U;
    }
    ASSERT_TRUE(d_done);
    EXPECT_EQ(d_st, odx::Status::Timeout);
    EXPECT_TRUE(host.remote_catalog().empty());
    EXPECT_EQ(host.find_remote("vref"), nullptr);

    /* 6. EntriesCap overflow returns BufferTooSmall and leaves remote_catalog() empty */
    ASSERT_EQ(odx::AmpShmEndpoint::format(shm.data(), static_cast<uint32_t>(shm.size())), odx::Status::Ok);
    setup_node(node, 0xA004U, odx::Unit::Volt, odx::SiPrefix::None);
    odx::AmpShmLink<2U, 2U, 1024U, 512U> tiny_host;
    odx::AmpShmLinkOptions tiny_hopts = hopts;
    tiny_hopts.max_frame_size = 512U;
    ASSERT_EQ(
        tiny_host.init(shm.data(), static_cast<uint32_t>(shm.size()), ODX_AMP_ROLE_CORE1, 2U, 0xB002U, tiny_hopts),
        odx::Status::Ok);
    d_done = false;
    ASSERT_EQ(tiny_host.discover_async(500U,
                                       [&](odx::Status st) {
                                           d_st = st;
                                           d_done = true;
                                       }),
              odx::Status::Ok);
    pump_until(node, tiny_host, d_done);
    ASSERT_TRUE(d_done);
    EXPECT_EQ(d_st, odx::Status::BufferTooSmall);
    EXPECT_TRUE(tiny_host.remote_catalog().empty());

    /* 7. expected_node_id mismatch on re-init clears cached remote_catalog & cache hits work
     * cleanly */
    hopts.expected_node_id = 99U;
    ASSERT_EQ(host.init(shm.data(), static_cast<uint32_t>(shm.size()), ODX_AMP_ROLE_CORE1, 2U, 0xB003U, hopts),
              odx::Status::Ok);
    EXPECT_TRUE(host.remote_catalog().empty());
    host.clear_catalog_cache();
    EXPECT_TRUE(host.remote_catalog().empty());
}

TEST(AmpShmCpp, PreHelloTelemetryAndSilentRebootRecovery) {
    alignas(64) std::array<uint8_t, 8192> shm{};
    ASSERT_EQ(odx::AmpShmEndpoint::format(shm.data(), static_cast<uint32_t>(shm.size())), odx::Status::Ok);
    using LinkT = odx::AmpShmLink<16U, 16U, 2048U, 1024U>;
    float vref = 1.0F, cur = 2.0F;
    std::array<uint8_t, 8> ring_buf{};
    uint32_t ring_rx_len = 0U;
    int64_t cmd_arg = 0;
    auto cmd_fn = [&](int64_t a) -> odx::Status {
        cmd_arg = a;
        return odx::Status::Ok;
    };
    auto bind_node = [&](LinkT &n, uint32_t boot_id, odx::CrcProfile prof, uint32_t stream_ms) {
        odx::AmpShmLinkOptions no{};
        no.expected_node_id = 2U;
        no.max_frame_size = 1024U;
        no.crc_profile = prof;
        ASSERT_EQ(n.init(shm.data(), static_cast<uint32_t>(shm.size()), ODX_AMP_ROLE_CORE0, 1U, boot_id, no),
                  odx::Status::Ok);
        ASSERT_EQ(n.param(1U, "vref", vref, 0.0F, 5.0F, odx::Access::ReadWrite), odx::Status::Ok);
        ASSERT_EQ(n.stream_bind(2U, "cur", cur, stream_ms), odx::Status::Ok);
        ASSERT_EQ(n.cmd(3U, "reset", cmd_fn, odx::Access::ReadWriteSbo), odx::Status::Ok);
        auto on_ring = [](void *ctx, uint16_t, const uint8_t *, size_t len, odx_status_t st) {
            if (st == ODX_OK) { *static_cast<uint32_t *>(ctx) = static_cast<uint32_t>(len); }
        };
        ASSERT_EQ(n.buf_bind(4U, "ring", ring_buf, ODX_RW, on_ring, &ring_rx_len), odx::Status::Ok);
    };
    LinkT node, host;
    bind_node(node, 0xA011U, odx::CrcProfile::Crc8Fast, 10U);
    odx::AmpShmLinkOptions ho{};
    ho.expected_node_id = 1U;
    ho.max_frame_size = 1024U;
    ho.crc_profile = odx::CrcProfile::Crc8Fast;
    ASSERT_EQ(host.init(shm.data(), static_cast<uint32_t>(shm.size()), ODX_AMP_ROLE_CORE1, 2U, 0xB011U, ho),
              odx::Status::Ok);
    uint32_t tick = 0U;
    auto pump_until = [&](const bool &done) {
        for (int i = 0; (i < 64) && !done; ++i) {
            (void)node.step(tick);
            (void)host.step(tick);
            tick += 5U;
        }
    };
    bool d_done = false, op_done = false;
    odx::Status d_st = odx::Status::InvalidArg;

    /* 1. Pre-HELLO periodic telemetry batch under Crc8Fast must not block HELLO */
    (void)node.step(tick);
    tick += 15U;
    (void)node.step(tick);
    (void)host.step(tick);
    tick += 5U;
    EXPECT_GE(host.session_stats().frames_rx_ok, 1U);
    ASSERT_EQ(host.discover_async(500U,
                                  [&](odx::Status st) {
                                      d_st = st;
                                      d_done = true;
                                  }),
              odx::Status::Ok);
    pump_until(d_done);
    ASSERT_TRUE(d_done);
    ASSERT_EQ(d_st, odx::Status::Ok);
    EXPECT_EQ(host.remote_catalog().size(), 4U);

    /* 2. Live silent reboot (same CRC8_FAST, hb=0, no host re-init) -> 1st call Ok + cmds work */
    bind_node(node, 0xA012U, odx::CrcProfile::Crc8Fast, 10U);
    d_done = false;
    ASSERT_EQ(host.discover_async(500U,
                                  [&](odx::Status st) {
                                      d_st = st;
                                      d_done = true;
                                  }),
              odx::Status::Ok);
    pump_until(d_done);
    ASSERT_TRUE(d_done);
    ASSERT_EQ(d_st, odx::Status::Ok);
    EXPECT_EQ(host.catalog_cache_hits(), 1U);
    op_done = false;
    ASSERT_EQ(host.param_set(1U, 2.5F, false, 500U, [&](const odx::CmdResult &r) { op_done = r.ok(); }),
              odx::Status::Ok);
    pump_until(op_done);
    ASSERT_TRUE(op_done);
    EXPECT_NEAR(vref, 2.5F, 1e-4F);
    op_done = false;
    ASSERT_EQ(host.cmd_send(3U, 77, true, 500U, [&](const odx::CmdResult &r) { op_done = r.ok(); }), odx::Status::Ok);
    pump_until(op_done);
    ASSERT_TRUE(op_done);
    EXPECT_EQ(cmd_arg, 77);

    /* 3. Silent reboot into Crc16K4 -> 1st call Timeout clears stale CRC latch, 2nd call Ok */
    bind_node(node, 0xA013U, odx::CrcProfile::Crc16K4, 0U);
    d_done = false;
    ASSERT_EQ(host.discover_async(40U,
                                  [&](odx::Status st) {
                                      d_st = st;
                                      d_done = true;
                                  }),
              odx::Status::Ok);
    for (int i = 0; (i < 16) && !d_done; ++i) {
        (void)node.step(tick);
        (void)host.step(tick);
        tick += 10U;
    }
    ASSERT_TRUE(d_done);
    EXPECT_EQ(d_st, odx::Status::Timeout);
    EXPECT_EQ(host.raw()->active_crc_profile, ODX_CRC8_FAST);
    d_done = false;
    ASSERT_EQ(host.discover_async(500U,
                                  [&](odx::Status st) {
                                      d_st = st;
                                      d_done = true;
                                  }),
              odx::Status::Ok);
    pump_until(d_done);
    ASSERT_TRUE(d_done);
    ASSERT_EQ(d_st, odx::Status::Ok);
    EXPECT_EQ(host.session_stats().peer_reboots, 2U);
    EXPECT_EQ(host.raw()->active_crc_profile, ODX_CRC16_K4);
    EXPECT_EQ(node.raw()->active_crc_profile, ODX_CRC16_K4);
    op_done = false;
    ASSERT_EQ(host.param_set(1U, 3.25F, false, 500U, [&](const odx::CmdResult &r) { op_done = r.ok(); }),
              odx::Status::Ok);
    pump_until(op_done);
    ASSERT_TRUE(op_done);
    EXPECT_NEAR(vref, 3.25F, 1e-4F);

    /* 4. Name-based RPC + stream_rx/stream_last resolved through discovered catalog (explicit IDs 1, 2, 3) */
    EXPECT_EQ(host.find_remote_id("vref", odx::LinkKind::Param), 1U);
    EXPECT_EQ(host.find_remote_id("cur", odx::LinkKind::Stream), 2U);
    EXPECT_EQ(host.find_remote_id("reset", odx::LinkKind::Cmd), 3U);
    float cur_rx = 0.0F;
    ASSERT_EQ(host.stream_rx(cur_rx, "cur"), odx::Status::Ok);
    ASSERT_EQ(node.stream(2U, 9.75F, 555U), odx::Status::Ok);
    for (int i = 0; (i < 16) && (std::fabs(cur_rx - 9.75F) > 1e-4F); ++i) {
        (void)node.step(tick);
        (void)host.step(tick);
        tick += 5U;
    }
    float got_cur = 0.0F;
    uint32_t tick_cur = 0U;
    ASSERT_EQ(host.stream_last("cur", got_cur, &tick_cur), odx::Status::Ok);
    EXPECT_NEAR(got_cur, 9.75F, 1e-4F);
    EXPECT_NEAR(cur_rx, 9.75F, 1e-4F);
    EXPECT_EQ(tick_cur, 555U);

    op_done = false;
    ASSERT_EQ(host.param_set("vref", 2.75F, [&](const odx::CmdResult &r) { op_done = r.ok(); }), odx::Status::Ok);
    pump_until(op_done);
    ASSERT_TRUE(op_done);
    EXPECT_NEAR(vref, 2.75F, 1e-4F);

    bool pg_done = false;
    float pg_v = 0.0F;
    ASSERT_EQ(host.param_get<float>("vref",
                                    [&](odx::Status st, float val) {
                                        pg_done = odx::ok(st);
                                        pg_v = val;
                                    }),
              odx::Status::Ok);
    pump_until(pg_done);
    ASSERT_TRUE(pg_done);
    EXPECT_NEAR(pg_v, 2.75F, 1e-4F);

    op_done = false;
    ASSERT_EQ(host.cmd_send("reset", 99, [&](const odx::CmdResult &r) { op_done = r.ok(); }), odx::Status::Ok);
    pump_until(op_done);
    ASSERT_TRUE(op_done);
    EXPECT_EQ(cmd_arg, 99);

    EXPECT_EQ(host.find_remote_id("ring", odx::LinkKind::Buf), 4U);
    constexpr std::array<uint8_t, 4> kRingPayload{0x11U, 0x22U, 0x33U, 0x44U};
    auto reader = [](void *ctx, uint32_t offset, uint8_t *dst, uint16_t max_len) -> int32_t {
        const auto *src = static_cast<const std::array<uint8_t, 4> *>(ctx);
        if (offset >= src->size()) { return 0; }
        const uint16_t n = (static_cast<uint32_t>(max_len) > (src->size() - offset))
                               ? static_cast<uint16_t>(src->size() - offset)
                               : max_len;
        if ((n > 0U) && (dst != nullptr)) { std::memcpy(dst, src->data() + offset, n); }
        return static_cast<int32_t>(n);
    };
    op_done = false;
    ASSERT_EQ(host.send_reader_async("ring", static_cast<uint32_t>(kRingPayload.size()), reader,
                                     const_cast<std::array<uint8_t, 4> *>(&kRingPayload),
                                     [&](const odx::CmdResult &r) { op_done = r.ok(); }),
              odx::Status::Ok);
    pump_until(op_done);
    ASSERT_TRUE(op_done);
    EXPECT_EQ(ring_rx_len, 4U);
    EXPECT_EQ(ring_buf[0], 0x11U);
    EXPECT_EQ(ring_buf[3], 0x44U);
}

} /* namespace */
