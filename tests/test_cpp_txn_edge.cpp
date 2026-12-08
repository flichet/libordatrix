/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include "ordatrix/ordatrix.hpp"
#include "mock_io.h"

#include <array>
#include <cstring>
#include <vector>

namespace {

struct EdgeNodeHandler {
    bool reject_exec{false};
    uint32_t exec_calls{0U};
    uint32_t prepare_calls{0U};
    uint32_t commit_calls{0U};
    uint32_t err2_calls{0U};
    odx::Status last_err{odx::Status::Ok};
    bool last_err_had_hdr{false};

    odx::Status on_cmd_exec(uint16_t, std::span<const uint8_t>) {
        exec_calls++;
        return reject_exec ? odx::Status::Rejected : odx::Status::Ok;
    }
    odx::Status on_cmd_prepare(uint16_t, std::span<const uint8_t>) {
        prepare_calls++;
        return odx::Status::Ok;
    }
    odx::Status on_cmd_commit(uint16_t) {
        commit_calls++;
        return odx::Status::Ok;
    }
    void on_comm_error(odx::Status err, const odx_hdr_t *hdr) {
        err2_calls++;
        last_err = err;
        last_err_had_hdr = (hdr != nullptr);
    }
};

struct EdgeHostHandler {
    uint32_t reboot_calls{0U};
    uint32_t err2_calls{0U};
    odx::Status last_err{odx::Status::Ok};
    bool last_err_had_hdr{false};

    void on_peer_reboot(uint16_t, uint32_t, uint32_t) { reboot_calls++; }
    void on_comm_error(odx::Status err, const odx_hdr_t *hdr) {
        err2_calls++;
        last_err = err;
        last_err_had_hdr = (hdr != nullptr);
    }
};

TEST(CppTxnEdge, ExecNackSboTtlExpiryTimeoutRebootAndRelaunch) {
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);
    EdgeNodeHandler nh{};
    EdgeHostHandler hh{};

    odx::Session<4096U, 4096U> node_pipe{};
    odx::Session<4096U, 4096U> host_pipe{};
    ASSERT_EQ(node_pipe.init(bus.pipe_io_a, &bus.ctx_a, nh, 1U, 0xAAAA0001U, 2U, 80U, 200U), odx::Status::Ok);
    ASSERT_EQ(host_pipe.init(bus.pipe_io_b, &bus.ctx_b, hh, 2U, 0xBBBB0001U, 1U, 80U, 200U), odx::Status::Ok);

    auto pump = [&]() {
        std::array<uint8_t, 2048> tmp{};
        for (int i = 0; i < 8; ++i) {
            size_t n1 = odx_mock_pipe_pop(&bus.pipe_a_to_b, tmp.data(), tmp.size());
            if (n1 > 0U) { ASSERT_EQ(host_pipe.feed(std::span<const uint8_t>(tmp.data(), n1)), odx::Status::Ok); }
            size_t n2 = odx_mock_pipe_pop(&bus.pipe_b_to_a, tmp.data(), tmp.size());
            if (n2 > 0U) { ASSERT_EQ(node_pipe.feed(std::span<const uint8_t>(tmp.data(), n2)), odx::Status::Ok); }
            (void)node_pipe.poll(bus.now_ms);
            (void)host_pipe.poll(bus.now_ms);
            if ((n1 == 0U) && (n2 == 0U)) { break; }
        }
    };

    /* 1. NACK in Session::exec + relaunch another exec from on_done */
    nh.reject_exec = true;
    int32_t second_status = 999;
    uint32_t done_cnt = 0U;
    ASSERT_EQ(host_pipe.exec(
                  0x10U,
                  [&](const odx::CmdResult &r) {
                      done_cnt++;
                      EXPECT_EQ(r.status, odx::Status::Rejected);
                      EXPECT_EQ(r.nack_reason, odx::NackReason::Rejected);
                      nh.reject_exec = false;
                      ASSERT_EQ(host_pipe.exec(
                                    0x11U,
                                    [&](const odx::CmdResult &r2) {
                                        done_cnt++;
                                        second_status = static_cast<int32_t>(r2.status);
                                    },
                                    200U),
                                odx::Status::Ok);
                  },
                  200U),
              odx::Status::Ok);
    pump();
    pump();
    EXPECT_EQ(done_cnt, 2U);
    EXPECT_EQ(second_status, static_cast<int32_t>(odx::Status::Ok));

    /* 2. sbo_ttl_ms expiration during exec_critical */
    std::array<uint8_t, 512> wire{};
    odx::CmdResult res{};
    bool cb_done = false;
    ASSERT_EQ(host_pipe.exec_critical(
                  0x20U,
                  [&](const odx::CmdResult &r) {
                      res = r;
                      cb_done = true;
                  },
                  500U),
              odx::Status::Ok);
    size_t n = odx_mock_pipe_pop(&bus.pipe_b_to_a, wire.data(), wire.size());
    ASSERT_EQ(node_pipe.feed(std::span<const uint8_t>(wire.data(), n)), odx::Status::Ok);
    n = odx_mock_pipe_pop(&bus.pipe_a_to_b, wire.data(), wire.size());
    ASSERT_EQ(host_pipe.feed(std::span<const uint8_t>(wire.data(), n)), odx::Status::Ok);
    odx_mock_bus_advance_ms(&bus, 120U);
    pump();
    EXPECT_TRUE(cb_done);
    EXPECT_EQ(res.status, odx::Status::SboExpired);
    EXPECT_EQ(res.nack_reason, odx::NackReason::SboExpired);

    /* 3. Timeout in poll() + relaunch from timeout on_done */
    cb_done = false;
    bool relaunch_done = false;
    ASSERT_EQ(host_pipe.exec(
                  0x21U,
                  [&](const odx::CmdResult &r) {
                      EXPECT_EQ(r.status, odx::Status::Timeout);
                      cb_done = true;
                      ASSERT_EQ(host_pipe.exec(
                                    0x22U,
                                    [&](const odx::CmdResult &r2) {
                                        EXPECT_EQ(r2.status, odx::Status::Ok);
                                        relaunch_done = true;
                                    },
                                    200U),
                                odx::Status::Ok);
                  },
                  50U),
              odx::Status::Ok);
    (void)odx_mock_pipe_pop(&bus.pipe_b_to_a, wire.data(), wire.size());
    odx_mock_bus_advance_ms(&bus, 60U);
    EXPECT_EQ(host_pipe.poll(bus.now_ms), odx::Status::Timeout);
    EXPECT_TRUE(cb_done);
    pump();
    EXPECT_TRUE(relaunch_done);

    /* 4. Peer boot_id change mid-txn -> Status::BadBootId + on_peer_reboot */
    cb_done = false;
    ASSERT_EQ(host_pipe.exec_critical(
                  0x23U,
                  [&](const odx::CmdResult &r) {
                      res = r;
                      cb_done = true;
                  },
                  500U),
              odx::Status::Ok);
    (void)odx_mock_pipe_pop(&bus.pipe_b_to_a, wire.data(), wire.size());
    node_pipe.raw()->cfg.boot_id = 0x55556666U;
    ASSERT_EQ(node_pipe.send_heartbeat(), odx::Status::Ok);
    n = odx_mock_pipe_pop(&bus.pipe_a_to_b, wire.data(), wire.size());
    ASSERT_EQ(host_pipe.feed(std::span<const uint8_t>(wire.data(), n)), odx::Status::Ok);
    EXPECT_TRUE(cb_done);
    EXPECT_EQ(res.status, odx::Status::BadBootId);
    EXPECT_EQ(hh.reboot_calls, 1U);

    /* 5. cancel_txn, abort_txn, send_cmd_cancel clearing lambda, and 2-arg on_comm_error */
    uint32_t destroyed = 0U;
    struct TrackObj {
        uint32_t *cnt;
        ~TrackObj() {
            if (cnt != nullptr) { (*cnt)++; }
        }
        TrackObj(uint32_t *c) : cnt(c) {}
        TrackObj(TrackObj &&o) noexcept : cnt(o.cnt) { o.cnt = nullptr; }
        TrackObj(const TrackObj &) = delete;
        void operator()(const odx::CmdResult &) const {}
    };
    {
        uint32_t dcnt = 0U;
        ASSERT_EQ(host_pipe.exec(0x30U, TrackObj{&dcnt}), odx::Status::Ok);
        host_pipe.cancel_txn();
        EXPECT_FALSE(host_pipe.txn_busy());
        EXPECT_GE(dcnt, 1U);
    }
    ASSERT_EQ(host_pipe.exec(0x31U,
                             [&](const odx::CmdResult &r) {
                                 res = r;
                                 cb_done = true;
                             }),
              odx::Status::Ok);
    cb_done = false;
    host_pipe.abort_txn(odx::Status::Io);
    EXPECT_TRUE(cb_done);
    EXPECT_EQ(res.status, odx::Status::Io);

    ASSERT_EQ(host_pipe.exec(0x32U, [&](const odx::CmdResult &) { destroyed++; }), odx::Status::Ok);
    ASSERT_EQ(host_pipe.send_cmd_cancel(0x32U), odx::Status::Ok);
    EXPECT_FALSE(host_pipe.txn_busy());
    EXPECT_EQ(destroyed, 0U);
    pump();

    std::array<uint8_t, ODX_DEFAULT_FRAME_SIZE> bad_node_frame{};
    uint16_t bn_len = 0U;
    odx_hdr_t bnh{ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_HEARTBEAT, 99U, 0U, 1U, 1U, bus.now_ms, 0U, 0U};
    ASSERT_EQ(odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &bnh, nullptr, bad_node_frame.data(),
                               static_cast<uint16_t>(bad_node_frame.size()), &bn_len, nullptr),
              ODX_OK);
    ASSERT_EQ(host_pipe.feed(std::span<const uint8_t>(bad_node_frame.data(), bn_len)), odx::Status::Ok);
    EXPECT_GE(hh.err2_calls, 1U);
    EXPECT_EQ(hh.last_err, odx::Status::BadNodeId);
    EXPECT_TRUE(hh.last_err_had_hdr);
}

TEST(CppTxnEdge, PendingCommitTxBusyRecoveryAndSyncReentrantLoopback) {
    struct LoopCtx {
        odx::Session<4096U, 4096U> *cli{};
        odx::Session<4096U, 4096U> *srv{};
        bool active{false};
    } lctx{};

    auto cli_send = [](void *ctx, const uint8_t *d, uint16_t l) -> int32_t {
        auto *lc = static_cast<LoopCtx *>(ctx);
        if (lc->active && (l > 0U)) { (void)lc->srv->feed(std::span<const uint8_t>(d, l)); }
        return static_cast<int32_t>(l);
    };
    auto srv_send = [](void *ctx, const uint8_t *d, uint16_t l) -> int32_t {
        auto *lc = static_cast<LoopCtx *>(ctx);
        if (lc->active && (l > 0U)) { (void)lc->cli->feed(std::span<const uint8_t>(d, l)); }
        return static_cast<int32_t>(l);
    };

    odx_pipe_io_t cio{cli_send, nullptr, nullptr};
    odx_pipe_io_t sio{srv_send, nullptr, nullptr};
    EdgeNodeHandler nh{};
    EdgeHostHandler hh{};
    odx::Session<4096U, 4096U> cli{};
    odx::Session<4096U, 4096U> srv{};
    lctx.cli = &cli;
    lctx.srv = &srv;
    ASSERT_EQ(cli.init(cio, &lctx, hh, 1U, 10U, 2U), odx::Status::Ok);
    ASSERT_EQ(srv.init(sio, &lctx, nh, 2U, 20U, 1U), odx::Status::Ok);

    lctx.active = true;
    odx::CmdResult r1{};
    odx::CmdResult r2{};
    ASSERT_EQ(cli.exec(1U, [&](const odx::CmdResult &r) { r1 = r; }), odx::Status::Ok);
    EXPECT_FALSE(cli.txn_busy());
    EXPECT_TRUE(r1.ok());
    ASSERT_EQ(cli.exec_critical(2U, [&](const odx::CmdResult &r) { r2 = r; }), odx::Status::Ok);
    EXPECT_FALSE(cli.txn_busy());
    EXPECT_TRUE(r2.ok());
    EXPECT_EQ(nh.commit_calls, 1U);

    /* C++ ODX_TXN_PENDING_COMMIT recovery when min TX ring is saturated during CMD_PREPARE_ACK */
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);
    odx::Session<ODX_SESSION_MIN_RX_BUF, ODX_SESSION_MIN_TX_BUF> min_cli{};
    ASSERT_EQ(min_cli.init(bus.pipe_io_b, &bus.ctx_b, hh, 1U, 10U, 2U, 200U, 0U), odx::Status::Ok);
    odx::CmdResult pend_res{};
    bool pend_done = false;
    uint32_t req = 0U;
    ASSERT_EQ(min_cli.exec_critical(
                  5U,
                  [&](const odx::CmdResult &r) {
                      pend_res = r;
                      pend_done = true;
                  },
                  1000U, &req),
              odx::Status::Ok);
    std::array<uint8_t, 2048> drain{};
    (void)odx_mock_pipe_pop(&bus.pipe_b_to_a, drain.data(), drain.size());
    bus.pipe_b_to_a.stalled = true;
    std::array<uint8_t, 228> cbor{};
    cbor[0] = 0x59U;
    cbor[1] = 0x00U;
    cbor[2] = 0xE1U;
    ASSERT_EQ(odx_session_send_frame(min_cli.raw(), ODX_MSG_SCHEMA_RESP, 0U, 9U, 1U, 1U, cbor.data(), 228U), ODX_OK);
    ASSERT_EQ(odx_session_send_frame(min_cli.raw(), ODX_MSG_SCHEMA_RESP, 0U, 10U, 1U, 1U, cbor.data(), 228U), ODX_OK);

    std::array<uint8_t, ODX_PREPARE_ACK_PAYLOAD_SZ> pack{};
    odx_le_write_u64(pack.data(), 0x1122334455667788ULL);
    odx_le_write_u32(pack.data() + 8U, 300U);
    odx_hdr_t ph{ODX_FRAME_MAGIC,
                 ODX_PROTO_VERSION,
                 ODX_MSG_CMD_PREPARE_ACK,
                 2U,
                 ODX_FLAG_IS_RESPONSE,
                 20U,
                 req,
                 1U,
                 5U,
                 ODX_PREPARE_ACK_PAYLOAD_SZ};
    uint16_t pw = 0U;
    ASSERT_EQ(odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &ph, pack.data(), drain.data(),
                               static_cast<uint16_t>(drain.size()), &pw, nullptr),
              ODX_OK);
    ASSERT_EQ(min_cli.feed(std::span<const uint8_t>(drain.data(), pw)), odx::Status::Ok);
    EXPECT_EQ(min_cli.raw()->client_txn.state, static_cast<uint8_t>(ODX_TXN_PENDING_COMMIT));
    bus.pipe_b_to_a.stalled = false;
    ASSERT_EQ(min_cli.poll(2U), odx::Status::Ok);
    EXPECT_EQ(min_cli.raw()->client_txn.state, static_cast<uint8_t>(ODX_TXN_WAIT_COMMIT_ACK));
    odx_hdr_t ah{ODX_FRAME_MAGIC,
                 ODX_PROTO_VERSION,
                 ODX_MSG_ACK,
                 2U,
                 ODX_FLAG_IS_RESPONSE,
                 20U,
                 min_cli.raw()->client_txn.active_req_id,
                 2U,
                 5U,
                 0U};
    ASSERT_EQ(odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &ah, nullptr, drain.data(), static_cast<uint16_t>(drain.size()),
                               &pw, nullptr),
              ODX_OK);
    ASSERT_EQ(min_cli.feed(std::span<const uint8_t>(drain.data(), pw)), odx::Status::Ok);
    EXPECT_TRUE(pend_done);
    EXPECT_TRUE(pend_res.ok());

    /* start_txn_fn error branches (MtuExceeded, CborSyntax, TxBusy) */
    lctx.active = false;
    using DoneFn = void (*)(const odx::CmdResult &);
    DoneFn noop_fn = [](const odx::CmdResult &) {};
    std::array<uint8_t, ODX_DEFAULT_MAX_PAYLOAD + 1U> over_cbor{};
    std::array<uint8_t, 1> bad_cbor{{0x1CU}};
    EXPECT_EQ(cli.exec(1U, std::span<const uint8_t>(over_cbor.data(), over_cbor.size()), noop_fn, 100U),
              odx::Status::MtuExceeded);
    EXPECT_EQ(cli.exec(1U, bad_cbor, noop_fn, 100U), odx::Status::CborSyntax);
    EXPECT_EQ(cli.exec(1U, std::span<const uint8_t>{}, noop_fn, 100U), odx::Status::Ok);
    EXPECT_EQ(cli.exec(2U, std::span<const uint8_t>{}, noop_fn, 100U), odx::Status::TxBusy);
    cli.cancel_txn();

    /* Status aliases and odx_session_exec_fill TxBusy / MtuExceeded / deferred req_id checks */
    static_assert(odx::Status::NotFound == odx::Status::SchemaUnknown);
    static_assert(odx::Status::AccessDenied == odx::Status::Rejected);

    uint32_t req_before = cli.raw()->next_req_id;
    auto too_big_fill =
        +[](void *, uint8_t *, uint16_t, uint16_t *) -> odx_status_t { return ODX_ERR_BUFFER_TOO_SMALL; };
    odx_cmd_done_fn_t c_noop = +[](void *, const odx_cmd_result_t *) {};
    EXPECT_EQ(odx_session_exec_fill(cli.raw(), false, 0x30U, too_big_fill, nullptr, 100U, c_noop, nullptr, nullptr),
              ODX_ERR_MTU_EXCEEDED);
    EXPECT_FALSE(cli.txn_busy());
    EXPECT_EQ(cli.raw()->next_req_id, req_before);

    auto over_len_fill = +[](void *, uint8_t *, uint16_t cap, uint16_t *out_len) -> odx_status_t {
        *out_len = static_cast<uint16_t>(cap + 1U);
        return ODX_OK;
    };
    EXPECT_EQ(odx_session_exec_fill(cli.raw(), false, 0x31U, over_len_fill, nullptr, 100U, c_noop, nullptr, nullptr),
              ODX_ERR_MTU_EXCEEDED);
    EXPECT_EQ(cli.raw()->next_req_id, req_before);

    /* Partial TX ring stall: overhead <= avail < effective_max_frame -> ODX_ERR_TX_BUSY + tx_busy++
     */
    odx::Session<ODX_SESSION_MIN_RX_BUF, ODX_SESSION_MIN_TX_BUF> part_cli{};
    ASSERT_EQ(part_cli.init(bus.pipe_io_b, &bus.ctx_b, hh, 1U, 10U, 2U, 200U, 0U), odx::Status::Ok);
    bus.pipe_b_to_a.stalled = true;
    std::array<uint8_t, 200> pad{};
    pad[0] = 0x58U;
    pad[1] = 0x62U;
    ASSERT_EQ(odx_session_send_frame(part_cli.raw(), ODX_MSG_SCHEMA_RESP, 0U, 5U, 1U, 1U, pad.data(),
                                     static_cast<uint16_t>(pad.size())),
              ODX_OK);
    const uint64_t busy_before = part_cli.stats().tx_busy;
    const uint32_t part_req_before = part_cli.raw()->next_req_id;
    EXPECT_EQ(
        odx_session_exec_fill(part_cli.raw(), false, 0x32U, too_big_fill, nullptr, 100U, c_noop, nullptr, nullptr),
        ODX_ERR_TX_BUSY);
    EXPECT_EQ(part_cli.stats().tx_busy, busy_before + 1U);
    EXPECT_FALSE(part_cli.txn_busy());
    EXPECT_EQ(part_cli.raw()->next_req_id, part_req_before);

    /* Function-pointer callback invoked cleanly on abort + send_cmd_cancel while txn stays busy */
    static int fn_hits = 0;
    auto fn_cb = +[](const odx::CmdResult &r) {
        if (r.status == odx::Status::Timeout) { fn_hits++; }
    };
    ASSERT_EQ(cli.exec(1U, std::span<const uint8_t>{}, fn_cb, 100U), odx::Status::Ok);
    EXPECT_EQ(cli.send_cmd_cancel(99U), odx::Status::Ok);
    EXPECT_TRUE(cli.txn_busy());
    cli.abort_txn(odx::Status::Timeout);
    EXPECT_EQ(fn_hits, 1);
}

} /* namespace */
