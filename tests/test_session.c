/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/ordatrix.h"
#include "mock_io.h"
#include "unity.h"

#include <string.h>

typedef struct {
    uint32_t exec_calls;
    uint32_t prepare_calls;
    uint32_t commit_calls;
    uint32_t cancel_calls;
    uint16_t last_cmd_id;
    int32_t last_exec_arg;
    uint32_t resp_calls;
    uint8_t last_resp_type;
    uint16_t last_resp_flags;
    uint32_t last_resp_req_id;
    uint16_t last_nack_reason;
    int32_t last_status_code;
    uint64_t last_prepare_token;
    uint32_t comm_errors;
    odx_status_t last_comm_err;
} pipe_test_app_t;

typedef struct {
    odx_mock_bus_t bus;
    odx_session_t node;
    odx_session_t host;
    uint8_t node_rx[ODX_SESSION_MIN_RX_BUF];
    uint8_t node_tx[ODX_SESSION_MIN_TX_BUF * 2U];
    uint8_t host_rx[ODX_SESSION_MIN_RX_BUF];
    uint8_t host_tx[ODX_SESSION_MIN_TX_BUF * 2U];
    pipe_test_app_t node_app;
    pipe_test_app_t host_app;
    odx_app_callbacks_t node_cbs;
    odx_app_callbacks_t host_cbs;
} pipe_pair_t;

static pipe_pair_t g_pair;

static odx_status_t app_on_cmd_exec(void *app_ctx, uint16_t cmd_id, const uint8_t *payload, uint16_t len) {
    pipe_test_app_t *app = (pipe_test_app_t *)app_ctx;
    app->exec_calls++;
    app->last_cmd_id = cmd_id;
    if (len > 0U) {
        odx_cbor_dec_t dec;
        odx_cbor_dec_init(&dec, payload, len);
        int64_t v = 0;
        if (odx_cbor_dec_get_int(&dec, &v) == ODX_OK) { app->last_exec_arg = (int32_t)v; }
    }
    return (cmd_id == 0xDEADU) ? ODX_ERR_REJECTED : ODX_OK;
}

static odx_status_t app_on_cmd_prepare(void *app_ctx, uint16_t cmd_id, const uint8_t *payload, uint16_t len) {
    (void)payload;
    (void)len;
    pipe_test_app_t *app = (pipe_test_app_t *)app_ctx;
    app->prepare_calls++;
    app->last_cmd_id = cmd_id;
    return (cmd_id == 0xBAD0U) ? ODX_ERR_REJECTED : ODX_OK;
}

static odx_status_t app_on_cmd_commit(void *app_ctx, uint16_t cmd_id) {
    pipe_test_app_t *app = (pipe_test_app_t *)app_ctx;
    app->commit_calls++;
    app->last_cmd_id = cmd_id;
    return ODX_OK;
}

static void app_on_cmd_cancel(void *app_ctx, uint16_t cmd_id) {
    pipe_test_app_t *app = (pipe_test_app_t *)app_ctx;
    app->cancel_calls++;
    app->last_cmd_id = cmd_id;
}

static void app_on_response(void *app_ctx, const odx_hdr_t *hdr, const uint8_t *payload, uint16_t len) {
    pipe_test_app_t *app = (pipe_test_app_t *)app_ctx;
    app->resp_calls++;
    app->last_resp_type = hdr->msg_type;
    app->last_resp_flags = hdr->flags;
    app->last_resp_req_id = hdr->seq_or_req_id;
    if ((hdr->msg_type == ODX_MSG_ACK) && (len == ODX_ACK_PAYLOAD_SIZE)) {
        app->last_status_code = odx_le_read_i32(payload);
    } else if ((hdr->msg_type == ODX_MSG_NACK) && (len == ODX_NACK_PAYLOAD_SIZE)) {
        app->last_nack_reason = odx_le_read_u16(&payload[0]);
        app->last_status_code = odx_le_read_i32(&payload[4]);
    } else if ((hdr->msg_type == ODX_MSG_CMD_PREPARE_ACK) && (len == ODX_PREPARE_ACK_PAYLOAD_SZ)) {
        app->last_prepare_token = odx_le_read_u64(&payload[0]);
    }
}

static void app_on_comm_error(void *app_ctx, odx_status_t err, const odx_hdr_t *hdr) {
    (void)hdr;
    pipe_test_app_t *app = (pipe_test_app_t *)app_ctx;
    app->comm_errors++;
    app->last_comm_err = err;
}

static void pump_links(pipe_pair_t *p) {
    uint8_t chunk[512];
    for (int round = 0; round < 8; ++round) {
        size_t n1 = odx_mock_pipe_pop(&p->bus.pipe_a_to_b, chunk, sizeof(chunk));
        if (n1 > 0U) { (void)odx_session_feed(&p->host, chunk, n1); }
        size_t n2 = odx_mock_pipe_pop(&p->bus.pipe_b_to_a, chunk, sizeof(chunk));
        if (n2 > 0U) { (void)odx_session_feed(&p->node, chunk, n2); }
        (void)odx_session_poll(&p->node, p->bus.now_ms);
        (void)odx_session_poll(&p->host, p->bus.now_ms);
        if ((n1 == 0U) && (n2 == 0U) && (p->node.tx_count == 0U) && (p->host.tx_count == 0U)) { break; }
    }
}

void setUp(void) {
    memset(&g_pair, 0, sizeof(g_pair));
    odx_mock_bus_init(&g_pair.bus, false);

    g_pair.node_cbs.on_cmd_exec = app_on_cmd_exec;
    g_pair.node_cbs.on_cmd_prepare = app_on_cmd_prepare;
    g_pair.node_cbs.on_cmd_commit = app_on_cmd_commit;
    g_pair.node_cbs.on_cmd_cancel = app_on_cmd_cancel;
    g_pair.node_cbs.on_comm_error = app_on_comm_error;
    g_pair.host_cbs.on_response = app_on_response;
    g_pair.host_cbs.on_comm_error = app_on_comm_error;

    odx_session_cfg_t nc = {0};
    nc.io = &g_pair.bus.pipe_io_a;
    nc.io_ctx = &g_pair.bus.ctx_a;
    nc.callbacks = &g_pair.node_cbs;
    nc.app_ctx = &g_pair.node_app;
    nc.rx_buf = g_pair.node_rx;
    nc.rx_buf_cap = sizeof(g_pair.node_rx);
    nc.tx_buf = g_pair.node_tx;
    nc.tx_buf_cap = sizeof(g_pair.node_tx);
    nc.node_id = 10U;
    nc.boot_id = 0x10002000U;
    nc.expected_node_id = 20U;
    nc.sbo_ttl_ms = 500U;
    (void)odx_session_init(&g_pair.node, &nc);

    odx_session_cfg_t hc = {0};
    hc.io = &g_pair.bus.pipe_io_b;
    hc.io_ctx = &g_pair.bus.ctx_b;
    hc.callbacks = &g_pair.host_cbs;
    hc.app_ctx = &g_pair.host_app;
    hc.rx_buf = g_pair.host_rx;
    hc.rx_buf_cap = sizeof(g_pair.host_rx);
    hc.tx_buf = g_pair.host_tx;
    hc.tx_buf_cap = sizeof(g_pair.host_tx);
    hc.node_id = 20U;
    hc.boot_id = 0x30004000U;
    hc.expected_node_id = 10U;
    hc.sbo_ttl_ms = 500U;
    (void)odx_session_init(&g_pair.host, &hc);
}

void tearDown(void) {}

static void test_pipe_init_validation_and_bytewise_coalesced_feed(void) {
    odx_session_cfg_t bad = g_pair.node.cfg;
    bad.rx_buf_cap = ODX_SESSION_MIN_RX_BUF - 1U;
    odx_session_t tmp;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_session_init(&tmp, &bad));

    bad = g_pair.node.cfg;
    bad.tx_buf_cap = ODX_SESSION_MIN_TX_BUF - 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_session_init(&tmp, &bad));

    bad = g_pair.node.cfg;
    bad.boot_id = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_BOOT_ID, odx_session_init(&tmp, &bad));

    uint8_t cbor1[16];
    uint8_t cbor2[16];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cbor1, sizeof(cbor1));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_int(&enc, 123));
    size_t l1 = odx_cbor_enc_size(&enc);
    odx_cbor_enc_init(&enc, cbor2, sizeof(cbor2));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_int(&enc, -456));
    size_t l2 = odx_cbor_enc_size(&enc);

    uint32_t r1 = 0U;
    uint32_t r2 = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_exec(&g_pair.host, 1U, cbor1, (uint16_t)l1, &r1));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_exec(&g_pair.host, 2U, cbor2, (uint16_t)l2, &r2));

    uint8_t stream[512];
    size_t slen = odx_mock_pipe_pop(&g_pair.bus.pipe_b_to_a, stream, sizeof(stream));
    TEST_ASSERT_TRUE(slen >= (ODX_ENVELOPE_OVERHEAD * 2U + l1 + l2));

    for (size_t i = 0U; i < slen; ++i) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_pair.node, &stream[i], 1U));
    }
    pump_links(&g_pair);
    TEST_ASSERT_EQUAL_UINT32(2U, g_pair.node_app.exec_calls);
    TEST_ASSERT_EQUAL_UINT16(2U, g_pair.node_app.last_cmd_id);
    TEST_ASSERT_EQUAL_INT32(-456, g_pair.node_app.last_exec_arg);
    TEST_ASSERT_EQUAL_UINT32(2U, g_pair.host_app.resp_calls);
    TEST_ASSERT_EQUAL_UINT8(ODX_MSG_ACK, g_pair.host_app.last_resp_type);
}

static void test_pipe_plus_one_sliding_resync(void) {
    uint8_t cbor[8];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_int(&enc, 777));

    uint8_t real_frame[ODX_DEFAULT_FRAME_SIZE];
    uint16_t real_len = 0U;
    odx_hdr_t hdr = {ODX_FRAME_MAGIC,
                     ODX_PROTO_VERSION,
                     ODX_MSG_CMD_EXEC,
                     20U,
                     0U,
                     0x30004000U,
                     55U,
                     100U,
                     7U,
                     (uint16_t)odx_cbor_enc_size(&enc)};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &hdr, cbor, real_frame,
                                                     (uint16_t)sizeof(real_frame), &real_len, NULL));

    uint8_t noisy[ODX_DEFAULT_FRAME_SIZE + 64U];
    memset(noisy, 0xAA, sizeof(noisy));
    odx_hdr_t fake = hdr;
    fake.payload_len = 12U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_hdr_encode(&noisy[3], &fake));
    size_t real_start = 27U;
    memcpy(&noisy[real_start], real_frame, real_len);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_pair.node, noisy, real_start + real_len));
    pump_links(&g_pair);

    TEST_ASSERT_EQUAL_UINT32(1U, g_pair.node_app.exec_calls);
    TEST_ASSERT_EQUAL_UINT16(7U, g_pair.node_app.last_cmd_id);
    TEST_ASSERT_EQUAL_INT32(777, g_pair.node_app.last_exec_arg);
    TEST_ASSERT_EQUAL_UINT64((uint64_t)real_start, odx_session_stats(&g_pair.node)->resync_bytes);
    TEST_ASSERT_EQUAL_UINT64(1ULL, odx_session_stats(&g_pair.node)->frames_bad_crc);

    odx_hdr_t hdr2 = hdr;
    hdr2.seq_or_req_id = 56U;
    hdr2.tick_ms = 5U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &hdr2, cbor, real_frame,
                                                     (uint16_t)sizeof(real_frame), &real_len, NULL));
    memset(noisy, 0x55, sizeof(noisy));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_hdr_encode(&noisy[3], &fake));
    memcpy(&noisy[9], real_frame, real_len);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_pair.node, noisy, 9U + real_len));
    pump_links(&g_pair);
    TEST_ASSERT_EQUAL_UINT32(2U, g_pair.node_app.exec_calls);
    TEST_ASSERT_EQUAL_UINT64(1ULL, odx_session_stats(&g_pair.node)->frames_bad_crc);
    TEST_ASSERT_EQUAL_UINT64(1ULL, odx_session_stats(&g_pair.node)->frames_bad_header);
}

static void test_pipe_partial_send_backpressure_and_io_error(void) {
    g_pair.bus.pipe_b_to_a.max_send_chunk = 5U;
    g_pair.bus.pipe_b_to_a.stalled = true;

    uint32_t req = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_heartbeat(&g_pair.host, &req));
    TEST_ASSERT_EQUAL_UINT64(ODX_ENVELOPE_OVERHEAD, (uint64_t)g_pair.host.tx_count);
    TEST_ASSERT_EQUAL_UINT64(0ULL, (uint64_t)g_pair.bus.pipe_b_to_a.count);

    g_pair.bus.pipe_b_to_a.stalled = false;
    while (g_pair.host.tx_count > 0U) {
        odx_mock_bus_advance_ms(&g_pair.bus, 1U);
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&g_pair.host, g_pair.bus.now_ms));
    }
    TEST_ASSERT_EQUAL_UINT64(ODX_ENVELOPE_OVERHEAD, (uint64_t)g_pair.bus.pipe_b_to_a.count);

    uint8_t big_cbor[ODX_DEFAULT_MAX_PAYLOAD];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, big_cbor, sizeof(big_cbor));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_bytes(&enc, g_pair.node_rx, 350U));
    uint16_t clen = (uint16_t)odx_cbor_enc_size(&enc);

    g_pair.bus.pipe_b_to_a.stalled = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_exec(&g_pair.host, 1U, big_cbor, clen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_exec(&g_pair.host, 2U, big_cbor, clen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_session_send_cmd_exec(&g_pair.host, 3U, big_cbor, clen, NULL));

    g_pair.bus.pipe_b_to_a.stalled = false;
    g_pair.bus.pipe_b_to_a.force_error = (int32_t)ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_session_poll(&g_pair.host, g_pair.bus.now_ms));
    TEST_ASSERT_EQUAL_UINT64(1ULL, odx_session_stats(&g_pair.host)->tx_io_errors);
}

static void test_pipe_sbo_idempotency_nan_and_heartbeat(void) {
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_commit(&g_pair.host, 11U, 0x123456789ABCDEF0ULL, NULL));
    pump_links(&g_pair);
    TEST_ASSERT_EQUAL_UINT8(ODX_MSG_NACK, g_pair.host_app.last_resp_type);
    TEST_ASSERT_EQUAL_UINT16(ODX_NACK_SBO_NOT_ARMED, g_pair.host_app.last_nack_reason);
    TEST_ASSERT_EQUAL_UINT32(0U, g_pair.node_app.commit_calls);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_prepare(&g_pair.host, 11U, NULL, 0U, NULL));
    pump_links(&g_pair);
    TEST_ASSERT_EQUAL_UINT8(ODX_MSG_CMD_PREPARE_ACK, g_pair.host_app.last_resp_type);
    uint64_t tok = g_pair.host_app.last_prepare_token;
    TEST_ASSERT_TRUE(tok != 0ULL);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_commit(&g_pair.host, 11U, tok ^ 1ULL, NULL));
    pump_links(&g_pair);
    TEST_ASSERT_EQUAL_UINT16(ODX_NACK_SBO_BAD_TOKEN, g_pair.host_app.last_nack_reason);
    TEST_ASSERT_EQUAL_UINT32(0U, g_pair.node_app.commit_calls);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_commit(&g_pair.host, 11U, tok, NULL));
    pump_links(&g_pair);
    TEST_ASSERT_EQUAL_UINT16(ODX_NACK_SBO_NOT_ARMED, g_pair.host_app.last_nack_reason);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_prepare(&g_pair.host, 11U, NULL, 0U, NULL));
    pump_links(&g_pair);
    tok = g_pair.host_app.last_prepare_token;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_commit(&g_pair.host, 12U, tok, NULL));
    pump_links(&g_pair);
    TEST_ASSERT_EQUAL_UINT16(ODX_NACK_SBO_CMD_MISMATCH, g_pair.host_app.last_nack_reason);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_prepare(&g_pair.host, 11U, NULL, 0U, NULL));
    pump_links(&g_pair);
    tok = g_pair.host_app.last_prepare_token;
    odx_mock_bus_advance_ms(&g_pair.bus, 600U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_commit(&g_pair.host, 11U, tok, NULL));
    pump_links(&g_pair);
    TEST_ASSERT_EQUAL_UINT16(ODX_NACK_SBO_EXPIRED, g_pair.host_app.last_nack_reason);
    TEST_ASSERT_EQUAL_UINT32(0U, g_pair.node_app.commit_calls);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_prepare(&g_pair.host, 15U, NULL, 0U, NULL));
    pump_links(&g_pair);
    tok = g_pair.host_app.last_prepare_token;

    uint8_t tok_buf[8];
    odx_le_write_u64(tok_buf, tok);
    uint32_t commit_req_id = 9001U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_frame(&g_pair.host, ODX_MSG_CMD_COMMIT, ODX_FLAG_NONE,
                                                           commit_req_id, g_pair.bus.now_ms, 15U, tok_buf, 8U));
    pump_links(&g_pair);
    TEST_ASSERT_EQUAL_UINT8(ODX_MSG_ACK, g_pair.host_app.last_resp_type);
    TEST_ASSERT_EQUAL_UINT16(0U, (uint16_t)(g_pair.host_app.last_resp_flags & ODX_FLAG_IDEMPOTENT_HIT));
    TEST_ASSERT_EQUAL_UINT32(1U, g_pair.node_app.commit_calls);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_frame(&g_pair.host, ODX_MSG_CMD_COMMIT, ODX_FLAG_NONE,
                                                           commit_req_id, g_pair.bus.now_ms, 15U, tok_buf, 8U));
    pump_links(&g_pair);
    TEST_ASSERT_EQUAL_UINT8(ODX_MSG_ACK, g_pair.host_app.last_resp_type);
    TEST_ASSERT_TRUE((g_pair.host_app.last_resp_flags & ODX_FLAG_IDEMPOTENT_HIT) != 0U);
    TEST_ASSERT_EQUAL_UINT32(1U, g_pair.node_app.commit_calls);
    TEST_ASSERT_EQUAL_UINT64(1ULL, odx_session_stats(&g_pair.node)->idempotent_hits);

    uint32_t before_exec = g_pair.node_app.exec_calls;
    const uint8_t nan_cbor[5] = {0xFAU, 0x7FU, 0xC0U, 0x00U, 0x00U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_frame(&g_pair.host, ODX_MSG_CMD_EXEC, ODX_FLAG_NONE, 9002U,
                                                           g_pair.bus.now_ms, 22U, nan_cbor, 5U));
    pump_links(&g_pair);
    TEST_ASSERT_EQUAL_UINT32(before_exec, g_pair.node_app.exec_calls);
    TEST_ASSERT_EQUAL_UINT8(ODX_MSG_NACK, g_pair.host_app.last_resp_type);
    TEST_ASSERT_EQUAL_UINT16(ODX_NACK_NOT_FINITE, g_pair.host_app.last_nack_reason);

    g_pair.host.cfg.heartbeat_interval_ms = 100U;
    g_pair.host.cfg.heartbeat_timeout_ms = 150U;
    g_pair.host.hb_last_tx_ms = g_pair.bus.now_ms;
    odx_mock_bus_advance_ms(&g_pair.bus, 120U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&g_pair.host, g_pair.bus.now_ms));
    TEST_ASSERT_TRUE(g_pair.host.hb_waiting_ack);
    odx_mock_bus_advance_ms(&g_pair.bus, 160U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_session_poll(&g_pair.host, g_pair.bus.now_ms));
    TEST_ASSERT_EQUAL_UINT64(1ULL, odx_session_stats(&g_pair.host)->heartbeat_timeouts);

    uint32_t exec_before = g_pair.node_app.exec_calls;
    uint32_t err_before = g_pair.node_app.comm_errors;
    uint8_t rogue_frame[ODX_DEFAULT_FRAME_SIZE];
    uint16_t rogue_len = 0U;
    odx_hdr_t rogue_hdr = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_CMD_EXEC, 99U, 0U, 0x30004000U, 9003U, g_pair.bus.now_ms, 5U, 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &rogue_hdr, NULL, rogue_frame,
                                                     (uint16_t)sizeof(rogue_frame), &rogue_len, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_pair.node, rogue_frame, rogue_len));
    TEST_ASSERT_EQUAL_UINT32(exec_before, g_pair.node_app.exec_calls);
    TEST_ASSERT_EQUAL_UINT64(1ULL, odx_session_stats(&g_pair.node)->frames_bad_node);
    TEST_ASSERT_EQUAL_UINT32(err_before + 1U, g_pair.node_app.comm_errors);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_NODE_ID, g_pair.node_app.last_comm_err);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_pipe_init_validation_and_bytewise_coalesced_feed);
    RUN_TEST(test_pipe_plus_one_sliding_resync);
    RUN_TEST(test_pipe_partial_send_backpressure_and_io_error);
    RUN_TEST(test_pipe_sbo_idempotency_nan_and_heartbeat);
    return UNITY_END();
}
