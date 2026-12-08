/* SPDX-License-Identifier: Apache-2.0 */
#include <string.h>
#include "unity.h"
#include "mock_io.h"
#include "ordatrix/ordatrix.h"
#include "ordatrix/odx_endian.h"

typedef struct {
    uint32_t txn_calls;
    odx_cmd_result_t last_res;
    uint32_t err_calls;
    odx_status_t last_err;
} sbo_cov_cap_t;

typedef struct {
    odx_session_t *client;
    odx_session_t *server;
    int32_t force_err;
    bool echo_back;
    uint32_t tx_calls;
    uint8_t srv_rx[ODX_SESSION_MIN_RX_BUF];
    uint8_t srv_tx[ODX_SESSION_MIN_TX_BUF];
} sync_loop_t;

static odx_mock_bus_t g_bus;

static sbo_cov_cap_t g_cap;

static odx_session_t g_cli;

static uint8_t g_cli_rx[ODX_SESSION_MIN_RX_BUF];

static uint8_t g_cli_tx[ODX_SESSION_MIN_TX_BUF];

static uint32_t g_tick_val;

static uint32_t fixed_tick(void *ctx) {
    (void)ctx;
    return g_tick_val;
}

static void on_done_cap(void *ctx, const odx_cmd_result_t *r) {
    sbo_cov_cap_t *c = (sbo_cov_cap_t *)ctx;
    c->txn_calls++;
    c->last_res = *r;
}

static void on_err_cap(void *ctx, odx_status_t err, const odx_hdr_t *hdr) {
    (void)hdr;
    sbo_cov_cap_t *c = (sbo_cov_cap_t *)ctx;
    c->err_calls++;
    c->last_err = err;
}

static void feed_cli_frame(uint8_t msg_type, uint16_t flags, uint32_t req_id, uint16_t cmd_id, const uint8_t *payload,
                           uint16_t plen) {
    uint8_t wire[ODX_DEFAULT_FRAME_SIZE];
    uint16_t wlen = 0U;
    odx_hdr_t h = {ODX_FRAME_MAGIC, ODX_PROTO_VERSION, msg_type, 20U, flags, 0xAAAABBBBU,
                   req_id,          g_tick_val,        cmd_id,   plen};
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, payload, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cli, wire, wlen));
}

static int32_t sync_cli_send(void *ctx, const uint8_t *data, uint16_t len) {
    sync_loop_t *loop = (sync_loop_t *)ctx;
    loop->tx_calls++;
    if (loop->force_err < 0) { return loop->force_err; }
    if (loop->echo_back && (len > 0U)) { (void)odx_session_feed(loop->server, data, len); }
    return (int32_t)len;
}

static odx_status_t sync_ok_prep(void *ctx, uint16_t cmd_id, const uint8_t *p, uint16_t l) {
    (void)ctx;
    (void)cmd_id;
    (void)p;
    (void)l;
    return ODX_OK;
}

void setUp(void) {
    odx_mock_bus_init(&g_bus, false);
    memset(&g_cap, 0, sizeof(g_cap));
    memset(&g_cli, 0, sizeof(g_cli));
    g_tick_val = 100U;
}

void tearDown(void) {}

void test_wire_status_cmd_id_and_null_clock_anchor(void) {
    odx_app_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_comm_error = on_err_cap;
    odx_pipe_io_t no_clk_io = {g_bus.pipe_io_b.send_bytes, NULL, NULL};
    odx_session_cfg_t cfg = {&no_clk_io, &g_bus.ctx_b,
                             &cbs,       &g_cap,
                             g_cli_rx,   sizeof(g_cli_rx),
                             g_cli_tx,   sizeof(g_cli_tx),
                             1U,         0x10U,
                             20U,        500U,
                             40U,        20U,
                             15U,        0U,
                             false,      NULL,
                             0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_cli, &cfg));
    /* Start txn and pending SCHEMA_REQ before any poll() while get_tick_ms == NULL */
    uint32_t req = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_schema_req(&g_cli, 1U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec(&g_cli, 0x55U, NULL, 0U, 50U, on_done_cap, &g_cap, &req));
    /* First poll at high uptime 0x00100000 must anchor timestamps instead of instant timeout */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&g_cli, 0x00100000U));
    TEST_ASSERT_TRUE(odx_session_txn_busy(&g_cli));
    TEST_ASSERT_TRUE(g_cli.pending_req.active);
    TEST_ASSERT_TRUE(g_cli.hb_waiting_ack);
    /* Pending_req times out at +40ms AND heartbeat times out at +15ms while client_txn active */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_session_poll(&g_cli, 0x00100040U));
    TEST_ASSERT_FALSE(odx_session_txn_busy(&g_cli));
    TEST_ASSERT_FALSE(g_cli.pending_req.active);
    TEST_ASSERT_EQUAL_UINT32(ODX_ERR_TIMEOUT, g_cap.last_res.status);
    TEST_ASSERT_EQUAL_UINT64(1ULL, g_cli.stats.heartbeat_timeouts);
    TEST_ASSERT_EQUAL_UINT64(2ULL, g_cli.stats.req_timeouts);
    /* Wire status > 0 & cmd_id mismatches across ACK / NACK / PREPARE_ACK */
    uint8_t pos_ack[4];
    odx_le_write_i32(pos_ack, 77);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec(&g_cli, 0x10U, NULL, 0U, 0U, on_done_cap, &g_cap, &req));
    feed_cli_frame(ODX_MSG_ACK, ODX_FLAG_IS_RESPONSE, req, 0x10U, pos_ack, 4U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, g_cap.last_res.status);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec(&g_cli, 0x10U, NULL, 0U, 0U, on_done_cap, &g_cap, &req));
    feed_cli_frame(ODX_MSG_ACK, ODX_FLAG_IS_RESPONSE, req, 0x99U, NULL, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SBO_CMD_MISMATCH, g_cap.last_res.status);
    uint8_t pos_nack[8];
    odx_le_write_u16(&pos_nack[0], ODX_NACK_REJECTED);
    odx_le_write_u16(&pos_nack[2], 0U);
    odx_le_write_i32(&pos_nack[4], 123);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec_sbo(&g_cli, 0x20U, NULL, 0U, 0U, on_done_cap, &g_cap, &req));
    feed_cli_frame(ODX_MSG_NACK, ODX_FLAG_IS_RESPONSE, req, 0x20U, pos_nack, 8U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, g_cap.last_res.status);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec_sbo(&g_cli, 0x20U, NULL, 0U, 0U, on_done_cap, &g_cap, &req));
    feed_cli_frame(ODX_MSG_NACK, ODX_FLAG_IS_RESPONSE, req, 0x99U, pos_nack, 8U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SBO_CMD_MISMATCH, g_cap.last_res.status);
}

void test_client_sbo_negative_and_pipe_send_branches(void) {
    odx_app_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_comm_error = on_err_cap;
    odx_pipe_io_t clk_io = {g_bus.pipe_io_b.send_bytes, fixed_tick, NULL};
    odx_session_cfg_t cfg = {&clk_io,  &g_bus.ctx_b,
                             &cbs,     &g_cap,
                             g_cli_rx, sizeof(g_cli_rx),
                             g_cli_tx, sizeof(g_cli_tx),
                             1U,       0x10U,
                             20U,      500U,
                             0U,       0U,
                             0U,       0U,
                             false,    NULL,
                             0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_cli, &cfg));

    /* 1. Invalid CBOR in exec / exec_sbo and send_cmd_prepare */
    uint8_t bad_cbor[1] = {0x1CU};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_SYNTAX,
                            odx_session_exec(&g_cli, 1U, bad_cbor, 1U, 100U, on_done_cap, &g_cap, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_SYNTAX,
                            odx_session_exec_sbo(&g_cli, 1U, bad_cbor, 1U, 100U, on_done_cap, &g_cap, NULL));

    /* 2. Bad message type, bad PREPARE_ACK len / token=0 / cmd mismatch, bad ACK & NACK lens */
    uint32_t req = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec_sbo(&g_cli, 0x30U, NULL, 0U, 100U, on_done_cap, &g_cap, &req));
    feed_cli_frame(ODX_MSG_ACK, ODX_FLAG_IS_RESPONSE, req, 0x30U, NULL, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_MSG_TYPE, g_cap.last_res.status);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec(&g_cli, 0x31U, NULL, 0U, 100U, on_done_cap, &g_cap, &req));
    feed_cli_frame(ODX_MSG_CMD_PREPARE_ACK, ODX_FLAG_IS_RESPONSE, req, 0x31U, NULL, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_MSG_TYPE, g_cap.last_res.status);

    uint8_t pack[ODX_PREPARE_ACK_PAYLOAD_SZ];
    memset(pack, 0, sizeof(pack));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec_sbo(&g_cli, 0x32U, NULL, 0U, 100U, on_done_cap, &g_cap, &req));
    feed_cli_frame(ODX_MSG_CMD_PREPARE_ACK, ODX_FLAG_IS_RESPONSE, req, 0x99U, pack, sizeof(pack));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SBO_CMD_MISMATCH, g_cap.last_res.status);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec_sbo(&g_cli, 0x33U, NULL, 0U, 100U, on_done_cap, &g_cap, &req));
    feed_cli_frame(ODX_MSG_CMD_PREPARE_ACK, ODX_FLAG_IS_RESPONSE, req, 0x33U, pack, 4U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, g_cap.last_res.status);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec_sbo(&g_cli, 0x34U, NULL, 0U, 100U, on_done_cap, &g_cap, &req));
    feed_cli_frame(ODX_MSG_CMD_PREPARE_ACK, ODX_FLAG_IS_RESPONSE, req, 0x34U, pack, sizeof(pack));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SBO_BAD_TOKEN, g_cap.last_res.status);

    uint8_t bad2[2] = {1U, 2U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec(&g_cli, 0x35U, NULL, 0U, 100U, on_done_cap, &g_cap, &req));
    feed_cli_frame(ODX_MSG_ACK, ODX_FLAG_IS_RESPONSE, req, 0x35U, bad2, 2U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, g_cap.last_res.status);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec(&g_cli, 0x36U, NULL, 0U, 100U, on_done_cap, &g_cap, &req));
    feed_cli_frame(ODX_MSG_NACK, ODX_FLAG_IS_RESPONSE, req, 0x36U, bad2, 2U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, g_cap.last_res.status);
    TEST_ASSERT_EQUAL_UINT16(ODX_NACK_INVALID_PAYLOAD, g_cap.last_res.nack_reason);

    /* 0-len NACK & PREPARE_ACK (payload == NULL), peer reboot while client_txn IDLE */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec(&g_cli, 0x3FU, NULL, 0U, 100U, on_done_cap, &g_cap, &req));
    feed_cli_frame(ODX_MSG_NACK, ODX_FLAG_IS_RESPONSE, req, 0x3FU, NULL, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, g_cap.last_res.status);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec_sbo(&g_cli, 0x4AU, NULL, 0U, 100U, on_done_cap, &g_cap, &req));
    feed_cli_frame(ODX_MSG_CMD_PREPARE_ACK, ODX_FLAG_IS_RESPONSE, req, 0x4AU, NULL, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, g_cap.last_res.status);
    feed_cli_frame(ODX_MSG_HEARTBEAT, 0U, 1U, 0U, NULL, 0U);
    feed_cli_frame(ODX_MSG_HEARTBEAT, 0U, 2U, 0U, NULL, 0U); /* peer_boot established */
    {
        uint8_t hb_rb[ODX_DEFAULT_FRAME_SIZE];
        uint16_t rbl = 0U;
        odx_hdr_t rbh = {
            ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_HEARTBEAT, 20U, 0U, 0xBEEFBEEFU, 3U, g_tick_val, 0U, 0U};
        TEST_ASSERT_EQUAL_INT32(ODX_OK,
                                odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &rbh, NULL, hb_rb, sizeof(hb_rb), &rbl, NULL));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cli, hb_rb, rbl)); /* reboot while IDLE */
    }

    /* exec_sbo with NULL callback + clamp_sbo_deadline (ttl=0, ttl>=rem, elapsed>=timeout) */
    uint8_t drain[2048];
    uint8_t half[228] = {0x59U, 0x00U, 0xE1U};
    odx_le_write_u64(&pack[0], 0x1111222233334444ULL);
    odx_le_write_u32(&pack[8], 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec_sbo(&g_cli, 0x37U, NULL, 0U, 100U, NULL, NULL, &req));
    (void)odx_mock_pipe_pop(&g_bus.pipe_b_to_a, drain, sizeof(drain));
    g_bus.pipe_b_to_a.stalled = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_frame(&g_cli, ODX_MSG_SCHEMA_RESP, 0U, 2U, 100U, 1U, half, 228U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_frame(&g_cli, ODX_MSG_SCHEMA_RESP, 0U, 3U, 100U, 1U, half, 228U));
    feed_cli_frame(ODX_MSG_CMD_PREPARE_ACK, ODX_FLAG_IS_RESPONSE, req, 0x37U, pack, sizeof(pack));
    g_bus.pipe_b_to_a.stalled = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&g_cli, g_tick_val));
    feed_cli_frame(ODX_MSG_ACK, ODX_FLAG_IS_RESPONSE, g_cli.client_txn.active_req_id, 0x37U, NULL, 0U);
    TEST_ASSERT_FALSE(odx_session_txn_busy(&g_cli));

    /* elapsed >= timeout_ms branch inside clamp_sbo_deadline */
    (void)odx_mock_pipe_pop(&g_bus.pipe_b_to_a, drain, sizeof(drain));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec_sbo(&g_cli, 0x38U, NULL, 0U, 30U, on_done_cap, &g_cap, &req));
    (void)odx_mock_pipe_pop(&g_bus.pipe_b_to_a, drain, sizeof(drain));
    g_bus.pipe_b_to_a.stalled = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_frame(&g_cli, ODX_MSG_SCHEMA_RESP, 0U, 4U, 100U, 1U, half, 228U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_frame(&g_cli, ODX_MSG_SCHEMA_RESP, 0U, 5U, 100U, 1U, half, 228U));
    g_tick_val += 40U;
    odx_le_write_u32(&pack[8], 100U);
    feed_cli_frame(ODX_MSG_CMD_PREPARE_ACK, ODX_FLAG_IS_RESPONSE, req, 0x38U, pack, sizeof(pack));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_session_poll(&g_cli, g_tick_val));
    g_bus.pipe_b_to_a.stalled = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&g_cli, g_tick_val));
    (void)odx_mock_pipe_pop(&g_bus.pipe_b_to_a, drain, sizeof(drain));

    /* try_send_commit non-TX_BUSY IO error & PENDING_COMMIT poll IO error */
    sync_loop_t loop;
    memset(&loop, 0, sizeof(loop));
    odx_pipe_io_t err_io = {sync_cli_send, fixed_tick, NULL};
    odx_session_cfg_t ecfg = {&err_io,  &loop,
                              &cbs,     &g_cap,
                              g_cli_rx, sizeof(g_cli_rx),
                              g_cli_tx, sizeof(g_cli_tx),
                              1U,       0x10U,
                              20U,      500U,
                              0U,       0U,
                              0U,       0U,
                              false,    NULL,
                              0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_cli, &ecfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec_sbo(&g_cli, 0x39U, NULL, 0U, 100U, on_done_cap, &g_cap, &req));
    loop.force_err = ODX_ERR_IO;
    odx_le_write_u32(&pack[8], 200U);
    feed_cli_frame(ODX_MSG_CMD_PREPARE_ACK, ODX_FLAG_IS_RESPONSE, req, 0x39U, pack, sizeof(pack));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, g_cap.last_res.status);
    TEST_ASSERT_FALSE(odx_session_txn_busy(&g_cli));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_cli, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec_sbo(&g_cli, 0x3AU, NULL, 0U, 500U, on_done_cap, &g_cap, &req));
    (void)odx_mock_pipe_pop(&g_bus.pipe_b_to_a, drain, sizeof(drain));
    g_bus.pipe_b_to_a.stalled = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_frame(&g_cli, ODX_MSG_SCHEMA_RESP, 0U, 6U, 100U, 1U, half, 228U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_frame(&g_cli, ODX_MSG_SCHEMA_RESP, 0U, 7U, 100U, 1U, half, 228U));
    feed_cli_frame(ODX_MSG_CMD_PREPARE_ACK, ODX_FLAG_IS_RESPONSE, req, 0x3AU, pack, sizeof(pack));
    g_bus.pipe_b_to_a.stalled = false;
    g_cli.cfg.io = &err_io;
    g_cli.cfg.io_ctx = &loop;
    loop.force_err = ODX_ERR_IO;
    g_cli.tx_off = 0U;
    g_cli.tx_count = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_session_poll(&g_cli, g_tick_val));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, g_cap.last_res.status);

    /* pending_req schema_busy + txn_busy + mismatched cmd_cancel + send_bytes fail on cancel/hb */
    loop.force_err = 0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_cli, &ecfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_schema_req(&g_cli, 1U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_exec(&g_cli, 2U, NULL, 0U, NULL));
    TEST_ASSERT_EQUAL_UINT8(ODX_MSG_SCHEMA_REQ, g_cli.pending_req.msg_type);
    g_cli.pending_req.active = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec_sbo(&g_cli, 0x40U, NULL, 0U, 100U, on_done_cap, &g_cap, &req));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_schema_req(&g_cli, 2U, NULL));
    TEST_ASSERT_TRUE(g_cli.pending_req.active);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_cancel(&g_cli, 0x9999U, NULL));
    TEST_ASSERT_TRUE(odx_session_txn_busy(&g_cli));
    odx_session_cancel_txn(&g_cli);
    loop.force_err = ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_session_send_cmd_cancel(&g_cli, 0x40U, NULL));

    /* Large odx_session_feed > rx_buf_cap (triggers avail==0 resync inside feed) */
    uint8_t bulk[3000];
    memset(bulk, 0xAAU, sizeof(bulk));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cli, bulk, sizeof(bulk)));
    TEST_ASSERT_TRUE(g_cli.stats.resync_bytes > 2000ULL);

    /* Server SBO bad commit length, missing on_cmd_commit, valid CBOR send_cmd_prepare, and
     * pending_req filters */
    loop.force_err = 0;
    odx_app_callbacks_t srv_min_cbs;
    memset(&srv_min_cbs, 0, sizeof(srv_min_cbs));
    srv_min_cbs.on_cmd_prepare = sync_ok_prep; /* on_cmd_commit intentionally NULL */
    odx_session_cfg_t mcfg = {&err_io,
                              &loop,
                              &srv_min_cbs,
                              &g_cap,
                              g_cli_rx,
                              sizeof(g_cli_rx),
                              g_cli_tx,
                              sizeof(g_cli_tx),
                              1U,
                              0x10U,
                              20U,
                              500U,
                              0U,
                              0U,
                              0U,
                              0U,
                              false,
                              NULL,
                              0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_cli, &mcfg));
    uint8_t ok_cbor[1] = {0x01U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_prepare(&g_cli, 0x50U, ok_cbor, 1U, &req));
    feed_cli_frame(ODX_MSG_HEARTBEAT, 0U, req, 0U, NULL, 0U); /* pending_req active + flags==0 */
    feed_cli_frame(ODX_MSG_HEARTBEAT, ODX_FLAG_IS_RESPONSE, req + 99U, 0U, NULL, 0U); /* req_id mismatch */
    feed_cli_frame(ODX_MSG_CMD_COMMIT, 0U, 10U, 0x50U, NULL, 0U);                     /* bad commit payload length */
    feed_cli_frame(ODX_MSG_CMD_PREPARE, 0U, 11U, 0x50U, ok_cbor, 1U);
    uint8_t tok_b[8];
    odx_le_write_u64(tok_b, g_cli.sbo_token);
    feed_cli_frame(ODX_MSG_CMD_COMMIT, 0U, 12U, 0x50U, tok_b, 8U); /* on_cmd_commit == NULL */
    feed_cli_frame(ODX_MSG_SCHEMA_RESP, ODX_FLAG_IS_RESPONSE, 13U, 1U, NULL, 0U);
    {
        const uint8_t bdat[4] = {1U, 2U, 3U, 4U};
        uint32_t bcrc = odx_crc32c(bdat, 4U);
        uint8_t bfin[8];
        odx_le_write_u32(&bfin[0], 4U);
        odx_le_write_u32(&bfin[4], bcrc);
        uint8_t bchk[12] = {0};
        odx_le_write_u16(&bchk[4], 4U);
        memcpy(&bchk[8], bdat, 4U);
        feed_cli_frame(ODX_MSG_BLOB_START, 0U, 14U, 1U, bfin, 8U);
        feed_cli_frame(ODX_MSG_BLOB_CHUNK, 0U, 15U, 1U, bchk, 12U);
        feed_cli_frame(ODX_MSG_BLOB_FINISH, 0U, 16U, 1U, bfin, 8U); /* on_blob_finish == NULL */
    }
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_wire_status_cmd_id_and_null_clock_anchor);
    RUN_TEST(test_client_sbo_negative_and_pipe_send_branches);
    return UNITY_END();
}
