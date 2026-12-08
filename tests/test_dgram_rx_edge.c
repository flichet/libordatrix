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

static int32_t custom_send_dgram_fn(void *ctx, const uint8_t *data, uint16_t len) {
    (void)ctx;
    (void)data;
    return (g_custom_send_ret == 9999) ? (int32_t)(len - 1U) : g_custom_send_ret;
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

void test_edge_dgram_and_rx_branches(void) {
    uint8_t ubuf[ODX_DEFAULT_FRAME_SIZE];
    uint8_t sample[4] = {1U, 2U, 3U, 4U};
    odx_dgram_tx_t utx;
    odx_dgram_rx_t urx;
    odx_dgram_stream_t ustream;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_tx_init(NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_push_record(NULL, 1U, 1U, sample, 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_flush(NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_tx_poll(NULL, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_rx_init(NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_feed(NULL, sample, 4U, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_rx_poll(NULL, 1U));
    TEST_ASSERT_NULL(odx_dgram_rx_stats(NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_stream_init(NULL, NULL, NULL));
    odx_dgram_io_t bad_uio = {custom_send_dgram_fn, NULL, NULL};
    odx_dgram_tx_cfg_t u_tx_cfg = {&bad_uio, NULL, ubuf, 64U, 1U, 1U, 100U, 10U, 0U};
    odx_dgram_rx_cfg_t u_rx_cfg = {NULL, NULL, NULL, ODX_NODE_ID_ANY, 0U, NULL, 0U, 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_dgram_tx_init(&utx, &u_tx_cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_dgram_stream_init(&ustream, &u_tx_cfg, &u_rx_cfg));
    u_tx_cfg.tx_buf_cap = sizeof(ubuf);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_stream_init(&ustream, &u_tx_cfg, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_stream_init(&ustream, &u_tx_cfg, &u_rx_cfg));
    /* Short DGRAM write & negative send_dgram */
    g_custom_send_ret = 9999;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_push_record(&ustream.tx, 1U, 10U, sample, 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_dgram_flush(&ustream.tx));
    g_custom_send_ret = ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_dgram_tx_poll(&ustream.tx, 30U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_dgram_push_record(&ustream.tx, 2U, 30U, sample, 4U));
    static uint8_t big_frag[ODX_DEFAULT_MAX_PAYLOAD];
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_dgram_push_record(&ustream.tx, 2U, 31U, big_frag, sizeof(big_frag)));
    g_custom_send_ret = 0;
    /* RX clock step backwards + wrong frag chunk length + stale frag + unknown DGRAM type */
    uint8_t rx_reasm[2048];
    odx_dgram_rx_cfg_t rx_cfg2 = {&g_bus.dgram_io_b, NULL, NULL, ODX_NODE_ID_ANY, 0U, rx_reasm, sizeof(rx_reasm), 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_init(&urx, &rx_cfg2));
    uint8_t wire[ODX_DEFAULT_FRAME_SIZE];
    uint16_t wlen = 0U;
    uint8_t fpl[ODX_DGRAM_FRAG_HDR_SIZE + 10U];
    memset(fpl, 0, sizeof(fpl));
    odx_le_write_u32(&fpl[0], 1U);
    odx_le_write_u16(&fpl[4], 20U);
    odx_le_write_u16(&fpl[6], 0U);
    odx_le_write_u16(&fpl[8], 1U);
    odx_le_write_u16(&fpl[10], 10U);
    odx_hdr_t uh = {ODX_FRAME_MAGIC,      ODX_PROTO_VERSION, ODX_MSG_TELEMETRY_FRAG, 7U, 0U, 1U, 1U, 100U, 1U,
                    (uint16_t)sizeof(fpl)};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &uh, fpl, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_dgram_feed(&urx, wire, wlen, 100U));
    /* Set anchor via valid 1-part frag, then step clock backwards, then stale frag, then bad msg
     * type */
    odx_le_write_u16(&fpl[4], 10U);
    uh.seq_or_req_id = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &uh, fpl, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&urx, wire, wlen, 1000U));
    uh.seq_or_req_id = 3U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &uh, fpl, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&urx, wire, wlen, 100U)); /* diff > 0x80000000 */
    uh.seq_or_req_id = 4U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &uh, fpl, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_STALE, odx_dgram_feed(&urx, wire, wlen, 200U));

    /* Pending req overwritten while client_txn active + stalled TX drains when flush runs inside
     * send_frame */
    uint8_t mr[ODX_SESSION_MIN_RX_BUF];
    uint8_t mt[ODX_SESSION_MIN_TX_BUF];
    odx_session_t ms;
    odx_app_callbacks_t ec;
    memset(&ec, 0, sizeof(ec));
    odx_session_cfg_t mcfg = {&g_bus.pipe_io_a,
                              &g_bus.ctx_a,
                              &ec,
                              &g_ncap,
                              mr,
                              sizeof(mr),
                              mt,
                              sizeof(mt),
                              10U,
                              1U,
                              1U,
                              50U,
                              50U,
                              20U,
                              0U,
                              0U,
                              false,
                              NULL,
                              0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&ms, &mcfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec(&ms, 1U, NULL, 0U, 500U, on_txn_cb, &g_ncap, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_schema_req(&ms, 1U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&ms, 2U));

    g_bus.pipe_a_to_b.stalled = true;
    uint8_t half[228] = {0x59U, 0x00U, 0xE1U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_frame(&ms, ODX_MSG_SCHEMA_RESP, 0U, 10U, 1U, 1U, half, 228U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_frame(&ms, ODX_MSG_SCHEMA_RESP, 0U, 11U, 1U, 1U, half, 228U));
    g_bus.pipe_a_to_b.stalled = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_frame(&ms, ODX_MSG_SCHEMA_RESP, 0U, 12U, 1U, 1U, half, 228U));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_edge_dgram_and_rx_branches);
    return UNITY_END();
}
