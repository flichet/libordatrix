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

static uint8_t g_min_node_rx[ODX_SESSION_MIN_RX_BUF];

static uint8_t g_min_node_tx[ODX_SESSION_MIN_TX_BUF];

static uint8_t g_min_host_rx[ODX_SESSION_MIN_RX_BUF];

static uint8_t g_min_host_tx[ODX_SESSION_MIN_TX_BUF];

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

static void fill_valid_cbor_bstr(uint8_t *buf, uint16_t total_len, uint8_t seed) {
    uint16_t body = (uint16_t)(total_len - 3U);
    buf[0] = 0x59U; /* CBOR major 2 (bstr), 16-bit length */
    buf[1] = (uint8_t)(body >> 8U);
    buf[2] = (uint8_t)(body & 0xFFU);
    for (uint16_t i = 0U; i < body; ++i) {
        buf[3U + i] = (uint8_t)((seed + i) & 0xFFU);
    }
}

void setUp(void) {
    odx_mock_bus_init(&g_bus, false);
    memset(&g_ncap, 0, sizeof(g_ncap));
    memset(&g_hcap, 0, sizeof(g_hcap));
    memset(&g_node, 0, sizeof(g_node));
    memset(&g_host, 0, sizeof(g_host));
}

void tearDown(void) {}

void test_pipe_min_ring_buffer_wraparound_and_tx_busy(void) {
    odx_app_callbacks_t n_cbs;
    memset(&n_cbs, 0, sizeof(n_cbs));
    n_cbs.on_response = on_resp_cap;
    odx_app_callbacks_t h_cbs;
    memset(&h_cbs, 0, sizeof(h_cbs));
    h_cbs.on_schema_resp = on_resp_cap;
    h_cbs.on_response = on_resp_cap;
    odx_session_cfg_t n_cfg = {&g_bus.pipe_io_a,
                               &g_bus.ctx_a,
                               &n_cbs,
                               &g_ncap,
                               g_min_node_rx,
                               sizeof(g_min_node_rx),
                               g_min_node_tx,
                               sizeof(g_min_node_tx),
                               10U,
                               0x55660001U,
                               1U,
                               0U,
                               0U,
                               0U,
                               0U,
                               0U,
                               false,
                               NULL,
                               0U};
    odx_session_cfg_t h_cfg = {&g_bus.pipe_io_b,
                               &g_bus.ctx_b,
                               &h_cbs,
                               &g_hcap,
                               g_min_host_rx,
                               sizeof(g_min_host_rx),
                               g_min_host_tx,
                               sizeof(g_min_host_tx),
                               1U,
                               0x55660002U,
                               10U,
                               0U,
                               0U,
                               0U,
                               0U,
                               0U,
                               false,
                               NULL,
                               0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_node, &n_cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_host, &h_cfg));
    /* Exact 512-byte TX ring saturation using two 256-byte frames while stalled */
    uint8_t half_payload[228]; /* 24 + 228 + 4 = 256 bytes */
    fill_valid_cbor_bstr(half_payload, (uint16_t)sizeof(half_payload), 0x3CU);
    g_bus.pipe_a_to_b.stalled = true;
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_session_send_frame(&g_node, ODX_MSG_SCHEMA_RESP, ODX_FLAG_NONE, 1U, 10U, 1U, half_payload, 228U));
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_session_send_frame(&g_node, ODX_MSG_SCHEMA_RESP, ODX_FLAG_NONE, 2U, 10U, 2U, half_payload, 228U));
    TEST_ASSERT_EQUAL_UINT64(ODX_SESSION_MIN_TX_BUF, g_node.tx_count);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY,
                            odx_session_send_frame(&g_node, ODX_MSG_SCHEMA_RESP, ODX_FLAG_NONE, 3U, 10U, 3U, NULL, 0U));
    /* Partially drain with max_send_chunk = 257 so tx_off rests inside (0, 512) */
    g_bus.pipe_a_to_b.stalled = false;
    g_bus.pipe_a_to_b.max_send_chunk = 257U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&g_node, 11U));
    TEST_ASSERT_EQUAL_UINT64(257U, g_node.tx_off);
    while (g_node.tx_count > 0U) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&g_node, 12U));
    }
    uint8_t drain_buf[4096];
    size_t init_bytes = odx_mock_pipe_pop(&g_bus.pipe_a_to_b, drain_buf, sizeof(drain_buf));
    TEST_ASSERT_EQUAL_UINT64(ODX_SESSION_MIN_TX_BUF, init_bytes);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_host, drain_buf, init_bytes));
    /* Advance and flush 400 B frame, verifying window resets cleanly to offset 0 */
    uint8_t off_payload[372];
    fill_valid_cbor_bstr(off_payload, (uint16_t)sizeof(off_payload), 0x55U);
    g_bus.pipe_a_to_b.max_send_chunk = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_frame(&g_node, ODX_MSG_SCHEMA_RESP, ODX_FLAG_IS_RESPONSE, 4U, 13U,
                                                           4U, off_payload, 372U));
    size_t off_bytes = odx_mock_pipe_pop(&g_bus.pipe_a_to_b, drain_buf, sizeof(drain_buf));
    TEST_ASSERT_EQUAL_UINT64(400U, off_bytes);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_host, drain_buf, off_bytes));
    TEST_ASSERT_EQUAL_UINT64(0U, g_node.tx_count);
    TEST_ASSERT_EQUAL_UINT64(0U, g_node.tx_off);
    TEST_ASSERT_EQUAL_UINT64(0U, g_host.rx_count);
    TEST_ASSERT_EQUAL_UINT64(0U, g_host.rx_off);
    /* Send 5 full 512-byte max-MTU frames wrapping both node TX (512 B) and host RX (1024 B) */
    uint8_t big[ODX_DEFAULT_MAX_PAYLOAD];
    for (uint32_t round = 0U; round < 5U; ++round) {
        fill_valid_cbor_bstr(big, ODX_DEFAULT_MAX_PAYLOAD, (uint8_t)(round * 31U));
        g_bus.pipe_a_to_b.max_send_chunk = 113U;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_frame(&g_node, ODX_MSG_SCHEMA_RESP, ODX_FLAG_IS_RESPONSE,
                                                               10U + round, 20U + round, (uint16_t)(round + 1U), big,
                                                               ODX_DEFAULT_MAX_PAYLOAD));
        uint8_t wire[512];
        while (g_node.tx_count > 0U || g_bus.pipe_a_to_b.count > 0U) {
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&g_node, 30U + round));
            size_t got = odx_mock_pipe_pop(&g_bus.pipe_a_to_b, wire, sizeof(wire));
            if (got > 0U) { TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_host, wire, got)); }
        }
        TEST_ASSERT_EQUAL_UINT16(ODX_DEFAULT_MAX_PAYLOAD, g_hcap.last_resp_len);
        TEST_ASSERT_EQUAL_MEMORY(big, g_hcap.last_resp_payload, ODX_DEFAULT_MAX_PAYLOAD);
    }
    /* Coalesced 3x512 (= 1536 > 1024 min RX ring) feed across already wrapped rx_head */
    uint8_t bulk[3U * ODX_DEFAULT_FRAME_SIZE];
    for (uint32_t k = 0U; k < 3U; ++k) {
        fill_valid_cbor_bstr(big, ODX_DEFAULT_MAX_PAYLOAD, (uint8_t)(0xA0U + k));
        odx_hdr_t hdr;
        memset(&hdr, 0, sizeof(hdr));
        hdr.magic = ODX_FRAME_MAGIC;
        hdr.proto_ver = ODX_PROTO_VERSION;
        hdr.msg_type = ODX_MSG_SCHEMA_RESP;
        hdr.node_id = 10U;
        hdr.flags = ODX_FLAG_IS_RESPONSE;
        hdr.boot_id = 0x55660001U;
        hdr.seq_or_req_id = 100U + k;
        hdr.tick_ms = 200U + k;
        hdr.schema_or_cmd = (uint16_t)(50U + k);
        hdr.payload_len = ODX_DEFAULT_MAX_PAYLOAD;
        uint16_t out_len = 0U;
        TEST_ASSERT_EQUAL_INT32(ODX_OK,
                                odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &hdr, big, &bulk[k * ODX_DEFAULT_FRAME_SIZE],
                                                 ODX_DEFAULT_FRAME_SIZE, &out_len, NULL));
        TEST_ASSERT_EQUAL_UINT16(ODX_DEFAULT_FRAME_SIZE, out_len);
    }
    uint32_t before = g_hcap.resp_calls;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_host, bulk, sizeof(bulk)));
    TEST_ASSERT_EQUAL_UINT32(before + 3U, g_hcap.resp_calls);
    TEST_ASSERT_EQUAL_MEMORY(big, g_hcap.last_resp_payload, ODX_DEFAULT_MAX_PAYLOAD);
}

void test_pipe_min_ring_wrap_resync_and_tiny_chunks(void) {
    init_standard_pair(1000U, 1000U, 0U, 0U);
    odx_session_cfg_t n_cfg = g_node.cfg;
    n_cfg.rx_buf = g_min_node_rx;
    n_cfg.rx_buf_cap = ODX_SESSION_MIN_RX_BUF;
    n_cfg.tx_buf = g_min_node_tx;
    n_cfg.tx_buf_cap = ODX_SESSION_MIN_TX_BUF;
    n_cfg.expected_node_id = ODX_NODE_ID_ANY;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_node, &n_cfg));
    odx_session_cfg_t h_cfg = g_host.cfg;
    h_cfg.rx_buf = g_min_host_rx;
    h_cfg.rx_buf_cap = ODX_SESSION_MIN_RX_BUF;
    h_cfg.tx_buf = g_min_host_tx;
    h_cfg.tx_buf_cap = ODX_SESSION_MIN_TX_BUF;
    h_cfg.expected_node_id = ODX_NODE_ID_ANY;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_host, &h_cfg));

    /* Advance g_node RX ring head to 1004 (20 B before 1024 -> 0 seam). */
    uint8_t pl[ODX_DEFAULT_MAX_PAYLOAD];
    fill_valid_cbor_bstr(pl, 484U, 0x11U);
    uint8_t fbuf[ODX_DEFAULT_FRAME_SIZE];
    uint16_t flen = 0U;
    odx_hdr_t h = {ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_CMD_EXEC, 1U, 0U, 0xBBBB0001U, 1U, 10U, 1U, 484U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, pl, fbuf, sizeof(fbuf), &flen, NULL));
    TEST_ASSERT_EQUAL_UINT16(512U, flen);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, fbuf, flen));

    fill_valid_cbor_bstr(pl, 464U, 0x22U);
    h.seq_or_req_id = 2U;
    h.payload_len = 464U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, pl, fbuf, sizeof(fbuf), &flen, NULL));
    TEST_ASSERT_EQUAL_UINT16(492U, flen);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, fbuf, flen));
    TEST_ASSERT_EQUAL_UINT64(0ULL, g_node.rx_off);
    TEST_ASSERT_EQUAL_UINT64(0ULL, g_node.rx_count);
    TEST_ASSERT_EQUAL_UINT64(2U, g_ncap.exec_calls);

    /* Feed corrupted bytes with false 'O''X', bad header, and bad CRC,
     * followed immediately by a valid CMD_EXEC frame. */
    uint8_t stream[128];
    memset(stream, 0xAAU, sizeof(stream));
    stream[4] = 0x4FU;
    stream[5] = 0x58U;
    stream[6] = 0x99U; /* bad proto_ver */
    odx_hdr_t fake_h = {ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_CMD_EXEC, 1U, 0U, 0xBBBB0001U, 3U, 12U, 9U, 8U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_hdr_encode(&stream[10], &fake_h));
    h.seq_or_req_id = 4U;
    h.schema_or_cmd = 0x0044U;
    h.payload_len = 0U;
    uint16_t valid_len = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, NULL, &stream[48], 64U, &valid_len, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, stream, 48U + valid_len));

    TEST_ASSERT_TRUE(g_node.stats.resync_bytes >= 48U);
    TEST_ASSERT_TRUE(g_node.stats.frames_bad_header > 0ULL);
    TEST_ASSERT_TRUE(g_node.stats.frames_bad_crc > 0ULL);
    TEST_ASSERT_EQUAL_UINT32(3U, g_ncap.exec_calls);
    TEST_ASSERT_EQUAL_UINT16(0x0044U, g_ncap.last_cmd_id);

    /* Flush 502 B frame on g_host, then drain 1..7 B chunks. */
    uint8_t dummy_rx[4096];
    (void)odx_mock_pipe_pop(&g_bus.pipe_a_to_b, dummy_rx, sizeof(dummy_rx));
    fill_valid_cbor_bstr(pl, 474U, 0x33U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_exec(&g_host, 0x10U, pl, 474U, NULL));
    TEST_ASSERT_EQUAL_UINT64(0ULL, g_host.tx_off);
    TEST_ASSERT_EQUAL_UINT64(0ULL, g_host.tx_count);
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_session_feed(&g_node, dummy_rx, odx_mock_pipe_pop(&g_bus.pipe_b_to_a, dummy_rx, sizeof(dummy_rx))));

    for (uint16_t chunk = 1U; chunk <= 7U; ++chunk) {
        g_bus.pipe_b_to_a.max_send_chunk = chunk;
        uint8_t tiny[3] = {0x42U, (uint8_t)chunk, (uint8_t)(chunk + 10U)};
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_exec(&g_host, (uint16_t)(0x20U + chunk), tiny, 3U, NULL));
        while (g_host.tx_count > 0U) {
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&g_host, g_bus.now_ms++));
        }
        size_t got = odx_mock_pipe_pop(&g_bus.pipe_b_to_a, dummy_rx, sizeof(dummy_rx));
        TEST_ASSERT_EQUAL_UINT64(ODX_ENVELOPE_OVERHEAD + 3U, got);
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, dummy_rx, got));
        TEST_ASSERT_EQUAL_UINT16((uint16_t)(0x20U + chunk), g_ncap.last_cmd_id);
        (void)odx_mock_pipe_pop(&g_bus.pipe_a_to_b, dummy_rx, sizeof(dummy_rx));
    }
    TEST_ASSERT_EQUAL_UINT32(11U, g_ncap.exec_calls);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_pipe_min_ring_buffer_wraparound_and_tx_busy);
    RUN_TEST(test_pipe_min_ring_wrap_resync_and_tiny_chunks);
    return UNITY_END();
}
