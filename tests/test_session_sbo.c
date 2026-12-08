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

static int32_t sync_srv_send(void *ctx, const uint8_t *data, uint16_t len) {
    sync_loop_t *loop = (sync_loop_t *)ctx;
    if (len > 0U) { (void)odx_session_feed(loop->client, data, len); }
    return (int32_t)len;
}

static odx_status_t sync_ok_exec(void *ctx, uint16_t cmd_id, const uint8_t *p, uint16_t l) {
    (void)ctx;
    (void)cmd_id;
    (void)p;
    (void)l;
    return ODX_OK;
}

static odx_status_t sync_ok_prep(void *ctx, uint16_t cmd_id, const uint8_t *p, uint16_t l) {
    (void)ctx;
    (void)cmd_id;
    (void)p;
    (void)l;
    return ODX_OK;
}

static odx_status_t sync_ok_commit(void *ctx, uint16_t cmd_id) {
    (void)ctx;
    (void)cmd_id;
    return ODX_OK;
}

static odx_status_t sync_ok_schema(void *ctx, uint16_t sid, uint8_t *out, uint16_t *out_len) {
    (void)ctx;
    (void)sid;
    out[0] = 0x01U;
    *out_len = 1U;
    return ODX_OK;
}

void setUp(void) {
    odx_mock_bus_init(&g_bus, false);
    memset(&g_cap, 0, sizeof(g_cap));
    memset(&g_cli, 0, sizeof(g_cli));
    g_tick_val = 100U;
}

void tearDown(void) {}

void test_pending_commit_recovery_and_sbo_ttl_clamp(void) {
    odx_app_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_comm_error = on_err_cap;
    odx_session_cfg_t cfg = {&g_bus.pipe_io_b,
                             &g_bus.ctx_b,
                             &cbs,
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
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_cli, &cfg));
    g_cli.cfg.io = &(odx_pipe_io_t){g_bus.pipe_io_b.send_bytes, fixed_tick, NULL};
    /* Saturate TX buf while pipe is stalled so CMD_COMMIT hits TX_BUSY -> ODX_TXN_PENDING_COMMIT */
    uint32_t req = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec_sbo(&g_cli, 0x0040U, NULL, 0U, 5000U, on_done_cap, &g_cap, &req));
    uint8_t drain[2048];
    (void)odx_mock_pipe_pop(&g_bus.pipe_b_to_a, drain, sizeof(drain));
    g_bus.pipe_b_to_a.stalled = true;
    uint8_t half[228] = {0x59U, 0x00U, 0xE1U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_frame(&g_cli, ODX_MSG_SCHEMA_RESP, 0U, 2U, 100U, 1U, half, 228U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_frame(&g_cli, ODX_MSG_SCHEMA_RESP, 0U, 3U, 100U, 1U, half, 228U));
    uint8_t pack[ODX_PREPARE_ACK_PAYLOAD_SZ];
    odx_le_write_u64(&pack[0], 0xCAFEBABE12345678ULL);
    odx_le_write_u32(&pack[8], 200U); /* sbo_ttl_ms = 200 < 5000 */
    feed_cli_frame(ODX_MSG_CMD_PREPARE_ACK, ODX_FLAG_IS_RESPONSE, req, 0x0040U, pack, sizeof(pack));
    TEST_ASSERT_EQUAL_UINT8(ODX_TXN_PENDING_COMMIT, g_cli.client_txn.state);
    TEST_ASSERT_EQUAL_UINT64(0xCAFEBABE12345678ULL, g_cli.client_txn.pending_token);
    TEST_ASSERT_EQUAL_UINT32(200U, g_cli.client_txn.timeout_ms);
    TEST_ASSERT_EQUAL_UINT32(0U, g_cap.txn_calls);
    /* Ignored response with req_id == 0 while PENDING_COMMIT */
    feed_cli_frame(ODX_MSG_ACK, ODX_FLAG_IS_RESPONSE, 0U, 0x0040U, NULL, 0U);
    TEST_ASSERT_EQUAL_UINT8(ODX_TXN_PENDING_COMMIT, g_cli.client_txn.state);
    /* Polling while still stalled stays PENDING_COMMIT */
    g_tick_val = 150U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&g_cli, g_tick_val));
    TEST_ASSERT_EQUAL_UINT8(ODX_TXN_PENDING_COMMIT, g_cli.client_txn.state);
    /* Unstall pipe -> poll flushes TX ring AND sends CMD_COMMIT automatically */
    g_bus.pipe_b_to_a.stalled = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&g_cli, g_tick_val));
    TEST_ASSERT_EQUAL_UINT8(ODX_TXN_WAIT_COMMIT_ACK, g_cli.client_txn.state);
    feed_cli_frame(ODX_MSG_ACK, ODX_FLAG_IS_RESPONSE, g_cli.client_txn.active_req_id, 0x0040U, NULL, 0U);
    TEST_ASSERT_EQUAL_UINT32(1U, g_cap.txn_calls);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_cap.last_res.status);
    (void)odx_mock_pipe_pop(&g_bus.pipe_b_to_a, drain, sizeof(drain));
    /* PENDING_COMMIT with timeout_ms=0 clamped by sbo_ttl_ms=80 expires when stalled past 80ms */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec_sbo(&g_cli, 0x0041U, NULL, 0U, 0U, on_done_cap, &g_cap, &req));
    (void)odx_mock_pipe_pop(&g_bus.pipe_b_to_a, drain, sizeof(drain));
    g_bus.pipe_b_to_a.stalled = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_frame(&g_cli, ODX_MSG_SCHEMA_RESP, 0U, 5U, 150U, 1U, half, 228U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_frame(&g_cli, ODX_MSG_SCHEMA_RESP, 0U, 6U, 150U, 1U, half, 228U));
    odx_le_write_u32(&pack[8], 80U);
    feed_cli_frame(ODX_MSG_CMD_PREPARE_ACK, ODX_FLAG_IS_RESPONSE, req, 0x0041U, pack, sizeof(pack));
    TEST_ASSERT_EQUAL_UINT8(ODX_TXN_PENDING_COMMIT, g_cli.client_txn.state);
    g_tick_val = 235U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_session_poll(&g_cli, g_tick_val));
    TEST_ASSERT_EQUAL_UINT32(2U, g_cap.txn_calls);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, g_cap.last_res.status);
    g_bus.pipe_b_to_a.stalled = false;
}

void test_sync_reentrant_loopback_and_cancel_abort(void) {
    sync_loop_t loop;
    memset(&loop, 0, sizeof(loop));
    odx_session_t srv;
    loop.client = &g_cli;
    loop.server = &srv;
    loop.echo_back = true;
    odx_pipe_io_t cli_io = {sync_cli_send, fixed_tick, NULL};
    odx_pipe_io_t srv_io = {sync_srv_send, fixed_tick, NULL};
    odx_app_callbacks_t srv_cbs;
    memset(&srv_cbs, 0, sizeof(srv_cbs));
    srv_cbs.on_cmd_exec = sync_ok_exec;
    srv_cbs.on_cmd_prepare = sync_ok_prep;
    srv_cbs.on_cmd_commit = sync_ok_commit;
    srv_cbs.on_schema_read = sync_ok_schema;
    odx_session_cfg_t scfg = {&srv_io,     &loop,
                              &srv_cbs,    &loop,
                              loop.srv_rx, sizeof(loop.srv_rx),
                              loop.srv_tx, sizeof(loop.srv_tx),
                              20U,         0x20U,
                              1U,          500U,
                              0U,          0U,
                              0U,          0U,
                              false,       NULL,
                              0U};
    odx_session_cfg_t ccfg = {&cli_io,  &loop,
                              NULL,     NULL,
                              g_cli_rx, sizeof(g_cli_rx),
                              g_cli_tx, sizeof(g_cli_tx),
                              1U,       0x10U,
                              20U,      500U,
                              0U,       50U,
                              50U,      0U,
                              false,    NULL,
                              0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&srv, &scfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_cli, &ccfg));
    /* Synchronous reentrancy completes exec, exec_sbo, heartbeat, and schema_req inline */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec(&g_cli, 1U, NULL, 0U, 200U, on_done_cap, &g_cap, NULL));
    TEST_ASSERT_FALSE(odx_session_txn_busy(&g_cli));
    TEST_ASSERT_EQUAL_UINT32(1U, g_cap.txn_calls);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_cap.last_res.status);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec_sbo(&g_cli, 2U, NULL, 0U, 200U, on_done_cap, &g_cap, NULL));
    TEST_ASSERT_FALSE(odx_session_txn_busy(&g_cli));
    TEST_ASSERT_EQUAL_UINT32(2U, g_cap.txn_calls);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_cap.last_res.status);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_schema_req(&g_cli, 1U, NULL));
    TEST_ASSERT_FALSE(g_cli.pending_req.active);
    g_tick_val = 150U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&g_cli, g_tick_val));
    TEST_ASSERT_FALSE(g_cli.hb_waiting_ack);
    /* cancel_txn & abort_txn + send_cmd_cancel error rollback + heartbeat rollback */
    loop.echo_back = false;
    odx_session_cancel_txn(NULL);
    odx_session_abort_txn(NULL, ODX_ERR_IO);
    odx_session_abort_txn(&g_cli, ODX_ERR_IO);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_send_cmd_cancel(NULL, 1U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec(&g_cli, 7U, NULL, 0U, 200U, on_done_cap, &g_cap, NULL));
    odx_session_cancel_txn(&g_cli);
    TEST_ASSERT_FALSE(odx_session_txn_busy(&g_cli));
    TEST_ASSERT_EQUAL_UINT32(2U, g_cap.txn_calls);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec(&g_cli, 8U, NULL, 0U, 200U, on_done_cap, &g_cap, NULL));
    odx_session_abort_txn(&g_cli, ODX_OK);
    TEST_ASSERT_FALSE(odx_session_txn_busy(&g_cli));
    TEST_ASSERT_EQUAL_UINT32(3U, g_cap.txn_calls);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, g_cap.last_res.status);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec(&g_cli, 9U, NULL, 0U, 200U, on_done_cap, &g_cap, NULL));
    loop.force_err = ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_session_send_cmd_cancel(&g_cli, 9U, NULL));
    TEST_ASSERT_TRUE(odx_session_txn_busy(&g_cli)); /* rolled back on send fail */
    loop.force_err = 0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_cancel(&g_cli, 9U, NULL));
    TEST_ASSERT_FALSE(odx_session_txn_busy(&g_cli));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_pending_commit_recovery_and_sbo_ttl_clamp);
    RUN_TEST(test_sync_reentrant_loopback_and_cancel_abort);
    return UNITY_END();
}
