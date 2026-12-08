/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <deque>
#include <vector>

#include "ordatrix/ordatrix.hpp"
#include "ordatrix/odx_arq.hpp"

namespace {

struct WireFrame {
    uint32_t deliver_ms = 0U;
    std::vector<uint8_t> bytes;
};

struct NoisyWireChannel {
    std::deque<WireFrame> q;
    uint32_t now_ms = 100U;
    uint32_t rng = 0x13572468U;
    uint32_t latency_ms = 10U;
    uint32_t loss_pct = 12U;
    uint32_t injected_faults = 0U;

    uint32_t next_rand() noexcept {
        rng = rng * 1664525U + 1013904223U;
        return rng;
    }

    void push(const uint8_t *data, size_t len) {
        std::vector<uint8_t> pkt(data, data + len);
        uint32_t roll = (next_rand() >> 16U) % 100U;
        if (roll < (loss_pct / 2U)) {
            injected_faults++;
            return;
        }
        if (roll < loss_pct && !pkt.empty()) {
            pkt[next_rand() % pkt.size()] ^= static_cast<uint8_t>(1U << (next_rand() & 7U));
            injected_faults++;
        }
        q.push_back(WireFrame{now_ms + latency_ms, std::move(pkt)});
    }
};

struct WireEndpoint {
    NoisyWireChannel *tx_wire = nullptr;
    uint32_t *clock_ms = nullptr;
};

int32_t wire_send(void *ctx, const uint8_t *data, uint16_t len) {
    auto *ep = static_cast<WireEndpoint *>(ctx);
    ep->tx_wire->push(data, len);
    return static_cast<int32_t>(len);
}

uint32_t wire_tick(void *ctx) { return *static_cast<WireEndpoint *>(ctx)->clock_ms; }

struct AppHandler {
    std::vector<uint8_t> last_blob;
    uint16_t last_blob_id = 0U;
    uint32_t blob_aborts = 0U;
    int32_t sbo_state = 0;

    void on_blob_done(uint16_t id, const uint8_t *data, uint32_t len) {
        last_blob_id = id;
        last_blob.assign(data, data + len);
    }
    void on_blob_abort(uint16_t, odx_status_t) { blob_aborts++; }
};

TEST(ArqBlobCpp, FullStackLinkDiscoverSboAnd32KiBBlobOver12PctFaultyWire) {
    NoisyWireChannel h2n_wire{};
    NoisyWireChannel n2h_wire{};
    uint32_t sim_clock = 100U;
    WireEndpoint h_ep{&h2n_wire, &sim_clock};
    WireEndpoint n_ep{&n2h_wire, &sim_clock};
    odx_pipe_io_t raw_io{wire_send, wire_tick, nullptr};

    odx::ArqPipe<8U, 256U, 1024U> host_arq{};
    odx::ArqPipe<8U, 256U, 1024U> node_arq{};
    AppHandler host_app{};
    AppHandler node_app{};

    odx::Link<16U, 16U, 4096U, 4096U> host_link{};
    odx::Link<16U, 16U, 4096U, 4096U> node_link{};

    ASSERT_EQ(host_arq.init(raw_io, &h_ep, host_link, odx::CrcProfile::Crc32c, 0x1010U), odx::Status::Ok);
    ASSERT_EQ(node_arq.init(raw_io, &n_ep, node_link, odx::CrcProfile::Crc32c, 0x2020U), odx::Status::Ok);

    ASSERT_EQ(host_link.init_unified(*host_arq.upper_pipe_io(), host_arq.upper_io_ctx(), host_app, 1U, 0x11112222U, 2U,
                                     500U, 0U, 0U, ODX_SBO_DEFAULT_TTL_MS, 5000U, 0U, 0U, 512U),
              odx::Status::Ok);
    ASSERT_EQ(node_link.init_unified(*node_arq.upper_pipe_io(), node_arq.upper_io_ctx(), node_app, 2U, 0x33334444U, 1U,
                                     500U, 0U, 0U, ODX_SBO_DEFAULT_TTL_MS, 5000U, 0U, 0U, 512U),
              odx::Status::Ok);

    ASSERT_EQ(node_link.param<int32_t>(1U, "relay", node_app.sbo_state, 0, 10, odx::Access::ReadWriteSbo),
              odx::Status::Ok);
    std::vector<uint8_t> rx_area(32768U, 0U);
    ASSERT_EQ(node_link.buf_bind(
                  0x0101U, "fw", rx_area, ODX_RW,
                  [](void *c, uint16_t id, const uint8_t *d, size_t l, odx_status_t st) {
                      auto *app = static_cast<AppHandler *>(c);
                      if (st == ODX_OK) {
                          app->on_blob_done(id, d, static_cast<uint32_t>(l));
                      } else {
                          app->on_blob_abort(id, st);
                      }
                  },
                  &node_app),
              odx::Status::Ok);

    auto pump = [&](auto &&pred, int max_steps) {
        for (int step = 0; step < max_steps && !pred(); ++step) {
            sim_clock += 5U;
            h2n_wire.now_ms = sim_clock;
            n2h_wire.now_ms = sim_clock;
            while (!h2n_wire.q.empty() && (h2n_wire.q.front().deliver_ms <= sim_clock)) {
                auto f = std::move(h2n_wire.q.front());
                h2n_wire.q.pop_front();
                EXPECT_EQ(node_arq.feed_raw(f.bytes), odx::Status::Ok);
            }
            while (!n2h_wire.q.empty() && (n2h_wire.q.front().deliver_ms <= sim_clock)) {
                auto f = std::move(n2h_wire.q.front());
                n2h_wire.q.pop_front();
                EXPECT_EQ(host_arq.feed_raw(f.bytes), odx::Status::Ok);
            }
            EXPECT_EQ(host_arq.poll(sim_clock), odx::Status::Ok);
            EXPECT_EQ(node_arq.poll(sim_clock), odx::Status::Ok);
            (void)host_link.poll(sim_clock);
            (void)node_link.poll(sim_clock);
        }
    };

    bool connected = false;
    odx::Status conn_st = odx::Status::Io;
    ASSERT_EQ(host_link.connect_async(5000U,
                                      [&](odx::Status st, const odx::LinkHelloInfo &) {
                                          conn_st = st;
                                          connected = true;
                                      }),
              odx::Status::Ok);
    pump([&]() { return connected; }, 400);
    ASSERT_TRUE(connected);
    ASSERT_EQ(conn_st, odx::Status::Ok);

    bool sbo_done = false;
    odx::Status sbo_st = odx::Status::Io;
    ASSERT_EQ(host_link.param_set(1U, static_cast<int32_t>(7), true, 5000U,
                                  [&](const odx::CmdResult &r) {
                                      sbo_st = r.status;
                                      sbo_done = true;
                                  }),
              odx::Status::Ok);
    pump([&]() { return sbo_done; }, 400);
    ASSERT_TRUE(sbo_done);
    ASSERT_EQ(sbo_st, odx::Status::Ok);
    EXPECT_EQ(node_app.sbo_state, 7);

    std::vector<uint8_t> tx_blob(32768U);
    for (size_t i = 0U; i < tx_blob.size(); ++i) {
        tx_blob[i] = static_cast<uint8_t>((i * 37U) ^ (i >> 7U));
    }
    bool blob_done = false;
    odx::Status blob_st = odx::Status::Io;
    ASSERT_EQ(host_link.send_buf(0x0101U, tx_blob,
                                 [&](const odx::CmdResult &r) {
                                     blob_st = r.status;
                                     blob_done = true;
                                 }),
              odx::Status::Ok);
    pump([&]() { return blob_done; }, 2500);
    ASSERT_TRUE(blob_done);
    ASSERT_EQ(blob_st, odx::Status::Ok);
    EXPECT_EQ(node_app.blob_aborts, 0U);
    EXPECT_EQ(host_app.blob_aborts, 0U);
    EXPECT_EQ(node_app.last_blob_id, 0x0101U);
    EXPECT_EQ(node_app.last_blob, tx_blob);

    const odx_arq_stats_t hst = host_arq.stats();
    const odx_arq_stats_t nst = node_arq.stats();
    EXPECT_GT(hst.acks_piggybacked + nst.acks_piggybacked, 0U);
    EXPECT_GT(hst.data_retx_fast_sack + hst.data_retx_timeout + nst.data_retx_fast_sack + nst.data_retx_timeout, 0U);
}

TEST(ArqBlobCpp, ReentrantSelfFeedInsideDeliverCallback) {
    struct ReentCtx {
        odx::ArqPipe<4U, 64U, 512U> *arq = nullptr;
        std::vector<uint8_t> delivered;
        odx::Status overflow_st = odx::Status::Ok;
    };
    std::vector<uint8_t> tx_out;
    uint32_t clk = 50U;
    odx_pipe_io_t raw{[](void *c, const uint8_t *d, uint16_t l) -> int32_t {
                          auto *v = static_cast<std::vector<uint8_t> *>(c);
                          v->insert(v->end(), d, d + l);
                          return static_cast<int32_t>(l);
                      },
                      nullptr, nullptr};
    raw.get_tick_ms = nullptr;

    odx::ArqPipe<4U, 64U, 512U> rx{};
    odx::ArqPipe<4U, 64U, 512U> tx{};
    std::vector<uint8_t> junk;
    ReentCtx rc{&rx, {}, odx::Status::Ok};

    auto on_deliv = [](void *c, const uint8_t *d, size_t l) {
        auto *ctx = static_cast<ReentCtx *>(c);
        ctx->delivered.insert(ctx->delivered.end(), d, d + l);
        std::array<uint8_t, 500> big{};
        ctx->overflow_st = ctx->arq->feed_raw(big);
    };

    ASSERT_EQ(tx.init(raw, &tx_out, [](void *, const uint8_t *, size_t) {}, nullptr, ODX_CRC32C, 1U), odx::Status::Ok);
    ASSERT_EQ(rx.init(raw, &junk, on_deliv, &rc, ODX_CRC32C, 2U), odx::Status::Ok);
    std::array<uint8_t, 8> payload{{1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U}};
    ASSERT_EQ(odx_arq_write(tx.raw(), payload.data(), static_cast<uint16_t>(payload.size())), 8);
    ASSERT_EQ(rx.feed_raw(tx_out), odx::Status::Ok);
    EXPECT_EQ(rc.delivered.size(), 8U);
    EXPECT_EQ(rc.overflow_st, odx::Status::BufferTooSmall);
    EXPECT_EQ(rx.flush(), odx::Status::Ok);
    EXPECT_EQ(rx.poll(clk), odx::Status::Ok);
}

TEST(ArqBlobCpp, SameEpochBrownoutBurstAndFatalWriteRollback) {
    struct VecPipe {
        std::vector<uint8_t> bytes;
        int fail_after = -1;
        int sends = 0;
    };
    odx_pipe_io_t raw{[](void *c, const uint8_t *d, uint16_t l) -> int32_t {
                          auto *p = static_cast<VecPipe *>(c);
                          if ((p->fail_after >= 0) && (p->sends >= p->fail_after)) {
                              return static_cast<int32_t>(ODX_ERR_IO);
                          }
                          p->sends++;
                          p->bytes.insert(p->bytes.end(), d, d + l);
                          return static_cast<int32_t>(l);
                      },
                      nullptr, nullptr};
    raw.get_tick_ms = nullptr;

    odx::ArqPipe<8U, 64U, 512U> node_a{};
    odx::ArqPipe<8U, 64U, 512U> node_b_pre{};
    VecPipe a_wire{};
    VecPipe b_wire{};
    std::vector<uint8_t> pre_delivered;
    auto push_deliv = [](void *c, const uint8_t *d, size_t l) {
        auto *v = static_cast<std::vector<uint8_t> *>(c);
        v->insert(v->end(), d, d + l);
    };

    ASSERT_EQ(node_a.init(raw, &a_wire, push_deliv, &pre_delivered, ODX_CRC32C, 1U), odx::Status::Ok);
    ASSERT_EQ(node_b_pre.init(raw, &b_wire, push_deliv, &pre_delivered, ODX_CRC32C, 1U), odx::Status::Ok);

    const std::array<uint8_t, 4> dummy{{'A', 'B', 'C', 'D'}};
    for (int i = 0; i < 255; ++i) {
        ASSERT_EQ(odx_arq_write(node_a.c_arq(), dummy.data(), 4U), 4);
        ASSERT_EQ(node_b_pre.feed_raw(a_wire.bytes), odx::Status::Ok);
        a_wire.bytes.clear();
        ASSERT_EQ(node_b_pre.flush(), odx::Status::Ok);
        ASSERT_EQ(node_a.feed_raw(b_wire.bytes), odx::Status::Ok);
        b_wire.bytes.clear();
    }
    ASSERT_EQ(node_a.c_arq()->snd_nxt, 255U);
    ASSERT_EQ(node_a.c_arq()->snd_una, 255U);

    // Warm Node A sends back-to-back seq=255 ("OLD1") + seq=0 ("OLD2") in one burst.
    const std::array<uint8_t, 4> old1{{'O', 'L', 'D', '1'}};
    const std::array<uint8_t, 4> old2{{'O', 'L', 'D', '2'}};
    ASSERT_EQ(odx_arq_write(node_a.c_arq(), old1.data(), 4U), 4);
    ASSERT_EQ(odx_arq_write(node_a.c_arq(), old2.data(), 4U), 4);

    // Node B brownout-reboots with identical boot_id = 1U.
    odx::ArqPipe<8U, 64U, 512U> node_b_reboot{};
    std::vector<uint8_t> b_delivered;
    ASSERT_EQ(node_b_reboot.init(raw, &b_wire, push_deliv, &b_delivered, ODX_CRC32C, 1U), odx::Status::Ok);

    ASSERT_EQ(node_b_reboot.feed_raw(a_wire.bytes), odx::Status::Ok);
    a_wire.bytes.clear();
    EXPECT_TRUE(b_delivered.empty());
    EXPECT_NE(node_b_reboot.c_arq()->local_epoch_id, 1U);
    ASSERT_FALSE(b_wire.bytes.empty());

    // Deliver RST_SYN to Node A, then drop Node A's RST_ACK on the noisy wire.
    ASSERT_EQ(node_a.feed_raw(b_wire.bytes), odx::Status::Ok);
    b_wire.bytes.clear();
    a_wire.bytes.clear();

    const std::array<uint8_t, 5> fresh{{'F', 'R', 'E', 'S', 'H'}};
    ASSERT_EQ(odx_arq_write(node_a.c_arq(), fresh.data(), 5U), 5);
    ASSERT_EQ(node_b_reboot.feed_raw(a_wire.bytes), odx::Status::Ok);
    ASSERT_EQ(b_delivered, (std::vector<uint8_t>{'F', 'R', 'E', 'S', 'H'}));

    // Fatal raw send_bytes error rollback tests.
    odx::ArqPipe<4U, 8U, 256U> tx_err0{};
    VecPipe err_wire0{{}, 0, 0};
    ASSERT_EQ(tx_err0.init(raw, &err_wire0, push_deliv, &b_delivered, ODX_CRC32C, 7U), odx::Status::Ok);
    const std::array<uint8_t, 8> blk{{1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U}};
    EXPECT_EQ(odx_arq_write(tx_err0.c_arq(), blk.data(), 8U), static_cast<int32_t>(ODX_ERR_IO));
    EXPECT_EQ(tx_err0.c_arq()->snd_nxt, 0U);
    EXPECT_EQ(tx_err0.c_arq()->snd_una, 0U);
    EXPECT_EQ(tx_err0.c_arq()->stats.data_tx, 0U);
    EXPECT_FALSE(tx_err0.c_arq()->tx_slots[0].active);

    odx::ArqPipe<4U, 8U, 256U> tx_err1{};
    VecPipe err_wire1{{}, 1, 0};
    ASSERT_EQ(tx_err1.init(raw, &err_wire1, push_deliv, &b_delivered, ODX_CRC32C, 9U), odx::Status::Ok);
    std::array<uint8_t, 16> two_chunks{};
    two_chunks.fill(0x5AU);
    EXPECT_EQ(odx_arq_write(tx_err1.c_arq(), two_chunks.data(), 16U), 8);
    EXPECT_EQ(tx_err1.c_arq()->snd_nxt, 1U);
    EXPECT_EQ(tx_err1.c_arq()->stats.data_tx, 1U);
    EXPECT_TRUE(tx_err1.c_arq()->tx_slots[0].active);
    EXPECT_FALSE(tx_err1.c_arq()->tx_slots[1].active);

    // Bound ArqPipe with 0-length deliver_to_link invocation hits len > 0U false branch.
    odx::Link<4U, 4U, 256U, 256U> dummy_lnk{};
    tx_err1.bind_to_link(dummy_lnk);
    tx_err1.c_arq()->cfg.on_deliver_bytes(tx_err1.c_arq()->cfg.app_ctx, dummy.data(), 0U);
}

} // namespace
