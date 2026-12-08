/* SPDX-License-Identifier: Apache-2.0 */
#include <stdint.h>
#include <string.h>

#include "mock_io.h"
#include "unity.h"

#define BP_NODE_ID 1U
#define BP_HOST_ID 2U
#define BP_ID_STREAM 1U
#define BP_ID_BUF 10U
#define BP_ID_SINK 11U
#define BP_ID_CMD 20U

static odx_mock_bus_t g_bus;
static odx_link_t g_node;
static odx_link_t g_host;
static uint8_t g_n_dtx[ODX_MAX_FRAME_SIZE];
static uint8_t g_h_dtx[ODX_MAX_FRAME_SIZE];
static uint8_t g_n_prx[2U * ODX_MAX_FRAME_SIZE];
static uint8_t g_n_ptx[ODX_MAX_FRAME_SIZE];
static uint8_t g_h_prx[2U * ODX_MAX_FRAME_SIZE];
static uint8_t g_h_ptx[ODX_MAX_FRAME_SIZE];
static odx_link_entry_t g_n_ent[32];
static odx_link_entry_t g_h_ent[32];
static uint8_t g_rx_buf[4096];
static uint8_t g_tx_buf[4096];

typedef struct {
    uint32_t single_cnt;
    uint32_t relaunch_done_cnt;
    odx_cmd_result_t last_single;
    bool relaunch_fired;
    bool long_done;
    odx_cmd_result_t long_res;
    uint32_t abort_cnt;
    odx_status_t abort_reason;
    bool blob_rx_active_in_cb;
    uint32_t comm_err_cnt;
    bool cmd_hit;
} bp_state_t;

static bp_state_t g_bp;
static const uint8_t g_s4[4] = {1U, 2U, 3U, 4U};

static void bp_on_single_record(void *ctx, const odx_cmd_result_t *res) {
    (void)ctx;
    g_bp.single_cnt++;
    g_bp.last_single = *res;
    if ((uintptr_t)ctx == 0xB2U) { g_bp.relaunch_done_cnt++; }
}

static void bp_on_single_relaunch(void *ctx, const odx_cmd_result_t *res) {
    g_bp.single_cnt++;
    g_bp.last_single = *res;
    if (((uintptr_t)ctx == 0xA1U) && !g_bp.relaunch_fired) {
        g_bp.relaunch_fired = true;
        (void)odx_send_buf(&g_host, BP_ID_BUF, g_s4, sizeof(g_s4), ODX_QOS_BULK, bp_on_single_record,
                           (void *)(uintptr_t)0xB2U);
    }
}

static void bp_on_long(void *ctx, const odx_cmd_result_t *res) {
    (void)ctx;
    g_bp.long_done = true;
    g_bp.long_res = *res;
}

static odx_status_t bp_sink_chunk(void *ctx, uint16_t id, uint32_t off, const uint8_t *d, uint16_t len) {
    (void)ctx;
    (void)id;
    (void)off;
    (void)d;
    (void)len;
    return ODX_OK;
}

static odx_status_t bp_sink_commit(void *ctx, uint16_t id, uint32_t total, uint32_t crc) {
    (void)ctx;
    (void)id;
    (void)total;
    (void)crc;
    return ODX_OK;
}

static void bp_sink_abort(void *ctx, uint16_t id, odx_status_t reason) {
    (void)id;
    const odx_link_t *n = (const odx_link_t *)ctx;
    g_bp.abort_cnt++;
    g_bp.abort_reason = reason;
    if (n != NULL) { g_bp.blob_rx_active_in_cb = n->session.blob_rx.active; }
}

static odx_status_t bp_on_cmd(void *ctx, int64_t arg) {
    (void)ctx;
    (void)arg;
    g_bp.cmd_hit = true;
    return ODX_OK;
}

static void bp_on_comm_err(void *ctx, odx_status_t err, const odx_hdr_t *hdr) {
    (void)ctx;
    (void)err;
    (void)hdr;
    g_bp.comm_err_cnt++;
}

static void setup_bp_pair(uint32_t req_to_ms, uint32_t wd_ms, uint32_t hb_int_ms, uint32_t hb_to_ms, bool with_tick) {
    memset(&g_bp, 0, sizeof(g_bp));
    odx_mock_bus_init(&g_bus, false);
    if (!with_tick) {
        g_bus.transport_a.get_tick_ms = NULL;
        g_bus.transport_b.get_tick_ms = NULL;
        g_bus.pipe_io_a.get_tick_ms = NULL;
        g_bus.pipe_io_b.get_tick_ms = NULL;
        g_bus.dgram_io_a.get_tick_ms = NULL;
        g_bus.dgram_io_b.get_tick_ms = NULL;
    }

    static const odx_link_callbacks_t cbs = {NULL, NULL, NULL, NULL, NULL, NULL, bp_on_comm_err};

    odx_link_cfg_t nc;
    odx_link_cfg_init(&nc, BP_NODE_ID, 0x11110001U);
    nc.transport = &g_bus.transport_a;
    nc.transport_ctx = &g_bus.ctx_a;
    nc.dgram_tx_buf = g_n_dtx;
    nc.dgram_tx_buf_cap = sizeof(g_n_dtx);
    nc.pipe_rx_buf = g_n_prx;
    nc.pipe_rx_buf_cap = sizeof(g_n_prx);
    nc.pipe_tx_buf = g_n_ptx;
    nc.pipe_tx_buf_cap = sizeof(g_n_ptx);
    nc.entries = g_n_ent;
    nc.entries_cap = 32U;
    nc.callbacks = &cbs;
    nc.expected_node_id = BP_HOST_ID;
    nc.dgram_max_frame = 256U;
    nc.pipe_max_frame = 256U;
    nc.dgram_watchdog_timeout_ms = wd_ms;
    nc.pipe_req_timeout_ms = req_to_ms;
    nc.pipe_hb_interval_ms = hb_int_ms;
    nc.pipe_hb_timeout_ms = hb_to_ms;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_node, &nc));

    odx_link_cfg_t hc;
    odx_link_cfg_init(&hc, BP_HOST_ID, 0x22220001U);
    hc.transport = &g_bus.transport_b;
    hc.transport_ctx = &g_bus.ctx_b;
    hc.dgram_tx_buf = g_h_dtx;
    hc.dgram_tx_buf_cap = sizeof(g_h_dtx);
    hc.pipe_rx_buf = g_h_prx;
    hc.pipe_rx_buf_cap = sizeof(g_h_prx);
    hc.pipe_tx_buf = g_h_ptx;
    hc.pipe_tx_buf_cap = sizeof(g_h_ptx);
    hc.entries = g_h_ent;
    hc.entries_cap = 32U;
    hc.callbacks = &cbs;
    hc.expected_node_id = BP_NODE_ID;
    hc.dgram_max_frame = 256U;
    hc.pipe_max_frame = 256U;
    hc.dgram_watchdog_timeout_ms = wd_ms;
    hc.pipe_req_timeout_ms = req_to_ms;
    hc.pipe_hb_interval_ms = hb_int_ms;
    hc.pipe_hb_timeout_ms = hb_to_ms;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_host, &hc));
}

static void pump_bp(uint32_t steps, uint32_t dt_ms) {
    for (uint32_t i = 0U; i < steps; ++i) {
        odx_mock_bus_advance_ms(&g_bus, dt_ms);
        (void)odx_link_poll(&g_node, g_bus.now_ms);
        (void)odx_link_poll(&g_host, g_bus.now_ms);
    }
}

void setUp(void) {}
void tearDown(void) {}

void test_tx_backpressure_next_wait_and_drain(void) {
    setup_bp_pair(500U, 0U, 0U, 0U, false);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&g_node, BP_ID_CMD, "c", bp_on_cmd, NULL, ODX_RW));
    pump_bp(1U, 1U);

    /* Case A: complete stall (send_bytes == 0) */
    g_bus.pipe_b_to_a.stalled = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_send(&g_host, BP_ID_CMD, 1, false, 500U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&g_host, g_bus.now_ms));
    TEST_ASSERT_TRUE(g_host.session.tx_count > 0U);
    TEST_ASSERT_TRUE(g_host.session.tx_flush_stalled);
    TEST_ASSERT_EQUAL_UINT32(1U, odx_link_next_wait(&g_host, g_bus.now_ms));

    odx_mock_bus_advance_ms(&g_bus, 1U);
    g_bus.pipe_b_to_a.stalled = false;
    TEST_ASSERT_EQUAL_UINT32(0U, odx_link_next_wait(&g_host, g_bus.now_ms));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&g_host, g_bus.now_ms));
    TEST_ASSERT_EQUAL_UINT64(0ULL, g_host.session.tx_count);
    TEST_ASSERT_FALSE(g_host.session.tx_flush_stalled);
    pump_bp(2U, 1U);
    TEST_ASSERT_TRUE(g_bp.cmd_hit);

    /* Case B: partial write (accepted < chunk) via max_send_chunk */
    g_bp.cmd_hit = false;
    g_bus.pipe_b_to_a.max_send_chunk = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_send(&g_host, BP_ID_CMD, 2, false, 500U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&g_host, g_bus.now_ms));
    TEST_ASSERT_TRUE(g_host.session.tx_count > 0U);
    TEST_ASSERT_TRUE(g_host.session.tx_flush_stalled);
    TEST_ASSERT_EQUAL_UINT32(1U, odx_link_next_wait(&g_host, g_bus.now_ms));
    g_bus.pipe_b_to_a.max_send_chunk = 0U;
    odx_mock_bus_advance_ms(&g_bus, 1U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&g_host, g_bus.now_ms));
    TEST_ASSERT_EQUAL_UINT64(0ULL, g_host.session.tx_count);
    TEST_ASSERT_FALSE(g_host.session.tx_flush_stalled);
}

void test_loss_report_no_false_timeout(void) {
    setup_bp_pair(50U, 0U, 0U, 0U, false); /* get_tick_ms == NULL, req_timeout_ms = 50U */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&g_node, BP_ID_CMD, 200U, NULL, NULL));
    pump_bp(1U, 1U); /* last_poll_ms = 1U */

    g_node.dgram_rx.stats.packets_lost = 4U;
    odx_mock_bus_advance_ms(&g_bus, 5000U); /* large jump > req_timeout_ms */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&g_node, g_bus.now_ms));
    TEST_ASSERT_EQUAL_UINT64(4ULL, g_node.last_dgram_lost);
    TEST_ASSERT_EQUAL_UINT64(0ULL, g_node.session.stats.req_timeouts);
    TEST_ASSERT_FALSE(g_node.session.pending_req.active);
    TEST_ASSERT_EQUAL_UINT32(0U, g_bp.comm_err_cnt);
}

void test_circuit_tripped_latched_until_live_rx_or_reconnect(void) {
    /* 1. Dgram watchdog stays latched across polls until live dgram arrives */
    setup_bp_pair(200U, 50U, 0U, 0U, true);
    float f = 1.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_f32(&g_host, BP_ID_STREAM, "f", &f, 10U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_f32(&g_node, BP_ID_STREAM, "f", &f));
    pump_bp(2U, 1U);
    TEST_ASSERT_TRUE(g_node.dgram_rx.has_peer);
    TEST_ASSERT_FALSE(g_node.circuit_tripped);

    odx_mock_bus_advance_ms(&g_bus, 60U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_link_poll(&g_node, g_bus.now_ms));
    TEST_ASSERT_TRUE(g_node.circuit_tripped);
    for (int i = 0; i < 4; ++i) {
        odx_mock_bus_advance_ms(&g_bus, 5U);
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&g_node, g_bus.now_ms));
        TEST_ASSERT_TRUE(g_node.circuit_tripped);
    }
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_f32(&g_host, BP_ID_STREAM, 2.0F, g_bus.now_ms));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_flush(&g_host));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&g_node, g_bus.now_ms));
    TEST_ASSERT_FALSE(g_node.circuit_tripped);

    /* 2. Pipe heartbeat timeout stays latched until connect_async */
    setup_bp_pair(200U, 0U, 20U, 30U, true);
    pump_bp(1U, 1U);
    g_bus.pipe_a_to_b.stalled = true;
    odx_mock_bus_advance_ms(&g_bus, 25U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&g_node, g_bus.now_ms));
    odx_mock_bus_advance_ms(&g_bus, 35U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_link_poll(&g_node, g_bus.now_ms));
    TEST_ASSERT_TRUE(g_node.circuit_tripped);
    odx_mock_bus_advance_ms(&g_bus, 5U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&g_node, g_bus.now_ms));
    TEST_ASSERT_TRUE(g_node.circuit_tripped);
    g_bus.pipe_a_to_b.stalled = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&g_node, 200U, NULL, NULL));
    TEST_ASSERT_FALSE(g_node.circuit_tripped);

    /* 3. Peer reboot keeps circuit_tripped == true until hello_req_async / next live RX */
    {
        uint8_t hb[64];
        uint16_t hlen = 0U;
        for (uint32_t pass = 0U; pass < 2U; ++pass) {
            odx_hdr_t hh = {ODX_FRAME_MAGIC,
                            ODX_PROTO_VERSION,
                            ODX_MSG_HEARTBEAT,
                            BP_NODE_ID,
                            0U,
                            0x11110001U + pass,
                            pass + 1U,
                            1U,
                            0U,
                            0U};
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 256U, &hh, NULL, hb, 64U, &hlen, NULL));
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_host, hb, hlen));
        }
    }
    TEST_ASSERT_TRUE(g_host.circuit_tripped);
    odx_mock_bus_advance_ms(&g_bus, 5U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&g_host, g_bus.now_ms));
    TEST_ASSERT_TRUE(g_host.circuit_tripped);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_hello_req_async(&g_host, 200U, NULL, NULL));
    TEST_ASSERT_FALSE(g_host.circuit_tripped);
}

void test_reentrant_abort_and_interchunk_tx_xfer_timeout(void) {
    setup_bp_pair(60U, 0U, 0U, 0U, true);
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_buf_bind(&g_node, BP_ID_BUF, "b", g_rx_buf, sizeof(g_rx_buf), ODX_RW, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_bind_sink(&g_node, BP_ID_SINK, "sink", ODX_RW, bp_sink_chunk,
                                                       bp_sink_commit, bp_sink_abort, &g_node));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&g_node, BP_ID_CMD, "c", bp_on_cmd, NULL, ODX_RW));
    pump_bp(1U, 1U);

    /* Reentrant relaunch during abort_tx & timeout expiry does not kill relaunched slot */
    g_bus.pipe_a_to_b.stalled = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&g_host, BP_ID_BUF, g_s4, sizeof(g_s4), ODX_QOS_BULK,
                                                 bp_on_single_relaunch, (void *)(uintptr_t)0xA1U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&g_host, BP_ID_BUF, g_s4, sizeof(g_s4), ODX_QOS_BULK,
                                                 bp_on_single_relaunch, (void *)(uintptr_t)0xA2U));
    odx_link_on_disconnect(&g_host);
    TEST_ASSERT_EQUAL_UINT32(2U, g_bp.single_cnt);
    TEST_ASSERT_TRUE(g_bp.relaunch_fired);
    TEST_ASSERT_EQUAL_UINT32(0U, g_bp.relaunch_done_cnt);
    TEST_ASSERT_TRUE(g_host.pending_singles[0].active);

    g_bp.single_cnt = 0U;
    g_bp.relaunch_fired = false;
    odx_link_on_disconnect(&g_host);
    g_host.circuit_tripped = false;
    g_bp.single_cnt = 0U;
    g_bp.relaunch_done_cnt = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&g_host, BP_ID_BUF, g_s4, sizeof(g_s4), ODX_QOS_BULK,
                                                 bp_on_single_relaunch, (void *)(uintptr_t)0xA1U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&g_host, BP_ID_BUF, g_s4, sizeof(g_s4), ODX_QOS_BULK,
                                                 bp_on_single_relaunch, (void *)(uintptr_t)0xA2U));
    pump_bp(1U, 65U); /* only expired singles finish; relaunched 0xB2 stays active */
    TEST_ASSERT_EQUAL_UINT32(2U, g_bp.single_cnt);
    TEST_ASSERT_EQUAL_UINT32(0U, g_bp.relaunch_done_cnt);
    TEST_ASSERT_TRUE(g_host.pending_singles[0].active);

    /* Inter-chunk tx_xfer timeout while session txn busy between ACK and chunk */
    setup_bp_pair(60U, 0U, 0U, 0U, true);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_bind_sink(&g_node, BP_ID_SINK, "sink", ODX_RW, bp_sink_chunk,
                                                       bp_sink_commit, bp_sink_abort, &g_node));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&g_node, BP_ID_CMD, "c", bp_on_cmd, NULL, ODX_RW));
    pump_bp(1U, 1U);
    memset(g_tx_buf, 0x55, 1024U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&g_host, BP_ID_SINK, g_tx_buf, 1024U, ODX_QOS_BULK, bp_on_long, NULL));
    pump_bp(1U, 1U); /* BLOB_START ACK received -> !wait_start_ack; stop further ACKs */
    g_host.tx_xfer.wait_chunk_ack = false;
    g_bus.pipe_a_to_b.stalled = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_send(&g_host, BP_ID_CMD, 1, false, 300U, NULL, NULL));
    TEST_ASSERT_TRUE(odx_session_txn_busy(&g_host.session));
    uint32_t nw = odx_link_next_wait(&g_host, g_bus.now_ms);
    TEST_ASSERT_TRUE((nw > 0U) && (nw <= 60U));
    odx_mock_bus_advance_ms(&g_bus, 65U);
    (void)odx_link_poll(&g_host, g_bus.now_ms);
    TEST_ASSERT_TRUE(g_bp.long_done);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, g_bp.long_res.status);
    TEST_ASSERT_FALSE(g_host.tx_xfer.active);

    /* blob_rx is cleared BEFORE on_blob_abort runs */
    g_bus.pipe_a_to_b.stalled = false;
    TEST_ASSERT_TRUE(g_node.session.blob_rx.active);
    {
        uint8_t hb[64];
        uint16_t hlen = 0U;
        odx_hdr_t hh = {
            ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_HEARTBEAT, BP_HOST_ID, 0U, 0x22220002U, 999U, 1U, 0U, 0U};
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 256U, &hh, NULL, hb, 64U, &hlen, NULL));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_node, hb, hlen));
    }
    TEST_ASSERT_EQUAL_UINT32(1U, g_bp.abort_cnt);
    TEST_ASSERT_FALSE(g_bp.blob_rx_active_in_cb);
}

void test_reliable_batch_dispatch_and_enum_cbor_edge_malformed(void) {
    setup_bp_pair(200U, 0U, 0U, 0U, true);
    /* Feed dual-channel pipe TELEMETRY_BATCH for ODX_LINK_SCHEMA_LOG and malformed lengths */
    uint8_t pl[32] = {0};
    odx_le_write_u16(&pl[0], 7U);
    odx_le_write_u16(&pl[2], 1U);
    odx_le_write_u32(&pl[8], 55U);
    pl[12] = (uint8_t)ODX_LOG_INFO;
    pl[13] = 5U;
    const uint8_t hello_bytes[5] = {'h', 'e', 'l', 'l', 'o'};
    memcpy(&pl[14], hello_bytes, sizeof(hello_bytes));
    odx_hdr_t bh = {ODX_FRAME_MAGIC,
                    ODX_PROTO_VERSION,
                    ODX_MSG_TELEMETRY_BATCH,
                    BP_HOST_ID,
                    0U,
                    0x11110001U,
                    1U,
                    10U,
                    ODX_LINK_SCHEMA_LOG,
                    19U};
    uint8_t fr[256];
    uint16_t fl = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, 256U, &bh, pl, fr, sizeof(fr), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_node, fr, fl));

    /* Malformed batch: rec_size == 0 / rec_count == 0 */
    odx_le_write_u16(&pl[0], 0U);
    bh.seq_or_req_id = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, 256U, &bh, pl, fr, sizeof(fr), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_node, fr, fl));

    /* Malformed enum CBOR responses hitting remaining branches in odx_link_client.c */
    uint8_t cb[192];
    odx_cbor_enc_t e;
    for (int mode = 0; mode < 8; ++mode) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_enum_get_async(&g_host, 1U, 200U, NULL, NULL, NULL));
        odx_cbor_enc_init(&e, cb, sizeof(cb));
        (void)odx_cbor_enc_map(&e, (mode == 1 || mode == 4 || mode == 5 || mode == 6 || mode == 7) ? 2U : 1U);
        if (mode == 0) {
            char long_n[ODX_ENUM_NAME_MAX + 2U];
            memset(long_n, 'E', sizeof(long_n));
            long_n[sizeof(long_n) - 1U] = '\0';
            (void)odx_cbor_enc_cstr(&e, "name");
            (void)odx_cbor_enc_cstr(&e, long_n);
        } else if (mode == 1) {
            (void)odx_cbor_enc_cstr(&e, "name");
            (void)odx_cbor_enc_cstr(&e, "OK");
            (void)odx_cbor_enc_cstr(&e, "items");
            (void)odx_cbor_enc_array(&e, 2U);
            (void)odx_cbor_enc_int(&e, 0);
            (void)odx_cbor_enc_cstr(&e, "");
        } else if (mode == 2) {
            char long_in[ODX_LINK_REMOTE_NAME_MAX + 2U];
            memset(long_in, 'I', sizeof(long_in));
            long_in[sizeof(long_in) - 1U] = '\0';
            (void)odx_cbor_enc_cstr(&e, "items");
            (void)odx_cbor_enc_array(&e, 2U);
            (void)odx_cbor_enc_int(&e, 0);
            (void)odx_cbor_enc_cstr(&e, long_in);
        } else if (mode == 3) {
            (void)odx_cbor_enc_cstr(&e, "items");
            (void)odx_cbor_enc_array(&e, (size_t)ODX_ENUM_MAX_ITEMS * 2U + 2U);
        } else if (mode == 4) {
            (void)odx_cbor_enc_cstr(&e, "name");
            (void)odx_cbor_enc_text(&e, "A\0B", 3U);
            (void)odx_cbor_enc_cstr(&e, "extra");
            (void)odx_cbor_enc_bool(&e, false);
        } else if (mode == 5) {
            (void)odx_cbor_enc_cstr(&e, "items");
            (void)odx_cbor_enc_array(&e, 2U);
            (void)odx_cbor_enc_int(&e, 0);
            (void)odx_cbor_enc_cstr(&e, "A");
            (void)odx_cbor_enc_cstr(&e, "items");
            (void)odx_cbor_enc_array(&e, 2U);
            (void)odx_cbor_enc_int(&e, 0);
            (void)odx_cbor_enc_cstr(&e, "A");
        } else if (mode == 6) {
            (void)odx_cbor_enc_cstr(&e, "items");
            (void)odx_cbor_enc_array(&e, 2U);
            (void)odx_cbor_enc_int(&e, 0);
            (void)odx_cbor_enc_text(&e, "B\0C", 3U);
            (void)odx_cbor_enc_cstr(&e, "other");
            (void)odx_cbor_enc_uint(&e, 1U);
        } else {
            (void)odx_cbor_enc_cstr(&e, "items");
            (void)odx_cbor_enc_array(&e, 2U);
            (void)odx_cbor_enc_bool(&e, true);
            (void)odx_cbor_enc_cstr(&e, "D");
            (void)odx_cbor_enc_cstr(&e, "name");
            (void)odx_cbor_enc_cstr(&e, "N");
        }
        odx_hdr_t eh = {ODX_FRAME_MAGIC,
                        ODX_PROTO_VERSION,
                        ODX_MSG_SCHEMA_RESP,
                        BP_NODE_ID,
                        ODX_FLAG_IS_RESPONSE,
                        1U,
                        g_host.session.pending_req.req_id,
                        10U,
                        (uint16_t)(ODX_LINK_SYS_ENUM_BASE | 1U),
                        (uint16_t)odx_cbor_enc_size(&e)};
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 256U, &eh, cb, fr, sizeof(fr), &fl, NULL));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_host, fr, fl));
    }
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_tx_backpressure_next_wait_and_drain);
    RUN_TEST(test_loss_report_no_false_timeout);
    RUN_TEST(test_circuit_tripped_latched_until_live_rx_or_reconnect);
    RUN_TEST(test_reentrant_abort_and_interchunk_tx_xfer_timeout);
    RUN_TEST(test_reliable_batch_dispatch_and_enum_cbor_edge_malformed);
    return UNITY_END();
}
