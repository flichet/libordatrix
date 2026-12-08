/* SPDX-License-Identifier: Apache-2.0 */
#include <array>
#include <cstdint>
#include <functional>
#include <gtest/gtest.h>
#include <utility>

#include "mock_io.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/ordatrix.hpp"

namespace {

struct LinkXferHandler {
    int64_t last_cmd{0};
    odx_status_t on_cmd_exec(uint16_t, std::span<const uint8_t>) noexcept { return ODX_OK; }
};

TEST(LinkCppXfer, TransportConnectPrescalerBufferAndRateControl) {
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);

    LinkXferHandler n_h{}, h_h{};
    odx::Link<16U, 8U, 8192U, 4096U> node{};
    odx::Link<16U, 8U, 8192U, 4096U> host{};

    ASSERT_EQ(node.init(bus.transport_a, &bus.ctx_a, n_h, 1U, 0x1111U, 2U, 0U, 4096U, 4096U, ODX_CRC32_K6, true),
              odx::Status::Ok);
    ASSERT_EQ(host.init(bus.transport_b, &bus.ctx_b, h_h, 2U, 0x2222U, 1U, 0U, 1024U, 1024U, ODX_CRC32C, false),
              odx::Status::Ok);

    float x_val = 1.5F;
    ASSERT_EQ(node.stream_bind_ex<float>(1U, "sig", x_val, 0U, 10U, ODX_RW), odx::Status::Ok);
    EXPECT_EQ(node.next_wait(0U), ODX_WAIT_FOREVER);

    std::array<uint8_t, 8192U> rx_area{};
    bool rx_done = false;
    size_t rx_len = 0U;
    struct RxCtx {
        bool *done;
        size_t *len;
    } rctx{&rx_done, &rx_len};

    ASSERT_EQ(node.buf_bind(
                  10U, "buf", rx_area, ODX_RW,
                  [](void *c, uint16_t, const uint8_t *, size_t l, odx_status_t st) {
                      if (st == ODX_OK) {
                          auto *r = static_cast<RxCtx *>(c);
                          *r->done = true;
                          *r->len = l;
                      }
                  },
                  &rctx),
              odx::Status::Ok);

    bool hello_ok = false;
    odx::LinkHelloInfo hi{};
    ASSERT_EQ(host.connect_async(500U,
                                 [&](odx::Status st, const odx::LinkHelloInfo &info) {
                                     hello_ok = (st == odx::Status::Ok);
                                     hi = info;
                                 }),
              odx::Status::Ok);

    for (int i = 0; i < 16; ++i) {
        odx_mock_bus_advance_ms(&bus, 1U);
        ASSERT_EQ(node.poll(bus.now_ms), odx::Status::Ok);
        ASSERT_EQ(host.poll(bus.now_ms), odx::Status::Ok);
    }
    EXPECT_TRUE(hello_ok);
    EXPECT_EQ(node.raw()->negotiated_pipe_mtu, 1024U);
    EXPECT_EQ(host.raw()->negotiated_pipe_mtu, 1024U);
    EXPECT_EQ(hi.crc_profile, odx::CrcProfile::Crc32K6);

    std::array<uint8_t, 5000U> payload{};
    for (size_t i = 0U; i < payload.size(); ++i) {
        payload[i] = static_cast<uint8_t>((i * 13U) & 0xFFU);
    }
    bool tx_done = false;
    odx::Status tx_st = odx::Status::Incomplete;
    ASSERT_EQ(host.send_buf(10U, payload,
                            [&](const odx::CmdResult &r) {
                                tx_done = true;
                                tx_st = r.status;
                            }),
              odx::Status::Ok);
    for (int i = 0; i < 32; ++i) {
        odx_mock_bus_advance_ms(&bus, 1U);
        ASSERT_EQ(node.poll(bus.now_ms), odx::Status::Ok);
        ASSERT_EQ(host.poll(bus.now_ms), odx::Status::Ok);
    }
    EXPECT_TRUE(tx_done);
    EXPECT_EQ(tx_st, odx::Status::Ok);
    EXPECT_TRUE(rx_done);
    EXPECT_EQ(rx_len, payload.size());
    EXPECT_EQ(std::memcmp(payload.data(), rx_area.data(), payload.size()), 0);

    bool p_done = false;
    ASSERT_EQ(host.stream_set_period(1U, 20U, 500U, [&](const odx::CmdResult &r) { p_done = r.ok(); }),
              odx::Status::Ok);
    for (int i = 0; i < 8; ++i) {
        odx_mock_bus_advance_ms(&bus, 1U);
        ASSERT_EQ(node.poll(bus.now_ms), odx::Status::Ok);
        ASSERT_EQ(host.poll(bus.now_ms), odx::Status::Ok);
    }
    EXPECT_TRUE(p_done);
    EXPECT_EQ(node.throttle_div(), 1U);

    bus.ready_a = false;
    odx_mock_bus_advance_ms(&bus, 1U);
    ASSERT_EQ(node.poll(bus.now_ms), odx::Status::Ok);
    EXPECT_TRUE(node.raw()->circuit_tripped);
}

TEST(LinkCppXfer, ConcurrentSingleSlotsLongBusyGuardReaderAndSinkAbort) {
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);

    LinkXferHandler n_h{}, h_h{};
    odx::Link<16U, 8U, 4096U, 4096U> node{};
    odx::Link<16U, 8U, 4096U, 4096U> host{};

    ASSERT_EQ(node.init(bus.transport_a, &bus.ctx_a, n_h, 1U, 0x3333U, 2U, 0U, 512U, 512U), odx::Status::Ok);
    ASSERT_EQ(host.init(bus.transport_b, &bus.ctx_b, h_h, 2U, 0x4444U, 1U, 0U, 512U, 512U), odx::Status::Ok);

    std::array<uint8_t, 512U> rx_buf{};
    uint32_t rx_short_cnt = 0U;
    ASSERT_EQ(node.buf_bind(
                  10U, "short", rx_buf, ODX_RW,
                  [](void *c, uint16_t, const uint8_t *, size_t, odx_status_t st) {
                      if (st == ODX_OK) { (*static_cast<uint32_t *>(c))++; }
                  },
                  &rx_short_cnt),
              odx::Status::Ok);

    struct SinkCtx {
        uint32_t bytes{0U};
        bool committed{false};
        bool aborted{false};
        odx_status_t abort_reason{ODX_OK};
    } sctx{};
    ASSERT_EQ(node.blob_bind_sink(
                  11U, "sink",
                  [](void *c, uint16_t, uint32_t, const uint8_t *, uint16_t l) {
                      static_cast<SinkCtx *>(c)->bytes += l;
                      return ODX_OK;
                  },
                  [](void *c, uint16_t, uint32_t, uint32_t) {
                      static_cast<SinkCtx *>(c)->committed = true;
                      return ODX_OK;
                  },
                  [](void *c, uint16_t, odx_status_t r) {
                      auto *s = static_cast<SinkCtx *>(c);
                      s->aborted = true;
                      s->abort_reason = r;
                  },
                  &sctx),
              odx::Status::Ok);

    /* Queue 4 concurrent short transfers without pumping ACKs; 5th must return TxBusy without
     * clobbering */
    std::array<bool, 4U> s_done{};
    std::array<odx::Status, 4U> s_st{};
    const std::array<uint8_t, 8U> pat{1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};
    for (size_t i = 0U; i < 4U; ++i) {
        EXPECT_EQ(host.send_buf(10U, pat,
                                [&, idx = i](const odx::CmdResult &r) {
                                    s_done[idx] = true;
                                    s_st[idx] = r.status;
                                }),
                  odx::Status::Ok);
    }
    bool extra_called = false;
    EXPECT_EQ(host.send_buf(10U, pat, [&](const odx::CmdResult &) { extra_called = true; }), odx::Status::TxBusy);

    /* Launch long reader transfer; a second concurrent long transfer returns Busy without
     * overwriting #1 */
    bool long_a_done = false;
    odx::Status long_a_st = odx::Status::Incomplete;
    bool long_b_called = false;
    auto reader_fn = [](void *, uint32_t off, uint8_t *dst, uint16_t len) -> int32_t {
        for (uint16_t i = 0U; i < len; ++i) {
            dst[i] = static_cast<uint8_t>((off + i) & 0xFFU);
        }
        return static_cast<int32_t>(len);
    };
    EXPECT_EQ(host.send_buf_reader(11U, 1500U, reader_fn, nullptr,
                                   [&](const odx::CmdResult &r) {
                                       long_a_done = true;
                                       long_a_st = r.status;
                                   }),
              odx::Status::Ok);
    std::array<uint8_t, 1200U> long_b{};
    EXPECT_EQ(host.send_buf(10U, long_b, [&](const odx::CmdResult &) { long_b_called = true; }), odx::Status::Busy);

    for (int i = 0; i < 24; ++i) {
        odx_mock_bus_advance_ms(&bus, 1U);
        ASSERT_EQ(node.poll(bus.now_ms), odx::Status::Ok);
        ASSERT_EQ(host.poll(bus.now_ms), odx::Status::Ok);
    }
    EXPECT_FALSE(extra_called);
    EXPECT_FALSE(long_b_called);
    EXPECT_EQ(rx_short_cnt, 4U);
    for (size_t i = 0U; i < 4U; ++i) {
        EXPECT_TRUE(s_done[i]);
        EXPECT_EQ(s_st[i], odx::Status::Ok);
    }
    EXPECT_TRUE(long_a_done);
    EXPECT_EQ(long_a_st, odx::Status::Ok);
    EXPECT_TRUE(sctx.committed);
    EXPECT_EQ(sctx.bytes, 1500U);

    /* Trigger sink on_abort via link disconnect mid-transfer */
    sctx.committed = false;
    sctx.aborted = false;
    bool abort_tx_done = false;
    odx::Status abort_tx_st = odx::Status::Ok;
    EXPECT_EQ(host.send_buf(11U, long_b,
                            [&](const odx::CmdResult &r) {
                                abort_tx_done = true;
                                abort_tx_st = r.status;
                            }),
              odx::Status::Ok);
    odx_mock_bus_advance_ms(&bus, 1U);
    ASSERT_EQ(node.poll(bus.now_ms), odx::Status::Ok);
    EXPECT_TRUE(node.raw()->rx_xfer.active);
    node.on_disconnect();
    EXPECT_TRUE(sctx.aborted);
    EXPECT_EQ(sctx.abort_reason, ODX_ERR_IO);
    host.on_disconnect();
    EXPECT_TRUE(abort_tx_done);
    EXPECT_EQ(abort_tx_st, odx::Status::Io);
}

template <typename F> struct GuardedCb {
    int *dtor_cnt;
    F fn;
    GuardedCb(int *d, F f) : dtor_cnt(d), fn(std::move(f)) {}
    GuardedCb(const GuardedCb &) = delete;
    GuardedCb(GuardedCb &&other) noexcept : dtor_cnt(other.dtor_cnt), fn(std::move(other.fn)) {
        other.dtor_cnt = nullptr;
    }
    ~GuardedCb() {
        if (dtor_cnt != nullptr) { (*dtor_cnt)++; }
    }
    void operator()(const odx::CmdResult &r) { fn(r); }
};
template <typename F> GuardedCb(int *, F) -> GuardedCb<F>;

TEST(LinkCppXfer, SlotGenerationGuardAndEarlyValidation) {
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);
    LinkXferHandler n_h{}, h_h{};
    odx::Link<16U, 8U, 4096U, 4096U> node{};
    odx::Link<16U, 8U, 4096U, 4096U> host{};
    ASSERT_EQ(node.init(bus.transport_a, &bus.ctx_a, n_h, 1U, 0x5555U, 2U, 0U, 512U, 512U), odx::Status::Ok);

    struct LoopState {
        odx::Link<16U, 8U, 4096U, 4096U> *host;
        odx_mock_bus_t *bus;
        bool fail_outer;
        bool relaunched;
        bool second_done;
        odx::Status second_st;
        int dtor2;
    } ls{&host, &bus, true, false, false, odx::Status::Incomplete, 0};

    odx_transport_t sync_tr{};
    sync_tr.send_reliable = [](void *ctx, const uint8_t *data, uint16_t len) -> int32_t {
        auto *s = static_cast<LoopState *>(ctx);
        if (!s->relaunched && (len >= ODX_HDR_SIZE)) {
            odx_hdr_t req{};
            (void)odx_hdr_decode(data, &req);
            if (req.msg_type == ODX_MSG_BUF_SINGLE) {
                uint8_t ack_frame[64];
                uint16_t alen = 0U;
                int32_t code = static_cast<int32_t>(ODX_OK);
                uint8_t apl[4];
                odx_le_write_i32(apl, code);
                odx_hdr_t ah = {ODX_FRAME_MAGIC,
                                ODX_PROTO_VERSION,
                                ODX_MSG_ACK,
                                1U,
                                static_cast<uint16_t>(ODX_FLAG_IS_RESPONSE |
                                                      (static_cast<uint16_t>(ODX_CRC32C) << ODX_FLAG_CRC_SHIFT)),
                                0x5555U,
                                req.seq_or_req_id,
                                1U,
                                req.schema_or_cmd,
                                4U};
                if (odx_frame_encode(ODX_CHANNEL_PIPE, 512U, &ah, apl, ack_frame, 64U, &alen, nullptr) == ODX_OK) {
                    (void)odx_link_feed_bytes(s->host->raw(), ack_frame, alen);
                }
                return s->fail_outer ? static_cast<int32_t>(ODX_ERR_IO) : static_cast<int32_t>(len);
            }
        }
        return static_cast<int32_t>(len);
    };
    sync_tr.get_tick_ms = [](void *ctx) -> uint32_t { return static_cast<LoopState *>(ctx)->bus->now_ms; };
    sync_tr.is_ready = [](void *) -> bool { return true; };

    ASSERT_EQ(host.init(sync_tr, &ls, h_h, 2U, 0x6666U, 1U, 0U, 512U, 512U), odx::Status::Ok);

    const std::array<uint8_t, 4U> pat{1U, 2U, 3U, 4U};
    int dtor1 = 0;
    EXPECT_EQ(host.send_buf(10U, pat,
                            GuardedCb{&dtor1,
                                      [&](const odx::CmdResult &) {
                                          ls.relaunched = true;
                                          EXPECT_EQ(host.send_buf(10U, pat,
                                                                  GuardedCb{&ls.dtor2,
                                                                            [&](const odx::CmdResult &res2) {
                                                                                ls.second_done = true;
                                                                                ls.second_st = res2.status;
                                                                            }}),
                                                    odx::Status::Ok);
                                      }}),
              odx::Status::Io);
    EXPECT_TRUE(ls.relaunched);
    EXPECT_EQ(ls.dtor2, 0); /* clear_if(gen) did NOT destroy the newly emplaced GuardedCb #2 */
    host.on_disconnect();
    EXPECT_TRUE(ls.second_done);
    EXPECT_EQ(ls.second_st, odx::Status::Io);
    EXPECT_EQ(ls.dtor2, 1);

    /* Early InvalidArg validation beats TxBusy/Busy even when all slots are occupied */
    host.raw()->circuit_tripped = false;
    bus.pipe_a_to_b.stalled = true;
    ASSERT_EQ(node.init(bus.transport_a, &bus.ctx_a, n_h, 1U, 0x5555U, 2U, 0U, 512U, 512U), odx::Status::Ok);
    ASSERT_EQ(host.init(bus.transport_b, &bus.ctx_b, h_h, 2U, 0x6666U, 1U, 0U, 512U, 512U), odx::Status::Ok);
    for (size_t i = 0U; i < ODX_LINK_MAX_PENDING_SINGLE; ++i) {
        EXPECT_EQ(host.send_buf(10U, pat, [](const odx::CmdResult &) {}), odx::Status::Ok);
    }
    std::array<uint8_t, 1200U> long_p{};
    EXPECT_EQ(host.send_buf(10U, long_p, [](const odx::CmdResult &) {}), odx::Status::Ok);
    EXPECT_EQ(host.send_buf(0U, pat, [](const odx::CmdResult &) {}), odx::Status::InvalidArg);
    EXPECT_EQ(host.send_buf(0xFFFFU, pat, [](const odx::CmdResult &) {}), odx::Status::InvalidArg);
    EXPECT_EQ(host.send_buf_reader(0U, 100U, nullptr, nullptr, [](const odx::CmdResult &) {}), odx::Status::InvalidArg);
    EXPECT_EQ(host.send_buf_reader(10U, 100U, nullptr, nullptr, [](const odx::CmdResult &) {}),
              odx::Status::InvalidArg);
    EXPECT_EQ(host.send_buf(10U, long_p, [](const odx::CmdResult &) {}), odx::Status::Busy);
    EXPECT_EQ(host.send_buf_reader(
                  10U, odx::kMaxBlobSize + 1U, [](void *, uint32_t, uint8_t *, uint16_t) -> int32_t { return 0; },
                  nullptr, [](const odx::CmdResult &) {}),
              odx::Status::MtuExceeded);
    const std::array<uint8_t, 9> vec{'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    EXPECT_EQ(odx::crc8_fast(vec), 0xD8U);
    EXPECT_EQ(odx::crc16_k4(vec), 0x4E4CU);
    EXPECT_EQ(odx::crc32_k6(vec), 0xEEB754CCU);
    EXPECT_EQ(odx::crc_compute(odx::CrcProfile::Crc32K6, vec), 0xEEB754CCU);

    /* Functor send_buf_reader validation, long_slot busy, abort_txn callback reentrancy, and
     * Session<>::abort_txn */
    auto ok_rdr = [](void *, uint32_t, uint8_t *, uint16_t) -> int32_t { return 0; };
    EXPECT_EQ(host.send_buf_reader(0U, 10U, ok_rdr, nullptr, [](const odx::CmdResult &) {}), odx::Status::InvalidArg);
    EXPECT_EQ(host.send_buf_reader(10U, 10U, nullptr, nullptr, [](const odx::CmdResult &) {}), odx::Status::InvalidArg);
    host.abort_txn();
    host.abort_txn(odx::Status::Ok);
    /* Check Session::abort_txn when callback re-entrantly schedules a new exec */
    struct SessApp {
    } sa{};
    odx::Session<1024U, 512U> sess{};
    ASSERT_EQ(sess.init(bus.pipe_io_a, &bus.ctx_a, sa, 1U, 1U, 2U), odx::Status::Ok);
    sess.abort_txn();
    ASSERT_EQ(sess.exec(1U, std::span<const uint8_t>{},
                        [&](const odx::CmdResult &) {
                            (void)sess.exec(2U, std::span<const uint8_t>{}, [](const odx::CmdResult &) {});
                        }),
              odx::Status::Ok);
    sess.abort_txn(odx::Status::Io);
    EXPECT_TRUE(sess.txn_busy());
}

} /* namespace */
