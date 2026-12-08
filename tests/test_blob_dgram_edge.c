/* SPDX-License-Identifier: Apache-2.0 */
#include <string.h>
#include "unity.h"
#include "mock_io.h"
#include "ordatrix/ordatrix.h"
#include "ordatrix/odx_endian.h"

typedef struct {
    uint32_t err_calls;
    odx_status_t last_err;
    uint32_t reboot_calls;
    uint32_t abort_calls;
    odx_status_t last_abort;
    uint32_t resp_calls;
    odx_status_t txn_status;
    odx_nack_reason_t txn_nack;
    uint32_t txn_calls;
    bool chunk_fail;
    bool finish_fail;
    bool schema_bad_cbor;
} edge_cap_t;

static odx_mock_bus_t g_bus;

static edge_cap_t g_ncap;

static edge_cap_t g_hcap;

static odx_app_callbacks_t g_ncbs;

static odx_app_callbacks_t g_hcbs;

static odx_session_t g_node;

static odx_session_t g_host;

static uint8_t g_nrx[4096];

static uint8_t g_ntx[4096];

static uint8_t g_hrx[4096];

static uint8_t g_htx[4096];

static int32_t g_custom_send_ret = 0;

static int32_t custom_send_pipe_fn(void *ctx, const uint8_t *data, uint16_t len) {
    (void)ctx;
    (void)data;
    return (g_custom_send_ret == 9999) ? (int32_t)(len + 10U) : g_custom_send_ret;
}

static odx_status_t on_blob_chunk_cb(void *ctx, uint32_t off, const uint8_t *d, uint16_t l) {
    (void)off;
    (void)d;
    (void)l;
    edge_cap_t *c = (edge_cap_t *)ctx;
    return c->chunk_fail ? ODX_ERR_IO : ODX_OK;
}

static odx_status_t on_blob_finish_cb(void *ctx, uint16_t bt, uint32_t sz, uint32_t crc) {
    (void)bt;
    (void)sz;
    (void)crc;
    edge_cap_t *c = (edge_cap_t *)ctx;
    return c->finish_fail ? ODX_ERR_REJECTED : ODX_OK;
}

static void on_blob_abort_cb(void *ctx, uint16_t bt, odx_status_t reason) {
    (void)bt;
    edge_cap_t *c = (edge_cap_t *)ctx;
    c->abort_calls++;
    c->last_abort = reason;
}

static odx_status_t on_schema_read_cb(void *ctx, uint16_t sid, uint8_t *out, uint16_t *out_len) {
    (void)sid;
    edge_cap_t *c = (edge_cap_t *)ctx;
    if (c->schema_bad_cbor) {
        out[0] = 0x1CU;
        *out_len = 1U;
        return ODX_OK;
    }
    return ODX_ERR_SCHEMA_UNKNOWN;
}

static odx_status_t on_cmd_prepare_ok(void *ctx, uint16_t cmd_id, const uint8_t *p, uint16_t l) {
    (void)ctx;
    (void)cmd_id;
    (void)p;
    (void)l;
    return ODX_OK;
}

static odx_status_t on_cmd_commit_ok(void *ctx, uint16_t cmd_id) {
    (void)ctx;
    (void)cmd_id;
    return ODX_OK;
}

static void on_resp_cb(void *ctx, const odx_hdr_t *hdr, const uint8_t *p, uint16_t l) {
    (void)hdr;
    (void)p;
    (void)l;
    ((edge_cap_t *)ctx)->resp_calls++;
}

static void on_reboot_cb(void *ctx, uint16_t nid, uint32_t ob, uint32_t nb) {
    (void)nid;
    (void)ob;
    (void)nb;
    ((edge_cap_t *)ctx)->reboot_calls++;
}

static void on_err_cb(void *ctx, odx_status_t err, const odx_hdr_t *hdr) {
    (void)hdr;
    edge_cap_t *c = (edge_cap_t *)ctx;
    c->err_calls++;
    c->last_err = err;
}

static void on_txn_cb(void *ctx, const odx_cmd_result_t *r) {
    edge_cap_t *c = (edge_cap_t *)ctx;
    c->txn_calls++;
    c->txn_status = r->status;
    c->txn_nack = r->nack_reason;
}

static void pump_sessions(void) {
    uint8_t wire[4096];
    for (int i = 0; i < 8; ++i) {
        size_t n1 = odx_mock_pipe_pop(&g_bus.pipe_a_to_b, wire, sizeof(wire));
        if (n1 > 0U) { TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_host, wire, n1)); }
        size_t n2 = odx_mock_pipe_pop(&g_bus.pipe_b_to_a, wire, sizeof(wire));
        if (n2 > 0U) { TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, n2)); }
        if ((n1 == 0U) && (n2 == 0U)) { break; }
    }
}

static void feed_forged_pipe(odx_session_t *dst, uint16_t src_node, uint32_t boot_id, uint8_t msg_type, uint16_t flags,
                             uint32_t req_id, uint16_t schema_or_cmd, const uint8_t *payload, uint16_t payload_len) {
    uint8_t wire[ODX_DEFAULT_FRAME_SIZE];
    uint16_t wlen = 0U;
    odx_hdr_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = ODX_FRAME_MAGIC;
    hdr.proto_ver = ODX_PROTO_VERSION;
    hdr.msg_type = msg_type;
    hdr.node_id = src_node;
    hdr.flags = flags;
    hdr.boot_id = boot_id;
    hdr.seq_or_req_id = req_id;
    hdr.tick_ms = g_bus.now_ms;
    hdr.schema_or_cmd = schema_or_cmd;
    hdr.payload_len = payload_len;
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &hdr, payload, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(dst, wire, wlen));
}

void setUp(void) {
    g_custom_send_ret = 0;
    odx_mock_bus_init(&g_bus, false);
    memset(&g_ncap, 0, sizeof(g_ncap));
    memset(&g_hcap, 0, sizeof(g_hcap));
    memset(&g_ncbs, 0, sizeof(g_ncbs));
    memset(&g_hcbs, 0, sizeof(g_hcbs));
    g_ncbs.on_schema_read = on_schema_read_cb;
    g_ncbs.on_cmd_prepare = on_cmd_prepare_ok;
    g_ncbs.on_cmd_commit = on_cmd_commit_ok;
    g_ncbs.on_blob_chunk = on_blob_chunk_cb;
    g_ncbs.on_blob_finish = on_blob_finish_cb;
    g_ncbs.on_blob_abort = on_blob_abort_cb;
    g_ncbs.on_peer_reboot = on_reboot_cb;
    g_ncbs.on_comm_error = on_err_cb;
    g_hcbs.on_response = on_resp_cb;
    g_hcbs.on_peer_reboot = on_reboot_cb;
    g_hcbs.on_comm_error = on_err_cb;
    odx_session_cfg_t n_cfg = {&g_bus.pipe_io_a,
                               &g_bus.ctx_a,
                               &g_ncbs,
                               &g_ncap,
                               g_nrx,
                               sizeof(g_nrx),
                               g_ntx,
                               sizeof(g_ntx),
                               10U,
                               0x11110001U,
                               1U,
                               100U,
                               100U,
                               0U,
                               0U,
                               0U,
                               false,
                               NULL,
                               0U};
    odx_session_cfg_t h_cfg = {&g_bus.pipe_io_b,
                               &g_bus.ctx_b,
                               &g_hcbs,
                               &g_hcap,
                               g_hrx,
                               sizeof(g_hrx),
                               g_htx,
                               sizeof(g_htx),
                               1U,
                               0x22220001U,
                               10U,
                               100U,
                               100U,
                               0U,
                               0U,
                               0U,
                               false,
                               NULL,
                               0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_node, &n_cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_host, &h_cfg));
}

void tearDown(void) {}

void test_edge_blob_branches(void) {
    uint8_t data[16] = {1U, 2U, 3U};
    odx_blob_tx_t btx;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_send_blob_start(NULL, 1U, 10U, 1U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_send_blob_start(&g_host, 1U, 0U, 1U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_send_blob_chunk(NULL, 1U, 0U, data, 4U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED,
                            odx_session_send_blob_chunk(&g_host, 1U, 0U, data, ODX_BLOB_MAX_CHUNK_DATA + 1U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_send_blob_finish(NULL, 1U, 10U, 1U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_send_blob_abort(NULL, 1U, ODX_ERR_IO, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_blob_tx_init(NULL, &g_host, 1U, data, 16U, 8U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_init(&btx, &g_host, 1U, data, 16U, 0U));
    TEST_ASSERT_TRUE(btx.chunk_size > 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_blob_tx_send_start(NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_blob_tx_send_next_chunk(NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_blob_tx_send_finish(NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_init(&btx, &g_host, 1U, data, 16U, 16U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INCOMPLETE, odx_blob_tx_send_finish(&btx, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_send_start(&btx, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_send_next_chunk(&btx, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BLOB_STATE, odx_blob_tx_send_next_chunk(&btx, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_send_finish(&btx, NULL));
    pump_sessions();
    /* Bad payload lengths & active superseding start */
    uint8_t bad4[4] = {0U};
    feed_forged_pipe(&g_node, 1U, 0x22220001U, ODX_MSG_BLOB_START, 0U, 10U, 1U, bad4, 4U);
    uint8_t zero_sz[8] = {0U};
    feed_forged_pipe(&g_node, 1U, 0x22220001U, ODX_MSG_BLOB_START, 0U, 11U, 1U, zero_sz, 8U);
    uint32_t crc = odx_crc32c(data, 16U);
    uint8_t start8[8];
    odx_le_write_u32(&start8[0], 16U);
    odx_le_write_u32(&start8[4], crc);
    feed_forged_pipe(&g_node, 1U, 0x22220001U, ODX_MSG_BLOB_START, 0U, 12U, 1U, start8, 8U);
    /* Supersede active blob with new start => abort callback fired */
    feed_forged_pipe(&g_node, 1U, 0x22220001U, ODX_MSG_BLOB_START, 0U, 13U, 1U, start8, 8U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BLOB_STATE, g_ncap.last_abort);
    feed_forged_pipe(&g_node, 1U, 0x22220001U, ODX_MSG_BLOB_CHUNK, 0U, 14U, 1U, bad4, 4U);
    feed_forged_pipe(&g_node, 1U, 0x22220001U, ODX_MSG_BLOB_START, 0U, 15U, 1U, start8, 8U);
    uint8_t bad_chunk[12] = {0U};
    odx_le_write_u16(&bad_chunk[4], 1U); /* len=1 != payload_len-8 (4) */
    feed_forged_pipe(&g_node, 1U, 0x22220001U, ODX_MSG_BLOB_CHUNK, 0U, 16U, 1U, bad_chunk, 12U);
    /* on_blob_chunk failure + on_blob_finish failure + BLOB_FINISH bad len + BLOB_ABORT 0-len */
    g_ncap.chunk_fail = true;
    feed_forged_pipe(&g_node, 1U, 0x22220001U, ODX_MSG_BLOB_START, 0U, 17U, 1U, start8, 8U);
    uint8_t good_chunk[24];
    odx_le_write_u32(&good_chunk[0], 0U);
    odx_le_write_u16(&good_chunk[4], 16U);
    odx_le_write_u16(&good_chunk[6], 0U);
    memcpy(&good_chunk[8], data, 16U);
    feed_forged_pipe(&g_node, 1U, 0x22220001U, ODX_MSG_BLOB_CHUNK, 0U, 18U, 1U, good_chunk, 24U);
    g_ncap.chunk_fail = false;
    feed_forged_pipe(&g_node, 1U, 0x22220001U, ODX_MSG_BLOB_START, 0U, 19U, 1U, start8, 8U);
    feed_forged_pipe(&g_node, 1U, 0x22220001U, ODX_MSG_BLOB_FINISH, 0U, 20U, 1U, bad4, 4U);
    g_ncap.finish_fail = true;
    feed_forged_pipe(&g_node, 1U, 0x22220001U, ODX_MSG_BLOB_START, 0U, 21U, 1U, start8, 8U);
    feed_forged_pipe(&g_node, 1U, 0x22220001U, ODX_MSG_BLOB_CHUNK, 0U, 22U, 1U, good_chunk, 24U);
    feed_forged_pipe(&g_node, 1U, 0x22220001U, ODX_MSG_BLOB_FINISH, 0U, 23U, 1U, start8, 8U);
    feed_forged_pipe(&g_node, 1U, 0x22220001U, ODX_MSG_BLOB_ABORT, 0U, 24U, 1U, NULL, 0U);
    pump_sessions();
    TEST_ASSERT_EQUAL_UINT32(5U, g_ncap.abort_calls);
    TEST_ASSERT_TRUE(g_hcap.resp_calls >= 5U);
}

void test_edge_pipe_client_and_sbo_branches(void) {
    uint8_t bad_cbor[1] = {0x1CU};
    TEST_ASSERT_NULL(odx_session_stats(NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_feed(NULL, bad_cbor, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_poll(NULL, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_send_frame(NULL, ODX_MSG_ACK, 0U, 1U, 1U, 0U, NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_send_cmd_exec(NULL, 1U, NULL, 0U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_send_cmd_exec(&g_host, 1U, NULL, 2U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_SYNTAX, odx_session_send_cmd_exec(&g_host, 1U, bad_cbor, 1U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_send_cmd_prepare(NULL, 1U, NULL, 0U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_send_cmd_prepare(&g_host, 1U, NULL, 2U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_SYNTAX, odx_session_send_cmd_prepare(&g_host, 1U, bad_cbor, 1U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_send_cmd_commit(NULL, 1U, 1ULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SBO_BAD_TOKEN, odx_session_send_cmd_commit(&g_host, 1U, 0ULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_exec(NULL, 1U, NULL, 0U, 10U, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_exec_sbo(NULL, 1U, NULL, 0U, 10U, NULL, NULL, NULL));
    /* Peer reboot while blob_rx active + bad node_id */
    uint8_t start8[8] = {16U, 0U, 0U, 0U, 1U, 0U, 0U, 0U};
    feed_forged_pipe(&g_node, 1U, 0x22220001U, ODX_MSG_BLOB_START, 0U, 1U, 1U, start8, 8U);
    feed_forged_pipe(&g_node, 2U, 0x22220001U, ODX_MSG_HEARTBEAT, 0U, 2U, 0U, NULL, 0U);
    TEST_ASSERT_EQUAL_UINT64(1ULL, g_node.stats.frames_bad_node);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_NODE_ID, g_ncap.last_err);
    feed_forged_pipe(&g_node, 1U, 0x22220099U, ODX_MSG_HEARTBEAT, 0U, 3U, 0U, NULL, 0U);
    TEST_ASSERT_EQUAL_UINT64(1ULL, g_node.stats.peer_reboots);
    TEST_ASSERT_EQUAL_UINT32(1U, g_ncap.reboot_calls);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_BOOT_ID, g_ncap.last_abort);
    g_node.peer_boot_id = 0x22220001U;
    /* Invalid CBOR in schema_read, SCHEMA_RESP invalid CBOR & fallback to on_response */
    g_ncap.schema_bad_cbor = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_schema_req(&g_host, 0x10U, NULL));
    pump_sessions();
    feed_forged_pipe(&g_host, 10U, 0x11110001U, ODX_MSG_SCHEMA_RESP, ODX_FLAG_IS_RESPONSE, 9U, 1U, bad_cbor, 1U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_SYNTAX, g_hcap.last_err);
    uint8_t ok_cbor[1] = {0x01U};
    uint32_t resp_before = g_hcap.resp_calls;
    feed_forged_pipe(&g_host, 10U, 0x11110001U, ODX_MSG_SCHEMA_RESP, ODX_FLAG_IS_RESPONSE, 10U, 1U, ok_cbor, 1U);
    TEST_ASSERT_EQUAL_UINT32(resp_before + 1U, g_hcap.resp_calls);
    /* Replay idempotent PREPARE and COMMIT */
    uint8_t sbo_prep[ODX_DEFAULT_FRAME_SIZE];
    odx_hdr_t ph;
    memset(&ph, 0, sizeof(ph));
    ph.magic = ODX_FRAME_MAGIC;
    ph.proto_ver = ODX_PROTO_VERSION;
    ph.msg_type = ODX_MSG_CMD_PREPARE;
    ph.node_id = 1U;
    ph.boot_id = 0x22220001U;
    ph.seq_or_req_id = 50U;
    ph.schema_or_cmd = 0x0010U;
    uint16_t plen = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &ph, NULL, sbo_prep, sizeof(sbo_prep), &plen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, sbo_prep, plen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, sbo_prep, plen));
    uint64_t tok = g_node.sbo_token;
    uint8_t tok_b[8];
    odx_le_write_u64(tok_b, tok);
    feed_forged_pipe(&g_node, 1U, 0x22220001U, ODX_MSG_CMD_COMMIT, 0U, 51U, 0x0010U, tok_b, 8U);
    feed_forged_pipe(&g_node, 1U, 0x22220001U, ODX_MSG_CMD_COMMIT, 0U, 51U, 0x0010U, tok_b, 8U);
    TEST_ASSERT_EQUAL_UINT64(2ULL, g_node.stats.idempotent_hits);
    pump_sessions();
    /* Client txn error responses & timeout_ms=0 default branches */
    uint32_t req = 0U;
    g_host.cfg.req_timeout_ms = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec_sbo(&g_host, 0x01U, NULL, 0U, 0U, on_txn_cb, &g_hcap, &req));
    uint8_t sink[1024];
    (void)odx_mock_pipe_pop(&g_bus.pipe_b_to_a, sink, sizeof(sink));
    uint8_t zero12[ODX_PREPARE_ACK_PAYLOAD_SZ] = {0U};
    feed_forged_pipe(&g_host, 10U, 0x11110001U, ODX_MSG_CMD_PREPARE_ACK, ODX_FLAG_IS_RESPONSE, req, 0x99U, zero12, 12U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SBO_CMD_MISMATCH, g_hcap.txn_status);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec_sbo(&g_host, 0x01U, NULL, 0U, 0U, on_txn_cb, &g_hcap, &req));
    (void)odx_mock_pipe_pop(&g_bus.pipe_b_to_a, sink, sizeof(sink));
    feed_forged_pipe(&g_host, 10U, 0x11110001U, ODX_MSG_CMD_PREPARE_ACK, ODX_FLAG_IS_RESPONSE, req, 0x01U, zero12, 4U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, g_hcap.txn_status);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec_sbo(&g_host, 0x01U, NULL, 0U, 100U, on_txn_cb, &g_hcap, &req));
    (void)odx_mock_pipe_pop(&g_bus.pipe_b_to_a, sink, sizeof(sink));
    feed_forged_pipe(&g_host, 10U, 0x11110001U, ODX_MSG_CMD_PREPARE_ACK, ODX_FLAG_IS_RESPONSE, req, 0x01U, zero12, 12U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SBO_BAD_TOKEN, g_hcap.txn_status);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec_sbo(&g_host, 0x01U, NULL, 0U, 100U, on_txn_cb, &g_hcap, &req));
    (void)odx_mock_pipe_pop(&g_bus.pipe_b_to_a, sink, sizeof(sink));
    feed_forged_pipe(&g_host, 10U, 0x11110001U, ODX_MSG_ACK, ODX_FLAG_IS_RESPONSE, req, 0x01U, NULL, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_MSG_TYPE, g_hcap.txn_status);
    /* WAIT_EXEC_ACK: empty ACK, short ACK, unexpected PREPARE_ACK, NACK status=0 */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec(&g_host, 0x01U, NULL, 0U, 100U, on_txn_cb, &g_hcap, &req));
    feed_forged_pipe(&g_host, 10U, 0x11110001U, ODX_MSG_ACK, ODX_FLAG_IS_RESPONSE, req, 0x01U, NULL, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_hcap.txn_status);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec(&g_host, 0x01U, NULL, 0U, 100U, on_txn_cb, &g_hcap, &req));
    feed_forged_pipe(&g_host, 10U, 0x11110001U, ODX_MSG_ACK, ODX_FLAG_IS_RESPONSE, req, 0x01U, zero12, 2U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, g_hcap.txn_status);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec(&g_host, 0x01U, NULL, 0U, 100U, on_txn_cb, &g_hcap, &req));
    feed_forged_pipe(&g_host, 10U, 0x11110001U, ODX_MSG_CMD_PREPARE_ACK, ODX_FLAG_IS_RESPONSE, req, 0x01U, zero12, 12U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_MSG_TYPE, g_hcap.txn_status);
    uint8_t nack0[8] = {0x06U, 0U, 0U, 0U, 0U, 0U, 0U, 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec(&g_host, 0x01U, NULL, 0U, 100U, on_txn_cb, &g_hcap, &req));
    feed_forged_pipe(&g_host, 10U, 0x11110001U, ODX_MSG_NACK, ODX_FLAG_IS_RESPONSE, req, 0x01U, nack0, 8U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, g_hcap.txn_status);
    /* Custom send_bytes clamp (>chunk) and error (<0), plus rx_buf overflow */
    odx_pipe_io_t custom_tio = {custom_send_pipe_fn, NULL, NULL};
    odx_session_t custom_s;
    odx_session_cfg_t ccfg = {
        &custom_tio, NULL, NULL, NULL, g_htx, sizeof(g_htx), g_nrx, sizeof(g_nrx), 1U, 1U, ODX_NODE_ID_ANY, 0U,
        0U,          0U,   0U,   0U,   false, NULL,          0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&custom_s, &ccfg));
    g_custom_send_ret = 9999;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_heartbeat(&custom_s, NULL));
    g_custom_send_ret = ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_session_send_heartbeat(&custom_s, NULL));
    TEST_ASSERT_EQUAL_UINT64(0ULL, (uint64_t)custom_s.tx_count);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&custom_s, 1U));
    g_custom_send_ret = 0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_heartbeat(&custom_s, NULL));
    g_custom_send_ret = ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_session_poll(&custom_s, 1U));
    g_custom_send_ret = 0;
    /* Feed > rx_buf_cap bytes in one call to cover multi-chunk RX ring drain loop */
    uint8_t valid_hdr[ODX_HDR_SIZE];
    odx_hdr_t bigh = {ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_SCHEMA_RESP, 10U, 0U, 1U, 1U, 1U, 1U, 484U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_hdr_encode(valid_hdr, &bigh));
    static uint8_t separate_rx[ODX_SESSION_MIN_RX_BUF];
    odx_session_cfg_t min_cfg = {&g_bus.pipe_io_a,
                                 &g_bus.ctx_a,
                                 NULL,
                                 NULL,
                                 separate_rx,
                                 ODX_SESSION_MIN_RX_BUF,
                                 g_ntx,
                                 ODX_SESSION_MIN_TX_BUF,
                                 10U,
                                 1U,
                                 ODX_NODE_ID_ANY,
                                 0U,
                                 0U,
                                 0U,
                                 0U,
                                 0U,
                                 false,
                                 NULL,
                                 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&custom_s, &min_cfg));
    static uint8_t feed_in[ODX_SESSION_MIN_RX_BUF + 200U];
    memcpy(feed_in, valid_hdr, ODX_HDR_SIZE);
    memset(feed_in + ODX_HDR_SIZE, 0xAAU, ODX_SESSION_MIN_RX_BUF + 150U);
    memcpy(feed_in + 512U, valid_hdr, ODX_HDR_SIZE);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&custom_s, feed_in, sizeof(feed_in)));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_edge_blob_branches);
    RUN_TEST(test_edge_pipe_client_and_sbo_branches);
    return UNITY_END();
}
