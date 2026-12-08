/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#if defined(ODX_TEST_WITH_ARQ)
#include "ordatrix/odx_arq.hpp"
#endif
#include "ordatrix/odx_rs485.hpp"
#include "ordatrix/ordatrix.hpp"
#include "stm32_pwm_phaselock.h"

namespace {

struct WireEp {
    std::vector<uint8_t> active_tx;
    bool de_high = false;
    bool dma_active = false;
    uint32_t now_ms = 100U;
    void *arq_target = nullptr;
};

void ep_set_de(void *ctx, bool de_high) { static_cast<WireEp *>(ctx)->de_high = de_high; }

odx_status_t ep_dma_start(void *ctx, const uint8_t *data, uint16_t len) {
    auto *ep = static_cast<WireEp *>(ctx);
    if (ep->dma_active || (len == 0U)) { return ODX_ERR_TX_BUSY; }
    ep->active_tx.assign(data, data + len);
    ep->dma_active = true;
    return ODX_OK;
}

uint32_t ep_now_ms(void *ctx) { return static_cast<const WireEp *>(ctx)->now_ms; }

struct BusApp {
    int32_t target_gain = 10;
    float meas_cur = 0.0F;
};

TEST(Rs485Cpp, MultiDropLinkSelectPeerSboAndPiggybackStreams) {
    const odx_rs485_hw_t hw{ep_set_de, ep_dma_start, ep_now_ms, nullptr};
    WireEp ep_m{}, ep_s1{}, ep_s2{};

    odx::Rs485Port<2048U, 1024U, 128U> pm{};
    odx::Rs485Port<2048U, 1024U, 128U> ps1{};
    odx::Rs485Port<2048U, 1024U, 128U> ps2{};

    odx::Link<16U, 16U, 1024U, 1024U> lm{};
    odx::Link<16U, 16U, 1024U, 1024U> ls1{};
    odx::Link<16U, 16U, 1024U, 1024U> ls2{};
    BusApp app_m{}, app_s1{}, app_s2{};

    ASSERT_EQ(
        pm.init_link(ODX_RS485_MODE_RS485_MASTER, hw, &ep_m, lm, nullptr, nullptr, 10U, 0U, ODX_CHANNEL_UNIFIED, true),
        odx::Status::Ok);
    ASSERT_EQ(
        ps1.init_link(ODX_RS485_MODE_RS485_SLAVE, hw, &ep_s1, ls1, nullptr, nullptr, 1U, 0U, ODX_CHANNEL_UNIFIED, true),
        odx::Status::Ok);
    ASSERT_EQ(
        ps2.init_link(ODX_RS485_MODE_RS485_SLAVE, hw, &ep_s2, ls2, nullptr, nullptr, 2U, 0U, ODX_CHANNEL_UNIFIED, true),
        odx::Status::Ok);

    ASSERT_EQ(lm.init_unified(*pm.upper_pipe_io(), pm.upper_io_ctx(), app_m, 10U, 0xA0U, 1U, 500U, 0U, 0U,
                              ODX_SBO_DEFAULT_TTL_MS, 2000U),
              odx::Status::Ok);
    ASSERT_EQ(ls1.init_unified(*ps1.upper_pipe_io(), ps1.upper_io_ctx(), app_s1, 1U, 0xB1U, 10U, 500U, 0U, 0U,
                               ODX_SBO_DEFAULT_TTL_MS, 2000U),
              odx::Status::Ok);
    ASSERT_EQ(ls2.init_unified(*ps2.upper_pipe_io(), ps2.upper_io_ctx(), app_s2, 2U, 0xC2U, 10U, 500U, 0U, 0U,
                               ODX_SBO_DEFAULT_TTL_MS, 2000U),
              odx::Status::Ok);

    ASSERT_EQ(ls1.param<int32_t>(1U, "gain", app_s1.target_gain, 0, 100, odx::Access::ReadWriteSbo), odx::Status::Ok);
    ASSERT_EQ(ls2.param<int32_t>(1U, "gain", app_s2.target_gain, 0, 100, odx::Access::ReadWriteSbo), odx::Status::Ok);
    ASSERT_EQ(ls1.stream_bind<float>(2U, "cur", app_s1.meas_cur, 0U), odx::Status::Ok);
    ASSERT_EQ(ls2.stream_bind<float>(2U, "cur", app_s2.meas_cur, 0U), odx::Status::Ok);

    ASSERT_EQ(ls1.stream(2U, 3.25F, 50U), odx::Status::Ok);
    ASSERT_EQ(ls1.stream_flush(), odx::Status::Ok);
    ASSERT_EQ(ls2.stream(2U, 6.75F, 60U), odx::Status::Ok);
    ASSERT_EQ(ls2.stream_flush(), odx::Status::Ok);

    uint32_t clk = 100U;
    auto pump_bus = [&](auto &&pred) {
        for (int step = 0; step < 30 && !pred(); ++step) {
            clk += 2U;
            ep_m.now_ms = ep_s1.now_ms = ep_s2.now_ms = clk;
            if (ep_m.dma_active) {
                auto wire = ep_m.active_tx;
                ep_m.dma_active = false;
                EXPECT_EQ(pm.on_uart_tc(clk), odx::Status::Ok);
                EXPECT_EQ(pm.feed_rx(wire), odx::Status::Ok);
                EXPECT_EQ(ps1.feed_rx(wire), odx::Status::Ok);
                EXPECT_EQ(ps2.feed_rx(wire), odx::Status::Ok);
            }
            if (ep_s1.dma_active) {
                auto wire = ep_s1.active_tx;
                ep_s1.dma_active = false;
                EXPECT_EQ(ps1.on_uart_tc(clk), odx::Status::Ok);
                EXPECT_EQ(ps1.feed_rx(wire), odx::Status::Ok);
                EXPECT_EQ(ps2.feed_rx(wire), odx::Status::Ok);
                EXPECT_EQ(pm.feed_rx(wire), odx::Status::Ok);
            }
            if (ep_s2.dma_active) {
                auto wire = ep_s2.active_tx;
                ep_s2.dma_active = false;
                EXPECT_EQ(ps2.on_uart_tc(clk), odx::Status::Ok);
                EXPECT_EQ(ps1.feed_rx(wire), odx::Status::Ok);
                EXPECT_EQ(ps2.feed_rx(wire), odx::Status::Ok);
                EXPECT_EQ(pm.feed_rx(wire), odx::Status::Ok);
            }
            EXPECT_EQ(pm.poll(clk), odx::Status::Ok);
            (void)lm.poll(clk);
        }
    };

    auto interact_peer = [&](uint16_t peer_id, int32_t new_gain, float exp_cur) {
        lm.select_peer(peer_id);
        bool hdone = false;
        odx::Status hst = odx::Status::Io;
        ASSERT_EQ(lm.connect_async(1000U,
                                   [&](odx::Status st, const odx::LinkHelloInfo &) {
                                       hst = st;
                                       hdone = true;
                                   }),
                  odx::Status::Ok);
        pump_bus([&]() { return hdone; });
        ASSERT_TRUE(hdone);
        ASSERT_EQ(hst, odx::Status::Ok);

        bool pdone = false;
        odx::Status pst = odx::Status::Io;
        ASSERT_EQ(lm.param_set<int32_t>(1U, new_gain, true, 1000U,
                                        [&](const odx::CmdResult &r) {
                                            pst = r.status;
                                            pdone = true;
                                        }),
                  odx::Status::Ok);
        pump_bus([&]() { return pdone; });
        ASSERT_TRUE(pdone);
        ASSERT_EQ(pst, odx::Status::Ok);

        float cur = 0.0F;
        ASSERT_EQ(lm.stream_last<float>(2U, cur), odx::Status::Ok);
        EXPECT_NEAR(cur, exp_cur, 1e-3F);
    };

    interact_peer(1U, 42, 3.25F);
    EXPECT_EQ(app_s1.target_gain, 42);
    interact_peer(2U, 88, 6.75F);
    EXPECT_EQ(app_s2.target_gain, 88);
    EXPECT_GT(ps1.stats().piggyback_tx, 0U);
    EXPECT_GT(ps2.stats().piggyback_tx, 0U);
}

#if defined(ODX_TEST_WITH_ARQ)
TEST(Rs485Cpp, ArqPipeOverRs422FullDuplex) {
    const odx_rs485_hw_t hw{ep_set_de, ep_dma_start, ep_now_ms, nullptr};
    WireEp ep_a{}, ep_b{};
    odx::ArqPipe<4U, 64U, 512U> arq_a{};
    odx::ArqPipe<4U, 64U, 512U> arq_b{};
    ep_a.arq_target = &arq_a;
    ep_b.arq_target = &arq_b;

    odx::Rs485Port<1024U, 512U, 64U> rs_a{};
    odx::Rs485Port<1024U, 512U, 64U> rs_b{};
    auto raw_cb = [](void *ctx, const uint8_t *d, size_t l) {
        auto *ep = static_cast<WireEp *>(ctx);
        auto *arq = static_cast<odx::ArqPipe<4U, 64U, 512U> *>(ep->arq_target);
        EXPECT_EQ(arq->feed_raw(std::span<const uint8_t>(d, l)), odx::Status::Ok);
    };

    ASSERT_EQ(rs_a.init(ODX_RS485_MODE_RS422_FULL_DUPLEX, hw, &ep_a, 1U, nullptr, nullptr, &ep_a, 0U,
                        ODX_CHANNEL_UNIFIED, false, true, raw_cb),
              odx::Status::Ok);
    ASSERT_EQ(rs_b.init(ODX_RS485_MODE_RS422_FULL_DUPLEX, hw, &ep_b, 2U, nullptr, nullptr, &ep_b, 0U,
                        ODX_CHANNEL_UNIFIED, false, true, raw_cb),
              odx::Status::Ok);

    std::vector<uint8_t> deliv_a, deliv_b;
    auto push = [](void *c, const uint8_t *d, size_t l) {
        auto *v = static_cast<std::vector<uint8_t> *>(c);
        v->insert(v->end(), d, d + l);
    };
    ASSERT_EQ(
        arq_a.init(*rs_a.upper_pipe_io(), rs_a.upper_io_ctx(), push, &deliv_a, ODX_CRC32C, 1U, 0U, 20U, 10U, 200U, 0U),
        odx::Status::Ok);
    ASSERT_EQ(
        arq_b.init(*rs_b.upper_pipe_io(), rs_b.upper_io_ctx(), push, &deliv_b, ODX_CRC32C, 2U, 0U, 20U, 10U, 200U, 0U),
        odx::Status::Ok);

    const std::array<uint8_t, 12> msg{{'R', 'S', '4', '2', '2', '_', 'A', 'R', 'Q', '!', 0x5AU, 0xA5U}};
    ASSERT_EQ(odx_arq_write(arq_a.c_arq(), msg.data(), static_cast<uint16_t>(msg.size())), 12);

    bool injected_corrupt = false;
    uint32_t clk = 100U;
    for (int step = 0; step < 30 && deliv_b.size() < msg.size(); ++step) {
        clk += 15U;
        ep_a.now_ms = ep_b.now_ms = clk;
        if (ep_a.dma_active) {
            auto wire = ep_a.active_tx;
            ep_a.dma_active = false;
            EXPECT_EQ(rs_a.on_uart_tc(clk), odx::Status::Ok);
            if (!injected_corrupt && !wire.empty()) {
                wire[wire.size() / 2U] ^= 0xFFU;
                injected_corrupt = true;
            }
            EXPECT_EQ(rs_b.feed_rx(wire), odx::Status::Ok);
        }
        if (ep_b.dma_active) {
            auto wire = ep_b.active_tx;
            ep_b.dma_active = false;
            EXPECT_EQ(rs_b.on_uart_tc(clk), odx::Status::Ok);
            EXPECT_EQ(rs_a.feed_rx(wire), odx::Status::Ok);
        }
        EXPECT_EQ(arq_a.poll(clk), odx::Status::Ok);
        EXPECT_EQ(arq_b.poll(clk), odx::Status::Ok);
    }
    EXPECT_EQ(deliv_b, (std::vector<uint8_t>(msg.begin(), msg.end())));
}
#endif

TEST(Rs485Cpp, PwmPhaseLockEdgeCasesAndDisturbanceRelock) {
    odx_pwm_phaselock_t pl{};
    ASSERT_EQ(odx_pwm_phaselock_init(&pl, 1000U, 300, 48, 1, 64), ODX_OK);
    EXPECT_EQ(odx_pwm_phaselock_calibrate_delay(&pl, 200, 180, 210, 199), ODX_ERR_INVALID_ARG);
    ASSERT_EQ(odx_pwm_phaselock_calibrate_delay(&pl, 200, 180, 210, 200), ODX_OK);
    EXPECT_EQ(pl.line_delay_ticks, 0U); // Asymmetric negative RTT clamps to 0.

    ASSERT_EQ(odx_pwm_phaselock_calibrate_delay(&pl, 100, 130, 230, 260), ODX_OK);
    EXPECT_EQ(pl.line_delay_ticks, 30U);

    int64_t slave_phase = -450;
    for (int cyc = 0; cyc < 45; ++cyc) {
        if (cyc == 20) {
            ASSERT_TRUE(pl.locked);
            slave_phase += 220; // Step phase disturbance mid-run.
        }
        int64_t cap = (slave_phase + static_cast<int64_t>(pl.line_delay_ticks)) % 1000;
        if (cap < 0) { cap += 1000; }
        ASSERT_EQ(odx_pwm_phaselock_update(&pl, static_cast<uint32_t>(cap)), ODX_OK);
        if (cyc == 20) { EXPECT_FALSE(pl.locked); }
        slave_phase = (slave_phase - static_cast<int64_t>(pl.current_trim_ticks)) % 1000;
        if (slave_phase > 500) {
            slave_phase -= 1000;
        } else if (slave_phase < -500) {
            slave_phase += 1000;
        }
    }
    EXPECT_TRUE(pl.locked);
    EXPECT_LE(pl.last_phase_err_ticks, 1);
    EXPECT_GE(pl.last_phase_err_ticks, -1);
}

TEST(Rs485Cpp, MultiChunkBlobTransferWithSessionBackpressure) {
    struct BlobApp {
        uint32_t comm_errors = 0U;
        std::vector<uint8_t> done_data;
        void on_comm_error(odx::Status) { comm_errors++; }
    };
    const odx_rs485_hw_t hw{ep_set_de, ep_dma_start, ep_now_ms, nullptr};
    WireEp ep_m{}, ep_s{};
    // Tight 280B TX queue forces multi-frame odx_session_t TX chunks to exercise 0 backpressure!
    odx::Rs485Port<280U, 1024U, 64U> pm{};
    odx::Rs485Port<512U, 1024U, 64U> ps{};
    odx::Link<8U, 8U, 2048U, 4096U> lm{};
    odx::Link<8U, 8U, 2048U, 2048U> ls{};
    BlobApp app_m{}, app_s{};

    ASSERT_EQ(pm.init_link(ODX_RS485_MODE_RS485_MASTER, hw, &ep_m, lm, nullptr, nullptr, 10U, 256U, ODX_CHANNEL_UNIFIED,
                           true),
              odx::Status::Ok);
    ASSERT_EQ(
        ps.init_link(ODX_RS485_MODE_RS485_SLAVE, hw, &ep_s, ls, nullptr, nullptr, 1U, 256U, ODX_CHANNEL_UNIFIED, true),
        odx::Status::Ok);
    ASSERT_EQ(lm.init_unified(*pm.upper_pipe_io(), pm.upper_io_ctx(), app_m, 10U, 0xD0U, 1U, 500U, 0U, 0U,
                              ODX_SBO_DEFAULT_TTL_MS, 2000U, 0U, 0U, 256U),
              odx::Status::Ok);
    ASSERT_EQ(ls.init_unified(*ps.upper_pipe_io(), ps.upper_io_ctx(), app_s, 1U, 0xE1U, 10U, 500U, 0U, 0U,
                              ODX_SBO_DEFAULT_TTL_MS, 2000U, 0U, 0U, 256U),
              odx::Status::Ok);

    std::vector<uint8_t> rx_area(4096U, 0U);
    bool rx_done = false;
    struct RxCtx {
        std::vector<uint8_t> *dst;
        bool *done;
    } rctx{&rx_area, &rx_done};
    ASSERT_EQ(ls.buf_bind(
                  0x0202U, "img", rx_area, ODX_RW,
                  [](void *c, uint16_t, const uint8_t *d, size_t l, odx_status_t st) {
                      auto *rc = static_cast<RxCtx *>(c);
                      if (st == ODX_OK) {
                          rc->dst->assign(d, d + l);
                          *rc->done = true;
                      }
                  },
                  &rctx),
              odx::Status::Ok);

    uint32_t clk = 100U;
    auto pump = [&](auto &&pred, int max_steps) {
        for (int step = 0; step < max_steps && !pred(); ++step) {
            clk += 2U;
            ep_m.now_ms = ep_s.now_ms = clk;
            if (ep_m.dma_active) {
                auto w = ep_m.active_tx;
                ep_m.dma_active = false;
                EXPECT_EQ(pm.on_uart_tc(clk), odx::Status::Ok);
                EXPECT_EQ(pm.feed_rx(w), odx::Status::Ok);
                EXPECT_EQ(ps.feed_rx(w), odx::Status::Ok);
            }
            if (ep_s.dma_active) {
                auto w = ep_s.active_tx;
                ep_s.dma_active = false;
                EXPECT_EQ(ps.on_uart_tc(clk), odx::Status::Ok);
                EXPECT_EQ(ps.feed_rx(w), odx::Status::Ok);
                EXPECT_EQ(pm.feed_rx(w), odx::Status::Ok);
            }
            EXPECT_EQ(pm.poll(clk), odx::Status::Ok);
            (void)lm.poll(clk);
        }
    };

    lm.select_peer(1U);
    bool hdone = false;
    ASSERT_EQ(lm.connect_async(2000U,
                               [&](odx::Status st, const odx::LinkHelloInfo &) {
                                   if (st == odx::Status::Ok) { hdone = true; }
                               }),
              odx::Status::Ok);
    pump([&]() { return hdone; }, 30);
    ASSERT_TRUE(hdone);

    std::vector<uint8_t> blob(4096U);
    for (size_t i = 0U; i < blob.size(); ++i) {
        blob[i] = static_cast<uint8_t>((i * 29U) ^ 0xA5U);
    }
    bool blob_done = false;
    odx::Status blob_st = odx::Status::Io;
    ASSERT_EQ(lm.send_buf(0x0202U, blob,
                          [&](const odx::CmdResult &r) {
                              blob_st = r.status;
                              blob_done = true;
                          }),
              odx::Status::Ok);
    pump([&]() { return blob_done && rx_done; }, 200);
    ASSERT_TRUE(blob_done);
    ASSERT_TRUE(rx_done);
    EXPECT_EQ(blob_st, odx::Status::Ok);
    EXPECT_EQ(rx_area, blob);
    EXPECT_EQ(app_m.comm_errors, 0U);
    EXPECT_EQ(app_s.comm_errors, 0U);
}

TEST(Rs485Cpp, TrailingFragmentWaitTimeoutAndNestedAnsiRecovery) {
    struct Rec {
        std::vector<std::string> lines;
    } rec{};
    const odx_rs485_hw_t hw{ep_set_de, ep_dma_start, ep_now_ms, nullptr};
    WireEp ep_m{};
    odx::Rs485Port<516U, 512U, 64U> pm{};
    auto on_txt = [](void *c, const char *line, size_t len) { static_cast<Rec *>(c)->lines.emplace_back(line, len); };
    ASSERT_EQ(pm.init(ODX_RS485_MODE_RS485_MASTER, hw, &ep_m, 10U, nullptr, on_txt, &rec, 0U, ODX_CHANNEL_UNIFIED,
                      false, false, nullptr, 10U),
              odx::Status::Ok);

    // Master transmits addressed request -> TC -> enters MASTER_WAIT_SLAVE.
    uint8_t req[64], ack[64];
    uint16_t rlen = 0U, alen = 0U;
    const std::array<uint8_t, 2> p{{1U, 2U}};
    odx_hdr_t hreq{ODX_FRAME_MAGIC, 1U, ODX_MSG_CMD_EXEC, 10U, 0U, 1U, 1U, 0U, 0U, 2U};
    odx_hdr_t hack{ODX_FRAME_MAGIC, 1U, ODX_MSG_ACK, 1U, ODX_FLAG_IS_RESPONSE, 1U, 1U, 0U, 0U, 2U};
    ASSERT_EQ(
        odx_frame_encode_addressed(ODX_CHANNEL_UNIFIED, 512U, &hreq, 1U, p.data(), req, sizeof(req), &rlen, nullptr),
        ODX_OK);
    ASSERT_EQ(
        odx_frame_encode_addressed(ODX_CHANNEL_UNIFIED, 512U, &hack, 10U, p.data(), ack, sizeof(ack), &alen, nullptr),
        ODX_OK);
    ASSERT_EQ(pm.enqueue_frame(std::span<const uint8_t>(req, rlen)), odx::Status::Ok);
    ep_m.dma_active = false;
    ep_m.now_ms = 100U;
    ASSERT_EQ(pm.on_uart_tc(100U), odx::Status::Ok);
    ASSERT_EQ(pm.state(), ODX_RS485_STATE_MASTER_WAIT_SLAVE);

    // Slave ACK arrives followed by stray 0x4F noise byte + nested ANSI text on line.
    std::vector<uint8_t> burst(ack, ack + alen);
    burst.push_back(0x4FU);
    ep_m.now_ms = 102U;
    ASSERT_EQ(pm.feed_rx(burst), odx::Status::Ok);
    EXPECT_EQ(pm.state(), ODX_RS485_STATE_MASTER_WAIT_SLAVE);
    EXPECT_EQ(pm.poll(111U), odx::Status::Ok);
    EXPECT_EQ(pm.state(), ODX_RS485_STATE_MASTER_WAIT_SLAVE);
    EXPECT_EQ(pm.poll(112U), odx::Status::Ok);
    EXPECT_EQ(pm.state(), ODX_RS485_STATE_RX_LISTEN);
    EXPECT_EQ(pm.stats().slave_timeouts, 0U);

    // Interrupted ANSI CSI followed by nested "\x1b[31mWARN\x1b[0m\n" emits clean "WARN".
    odx::Rs485Port<516U, 512U, 64U> ptap{};
    ASSERT_EQ(ptap.init(ODX_RS485_MODE_RS422_FULL_DUPLEX, hw, &ep_m, 10U, nullptr, on_txt, &rec), odx::Status::Ok);
    const std::string ansi_nested = "\x1b[\x1b[31mWARN\x1b[0m\n";
    ASSERT_EQ(ptap.feed_rx(
                  std::span<const uint8_t>(reinterpret_cast<const uint8_t *>(ansi_nested.data()), ansi_nested.size())),
              odx::Status::Ok);
    ASSERT_EQ(rec.lines.size(), 1U);
    EXPECT_EQ(rec.lines[0], "WARN");

    // Oversized span enqueue_frame (> 65535), init_link fail rollback, and clockless dgram
    // fallback.
    static std::array<uint8_t, 65536U> huge{};
    EXPECT_EQ(ptap.enqueue_frame(huge), odx::Status::TooLarge);

    odx::Link<4U, 4U, 1024U, 512U> dl{};
    struct DummyApp {
    } dapp{};
    odx::Rs485Port<512U, 512U, 64U> pdgram{};
    const odx_rs485_hw_t hw_notick{ep_set_de, ep_dma_start, nullptr, nullptr};
    ASSERT_EQ(pdgram.init_link(ODX_RS485_MODE_RS422_FULL_DUPLEX, hw_notick, &ep_m, dl, nullptr, nullptr, 10U, 256U,
                               ODX_CHANNEL_UNIFIED, false),
              odx::Status::Ok);
    ASSERT_EQ(dl.init_unified(*pdgram.upper_pipe_io(), pdgram.upper_io_ctx(), dapp, 10U, 1U, 1U), odx::Status::Ok);
    // Destroy pipe RX/TX state slightly so feed_bytes fails and triggers dgram fallback when
    // clockless!
    std::vector<uint8_t> drec(4U, 0x11U);
    uint8_t dfr[128];
    uint16_t dfl = 0U;
    odx_hdr_t dh{ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_TELEMETRY_BATCH, 1U, 0U, 1U, 1U, 0U, 1U, 4U};
    ASSERT_EQ(odx_frame_encode(ODX_CHANNEL_UNIFIED, 256U, &dh, drec.data(), dfr, sizeof(dfr), &dfl, nullptr), ODX_OK);
    dl.raw()->has_pipe = false;
    EXPECT_EQ(pdgram.feed_rx(std::span<const uint8_t>(dfr, dfl)), odx::Status::Ok);

    // init_link fail rollback (max_frame too small).
    EXPECT_EQ(pdgram.init_link(ODX_RS485_MODE_RS422_FULL_DUPLEX, hw_notick, &ep_m, dl, nullptr, nullptr, 10U, 8U,
                               ODX_CHANNEL_UNIFIED, false),
              odx::Status::InvalidArg);
}

} // namespace
