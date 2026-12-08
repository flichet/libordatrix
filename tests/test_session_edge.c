/* SPDX-License-Identifier: Apache-2.0 */
#include <string.h>
#include "unity.h"
#include "mock_io.h"
#include "ordatrix/odx_blob.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_endian.h"

typedef struct {
    uint32_t exec_calls;
    uint16_t last_cmd_id;
    uint16_t last_payload_len;
    uint8_t last_payload[ODX_DEFAULT_MAX_PAYLOAD];
    uint32_t resp_calls;
    uint16_t last_resp_flags;
    uint8_t last_resp_type;
    uint32_t last_resp_req_id;
    uint16_t last_resp_cmd;
    uint16_t last_resp_len;
    uint8_t last_resp_payload[ODX_DEFAULT_MAX_PAYLOAD];
    uint32_t err_calls;
    odx_status_t last_err;
    uint32_t txn_calls;
    odx_cmd_result_t last_txn;
} edge_pipe_cap_t;

static odx_mock_bus_t g_bus;

static edge_pipe_cap_t g_ncap;

static edge_pipe_cap_t g_hcap;

static odx_app_callbacks_t g_node_cbs;

static odx_app_callbacks_t g_host_cbs;

static odx_session_t g_node;

static odx_session_t g_host;

static uint8_t g_node_rx[4096];

static uint8_t g_node_tx[4096];

static uint8_t g_host_rx[4096];

static uint8_t g_host_tx[4096];

static odx_status_t on_cmd_exec_cap(void *ctx, uint16_t cmd_id, const uint8_t *payload, uint16_t len) {
    edge_pipe_cap_t *c = (edge_pipe_cap_t *)ctx;
    c->exec_calls++;
    c->last_cmd_id = cmd_id;
    c->last_payload_len = len;
    if ((payload != NULL) && (len > 0U) && (len <= sizeof(c->last_payload))) { memcpy(c->last_payload, payload, len); }
    return ODX_OK;
}

static odx_status_t on_cmd_prepare_cap(void *ctx, uint16_t cmd_id, const uint8_t *p, uint16_t l) {
    (void)ctx;
    (void)cmd_id;
    (void)p;
    (void)l;
    return ODX_OK;
}

static odx_status_t on_cmd_commit_cap(void *ctx, uint16_t cmd_id) {
    edge_pipe_cap_t *c = (edge_pipe_cap_t *)ctx;
    c->exec_calls++;
    c->last_cmd_id = cmd_id;
    return ODX_OK;
}

static void on_resp_cap(void *ctx, const odx_hdr_t *hdr, const uint8_t *payload, uint16_t len) {
    edge_pipe_cap_t *c = (edge_pipe_cap_t *)ctx;
    c->resp_calls++;
    c->last_resp_flags = hdr->flags;
    c->last_resp_type = hdr->msg_type;
    c->last_resp_req_id = hdr->seq_or_req_id;
    c->last_resp_cmd = hdr->schema_or_cmd;
    c->last_resp_len = len;
    if ((payload != NULL) && (len > 0U) && (len <= sizeof(c->last_resp_payload))) {
        memcpy(c->last_resp_payload, payload, len);
    }
}

static void on_err_cap(void *ctx, odx_status_t err, const odx_hdr_t *hdr) {
    (void)hdr;
    edge_pipe_cap_t *c = (edge_pipe_cap_t *)ctx;
    c->err_calls++;
    c->last_err = err;
}

static void on_txn_cap(void *ctx, const odx_cmd_result_t *res) {
    edge_pipe_cap_t *c = (edge_pipe_cap_t *)ctx;
    c->txn_calls++;
    c->last_txn = *res;
}

static void drain_pipe_pair(odx_session_t *a, odx_session_t *b) {
    uint8_t wire[4096];
    for (int round = 0; round < 16; ++round) {
        bool moved = false;
        size_t n = odx_mock_pipe_pop(&g_bus.pipe_a_to_b, wire, sizeof(wire));
        if (n > 0U) {
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(b, wire, n));
            moved = true;
        }
        n = odx_mock_pipe_pop(&g_bus.pipe_b_to_a, wire, sizeof(wire));
        if (n > 0U) {
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(a, wire, n));
            moved = true;
        }
        if (!moved) { break; }
    }
}

static void init_standard_pair(uint32_t sbo_ttl_ms, uint32_t req_timeout_ms, uint32_t hb_interval_ms,
                               uint32_t hb_timeout_ms) {
    memset(&g_node_cbs, 0, sizeof(g_node_cbs));
    g_node_cbs.on_cmd_exec = on_cmd_exec_cap;
    g_node_cbs.on_cmd_prepare = on_cmd_prepare_cap;
    g_node_cbs.on_cmd_commit = on_cmd_commit_cap;
    g_node_cbs.on_comm_error = on_err_cap;
    memset(&g_host_cbs, 0, sizeof(g_host_cbs));
    g_host_cbs.on_response = on_resp_cap;
    g_host_cbs.on_comm_error = on_err_cap;
    odx_session_cfg_t node_cfg = {
        &g_bus.pipe_io_a,  &g_bus.ctx_a, &g_node_cbs, &g_ncap, g_node_rx,  sizeof(g_node_rx), g_node_tx,
        sizeof(g_node_tx), 10U,          0xAAAA0001U, 1U,      sbo_ttl_ms, req_timeout_ms,    hb_interval_ms,
        hb_timeout_ms,     0U,           false,       NULL,    0U};
    odx_session_cfg_t host_cfg = {&g_bus.pipe_io_b,
                                  &g_bus.ctx_b,
                                  &g_host_cbs,
                                  &g_hcap,
                                  g_host_rx,
                                  sizeof(g_host_rx),
                                  g_host_tx,
                                  sizeof(g_host_tx),
                                  1U,
                                  0xBBBB0001U,
                                  10U,
                                  sbo_ttl_ms,
                                  req_timeout_ms,
                                  0U,
                                  0U,
                                  0U,
                                  false,
                                  NULL,
                                  0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_node, &node_cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_host, &host_cfg));
}

void setUp(void) {
    odx_mock_bus_init(&g_bus, false);
    memset(&g_ncap, 0, sizeof(g_ncap));
    memset(&g_hcap, 0, sizeof(g_hcap));
    memset(&g_node, 0, sizeof(g_node));
    memset(&g_host, 0, sizeof(g_host));
}

void tearDown(void) {}

void test_pipe_wraparound_req_id_sbo_timeouts_and_heartbeat(void) {
    g_bus.now_ms = 0xFFFFFFF0U;
    init_standard_pair(30U, 40U, 20U, 15U);
    /* next_req_id wraps UINT32_MAX -> 1 (skips 0) on PIPE and BLOB sends */
    g_host.next_req_id = 0xFFFFFFFEU;
    uint32_t req = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_exec(&g_host, 0x10U, NULL, 0U, &req));
    TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFEU, req);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_exec(&g_host, 0x11U, NULL, 0U, &req));
    TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFU, req);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_exec(&g_host, 0x12U, NULL, 0U, &req));
    TEST_ASSERT_EQUAL_UINT32(1U, req);
    drain_pipe_pair(&g_node, &g_host);
    g_host.next_req_id = 0xFFFFFFFEU;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_blob_start(&g_host, 1U, 10U, 0x1234U, &req));
    TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFEU, req);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_blob_finish(&g_host, 1U, 10U, 0x1234U, &req));
    TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFU, req);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_blob_abort(&g_host, 1U, ODX_ERR_REJECTED, &req));
    TEST_ASSERT_EQUAL_UINT32(1U, req);
    drain_pipe_pair(&g_node, &g_host);
    /* SBO TTL valid across UINT32_MAX -> 0 (armed at 0xFFFFFFF0, commit at 0x00000008: 24ms <=
     * 30ms) */
    g_bus.now_ms = 0xFFFFFFF0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_prepare(&g_host, 0x20U, NULL, 0U, &req));
    drain_pipe_pair(&g_node, &g_host);
    TEST_ASSERT_EQUAL_UINT8(ODX_MSG_CMD_PREPARE_ACK, g_hcap.last_resp_type);
    uint64_t tok = odx_le_read_u64(g_hcap.last_resp_payload);
    odx_mock_bus_advance_ms(&g_bus, 24U); /* now_ms = 0x00000008 */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_commit(&g_host, 0x20U, tok, &req));
    drain_pipe_pair(&g_node, &g_host);
    TEST_ASSERT_EQUAL_UINT8(ODX_MSG_ACK, g_hcap.last_resp_type);
    TEST_ASSERT_EQUAL_UINT64(1ULL, g_node.stats.sbo_committed);
    /* SBO TTL expired across wraparound (armed at 0xFFFFFFFA, poll at 0x00000019: 31ms > 30ms) */
    g_bus.now_ms = 0xFFFFFFFAU;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_prepare(&g_host, 0x21U, NULL, 0U, &req));
    drain_pipe_pair(&g_node, &g_host);
    g_bus.now_ms = 0x00000019U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&g_node, g_bus.now_ms));
    TEST_ASSERT_EQUAL_UINT64(1ULL, g_node.stats.sbo_expired);
    /* Unanswered pending_req timeout + client_txn timeout across UINT32_MAX -> 0 */
    g_bus.now_ms = 0xFFFFFFF0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec(&g_host, 0x30U, NULL, 0U, 40U, on_txn_cap, &g_hcap, &req));
    uint8_t sink[1024];
    (void)odx_mock_pipe_pop(&g_bus.pipe_b_to_a, sink, sizeof(sink));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&g_host, 0x00000017U)); /* 39ms */
    TEST_ASSERT_EQUAL_UINT32(0U, g_hcap.txn_calls);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_session_poll(&g_host, 0x00000018U)); /* 40ms */
    TEST_ASSERT_EQUAL_UINT32(1U, g_hcap.txn_calls);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, g_hcap.last_txn.status);
    /* Raw unanswered send_cmd_exec triggering pending_req req_timeout_ms across wraparound */
    g_bus.now_ms = 0xFFFFFFF2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_exec(&g_host, 0x31U, NULL, 0U, &req));
    (void)odx_mock_pipe_pop(&g_bus.pipe_b_to_a, sink, sizeof(sink));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&g_host, 0x00000019U));          /* 39ms */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_session_poll(&g_host, 0x0000001AU)); /* 40ms */
    TEST_ASSERT_EQUAL_UINT64(2ULL, g_host.stats.req_timeouts);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, g_hcap.last_err);
    /* Heartbeat send interval + timeout across UINT32_MAX -> 0 */
    g_node.hb_last_tx_ms = 0xFFFFFFF4U;
    g_node.hb_waiting_ack = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&g_node, 0x00000007U)); /* 19ms */
    TEST_ASSERT_FALSE(g_node.hb_waiting_ack);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&g_node, 0x00000008U)); /* 20ms */
    TEST_ASSERT_TRUE(g_node.hb_waiting_ack);
    (void)odx_mock_pipe_pop(&g_bus.pipe_a_to_b, sink, sizeof(sink));
    g_node.hb_last_tx_ms = 0xFFFFFFFCU; /* Re-anchor hb_last_tx_ms before wraparound */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&g_node, 0x0000000AU));          /* 14ms */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_session_poll(&g_node, 0x0000000BU)); /* 15ms */
    TEST_ASSERT_EQUAL_UINT64(1ULL, g_node.stats.heartbeat_timeouts);
}

void test_pipe_idempotency_ring_eviction(void) {
    init_standard_pair(1000U, 1000U, 0U, 0U);
    uint8_t cmd_frames[22][128];
    uint16_t cmd_lens[22];
    for (uint32_t i = 0U; i < 22U; ++i) {
        odx_hdr_t hdr;
        memset(&hdr, 0, sizeof(hdr));
        hdr.magic = ODX_FRAME_MAGIC;
        hdr.proto_ver = ODX_PROTO_VERSION;
        hdr.msg_type = ODX_MSG_CMD_EXEC;
        hdr.node_id = 1U;
        hdr.boot_id = 0xBBBB0001U;
        hdr.seq_or_req_id = i + 1U;
        hdr.tick_ms = 100U + i;
        hdr.schema_or_cmd = (uint16_t)(0x0200U + i);
        hdr.payload_len = 0U;
        TEST_ASSERT_EQUAL_INT32(
            ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &hdr, NULL, cmd_frames[i], 128U, &cmd_lens[i], NULL));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, cmd_frames[i], cmd_lens[i]));
        drain_pipe_pair(&g_node, &g_host);
    }
    TEST_ASSERT_EQUAL_UINT32(22U, g_ncap.exec_calls);
    TEST_ASSERT_EQUAL_UINT64(0ULL, g_node.stats.idempotent_hits);
    /* Last 16 requests (indices 6..21 -> req_id 7..22) MUST hit cache */
    for (uint32_t i = 6U; i < 22U; ++i) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, cmd_frames[i], cmd_lens[i]));
        drain_pipe_pair(&g_node, &g_host);
        TEST_ASSERT_EQUAL_UINT8(ODX_MSG_ACK, g_hcap.last_resp_type);
        TEST_ASSERT_TRUE((g_hcap.last_resp_flags & ODX_FLAG_IDEMPOTENT_HIT) != 0U);
        TEST_ASSERT_EQUAL_UINT32(i + 1U, g_hcap.last_resp_req_id);
    }
    TEST_ASSERT_EQUAL_UINT32(22U, g_ncap.exec_calls);
    TEST_ASSERT_EQUAL_UINT64(16ULL, g_node.stats.idempotent_hits);
    /* Oldest 6 requests (indices 0..5 -> req_id 1..6) were evicted -> re-executed */
    for (uint32_t i = 0U; i < 6U; ++i) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, cmd_frames[i], cmd_lens[i]));
        drain_pipe_pair(&g_node, &g_host);
        TEST_ASSERT_FALSE((g_hcap.last_resp_flags & ODX_FLAG_IDEMPOTENT_HIT) != 0U);
        TEST_ASSERT_EQUAL_UINT32(i + 1U, g_hcap.last_resp_req_id);
    }
    TEST_ASSERT_EQUAL_UINT32(28U, g_ncap.exec_calls);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_pipe_wraparound_req_id_sbo_timeouts_and_heartbeat);
    RUN_TEST(test_pipe_idempotency_ring_eviction);
    return UNITY_END();
}
