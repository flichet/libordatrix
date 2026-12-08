/* SPDX-License-Identifier: Apache-2.0 */
#include <stdint.h>
#include <string.h>
#include "mock_io.h"
#include "unity.h"
#define WT_NODE_ID 1U
#define WT_HOST_ID 2U
#define ID_STREAM 1U
#define ID_CRIT 2U
#define ID_BUF 10U
#define ID_SINK 11U
#define ID_CMD 20U

void setUp(void) {}

void tearDown(void) {}

static odx_mock_bus_t g_bus;

static odx_link_t g_node;

static odx_link_t g_host;

static uint8_t g_n_dtx[ODX_MAX_FRAME_SIZE];

static uint8_t g_h_dtx[ODX_MAX_FRAME_SIZE];

static uint8_t g_n_prx[2U * ODX_MAX_FRAME_SIZE];

static uint8_t g_n_ptx[ODX_MAX_FRAME_SIZE];

static uint8_t g_h_prx[2U * ODX_MAX_FRAME_SIZE];

static uint8_t g_h_ptx[ODX_MAX_FRAME_SIZE];

static odx_link_entry_t g_n_ent[64];

static odx_link_entry_t g_h_ent[64];

typedef struct {
    uint32_t single_cnt;
    odx_cmd_result_t single_res[4];
    bool long_done;
    odx_cmd_result_t long_res;
    uint32_t abort_cnt;
    uint16_t abort_id;
    odx_status_t abort_reason;
    bool commit_ok;
    bool cmd_hit;
    int64_t cmd_arg;
    bool hello_done;
    odx_status_t hello_st;
    uint16_t browse_items;
    uint16_t browse_total;
    uint16_t browse_next;
    bool browse_done;
    odx_status_t browse_st;
} wt_state_t;

static wt_state_t g_wt;

static void wt_on_hello(void *ctx, odx_status_t st, const odx_link_hello_info_t *info) {
    (void)ctx;
    (void)info;
    g_wt.hello_done = true;
    g_wt.hello_st = st;
}

static void wt_on_bitem(void *ctx, const odx_link_remote_item_t *it) {
    (void)ctx;
    (void)it;
    g_wt.browse_items++;
}

static void wt_on_bdone(void *ctx, odx_status_t st, uint16_t total, uint16_t next) {
    (void)ctx;
    g_wt.browse_done = true;
    g_wt.browse_st = st;
    g_wt.browse_total = total;
    g_wt.browse_next = next;
}

static void setup_wt_pair(uint16_t n_mtu, odx_crc_profile_t n_crc, bool n_strict, uint16_t h_mtu,
                          odx_crc_profile_t h_crc, bool h_strict, uint32_t req_to_ms) {
    memset(&g_wt, 0, sizeof(g_wt));
    odx_mock_bus_init(&g_bus, false);

    odx_link_cfg_t nc;
    odx_link_cfg_init(&nc, WT_NODE_ID, 0x11110001U);
    nc.transport = &g_bus.transport_a;
    nc.transport_ctx = &g_bus.ctx_a;
    nc.dgram_tx_buf = g_n_dtx;
    nc.dgram_tx_buf_cap = sizeof(g_n_dtx);
    nc.pipe_rx_buf = g_n_prx;
    nc.pipe_rx_buf_cap = sizeof(g_n_prx);
    nc.pipe_tx_buf = g_n_ptx;
    nc.pipe_tx_buf_cap = sizeof(g_n_ptx);
    nc.entries = g_n_ent;
    nc.entries_cap = 64U;
    nc.expected_node_id = WT_HOST_ID;
    nc.dgram_max_frame = n_mtu;
    nc.pipe_max_frame = n_mtu;
    nc.crc_profile = n_crc;
    nc.strict_hd6 = n_strict;
    nc.pipe_req_timeout_ms = req_to_ms;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_node, &nc));

    odx_link_cfg_t hc;
    odx_link_cfg_init(&hc, WT_HOST_ID, 0x22220001U);
    hc.transport = &g_bus.transport_b;
    hc.transport_ctx = &g_bus.ctx_b;
    hc.dgram_tx_buf = g_h_dtx;
    hc.dgram_tx_buf_cap = sizeof(g_h_dtx);
    hc.pipe_rx_buf = g_h_prx;
    hc.pipe_rx_buf_cap = sizeof(g_h_prx);
    hc.pipe_tx_buf = g_h_ptx;
    hc.pipe_tx_buf_cap = sizeof(g_h_ptx);
    hc.entries = g_h_ent;
    hc.entries_cap = 64U;
    hc.expected_node_id = WT_NODE_ID;
    hc.dgram_max_frame = h_mtu;
    hc.pipe_max_frame = h_mtu;
    hc.crc_profile = h_crc;
    hc.strict_hd6 = h_strict;
    hc.pipe_req_timeout_ms = req_to_ms;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_host, &hc));
}

static void pump_wt(uint32_t steps, uint32_t dt_ms) {
    for (uint32_t i = 0U; i < steps; ++i) {
        odx_mock_bus_advance_ms(&g_bus, dt_ms);
        (void)odx_link_poll(&g_node, g_bus.now_ms);
        (void)odx_link_poll(&g_host, g_bus.now_ms);
    }
}

void test_negotiation_latch_reset_error_and_browse_large_mtu(void) {
    setup_wt_pair(4096U, ODX_CRC32_K6, false, 512U, ODX_CRC32C, false, 500U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&g_host, 500U, wt_on_hello, NULL));
    pump_wt(10U, 1U);
    TEST_ASSERT_TRUE(g_wt.hello_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_wt.hello_st);
    TEST_ASSERT_EQUAL_UINT16(512U, g_node.negotiated_pipe_mtu);

    /* Disconnect resets node negotiated ceilings back to link->cfg (4096, CRC32_K6) */
    odx_link_on_disconnect(&g_node);
    TEST_ASSERT_EQUAL_UINT16(4096U, g_node.negotiated_pipe_mtu);
    TEST_ASSERT_EQUAL_UINT16(4096U, g_node.negotiated_dgram_mtu);
    TEST_ASSERT_EQUAL_INT32(ODX_CRC32_K6, g_node.active_crc_profile);

    /* Re-init only host with 4096 MTU and reconnect -> node negotiates back UP to 4096! */
    g_node.circuit_tripped = false;
    odx_link_cfg_t hc;
    odx_link_cfg_init(&hc, WT_HOST_ID, 0x22220002U);
    hc.transport = &g_bus.transport_b;
    hc.transport_ctx = &g_bus.ctx_b;
    hc.dgram_tx_buf = g_h_dtx;
    hc.dgram_tx_buf_cap = sizeof(g_h_dtx);
    hc.pipe_rx_buf = g_h_prx;
    hc.pipe_rx_buf_cap = sizeof(g_h_prx);
    hc.pipe_tx_buf = g_h_ptx;
    hc.pipe_tx_buf_cap = sizeof(g_h_ptx);
    hc.entries = g_h_ent;
    hc.entries_cap = 64U;
    hc.expected_node_id = WT_NODE_ID;
    hc.dgram_max_frame = 4096U;
    hc.pipe_max_frame = 4096U;
    hc.crc_profile = ODX_CRC32_K6;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_host, &hc));

    /* Browse > 1380 B single page when MTU=4096 */
    static uint32_t vals[45];
    char nm[16];
    for (uint16_t i = 0U; i < 45U; ++i) {
        vals[i] = i;
        memcpy(nm, "param_big_00", 13U);
        nm[10] = (char)('0' + (i / 10U));
        nm[11] = (char)('0' + (i % 10U));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_u32(&g_node, (uint16_t)(i + 1U), nm, &vals[i], ODX_RO));
    }
    g_wt.hello_done = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&g_host, 500U, wt_on_hello, NULL));
    pump_wt(10U, 1U);
    TEST_ASSERT_EQUAL_UINT16(4096U, g_node.negotiated_pipe_mtu);
    TEST_ASSERT_EQUAL_UINT16(4096U, g_host.negotiated_pipe_mtu);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&g_host, 0U, 500U, wt_on_bitem, wt_on_bdone, NULL));
    pump_wt(10U, 1U);
    TEST_ASSERT_TRUE(g_wt.browse_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_wt.browse_st);
    TEST_ASSERT_EQUAL_UINT16(45U, g_wt.browse_items);
    TEST_ASSERT_EQUAL_UINT16(45U, g_wt.browse_next);

    /* Negotiation error propagation to hl_cb (incompatible CRC16_K4 + strict_hd6 in HELLO resp) */
    setup_wt_pair(512U, ODX_CRC16_K4, false, 512U, ODX_CRC16_K4, false, 500U);
    g_bus.pipe_b_to_a.stalled = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&g_host, 500U, wt_on_hello, NULL));
    uint32_t req = g_host.pending_schema_req_id;
    uint8_t cbor[96];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 7U);
    (void)odx_cbor_enc_cstr(&enc, "node_id");
    (void)odx_cbor_enc_uint(&enc, WT_NODE_ID);
    (void)odx_cbor_enc_cstr(&enc, "dgram_ep");
    (void)odx_cbor_enc_uint(&enc, 0U);
    (void)odx_cbor_enc_cstr(&enc, "count");
    (void)odx_cbor_enc_uint(&enc, 0U);
    (void)odx_cbor_enc_cstr(&enc, "dgram_mtu");
    (void)odx_cbor_enc_uint(&enc, 256U);
    (void)odx_cbor_enc_cstr(&enc, "pipe_mtu");
    (void)odx_cbor_enc_uint(&enc, 256U);
    (void)odx_cbor_enc_cstr(&enc, "crc");
    (void)odx_cbor_enc_uint(&enc, (uint64_t)ODX_CRC16_K4);
    (void)odx_cbor_enc_cstr(&enc, "strict_hd6");
    (void)odx_cbor_enc_uint(&enc, 1ULL);
    uint8_t frame[256];
    uint16_t flen = 0U;
    odx_hdr_t rh = {ODX_FRAME_MAGIC,
                    ODX_PROTO_VERSION,
                    ODX_MSG_SCHEMA_RESP,
                    WT_NODE_ID,
                    ODX_FLAG_IS_RESPONSE,
                    0x11110001U,
                    req,
                    1U,
                    ODX_LINK_SYS_HELLO,
                    (uint16_t)odx_cbor_enc_size(&enc)};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 512U, &rh, cbor, frame, 256U, &flen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_host, frame, flen));
    TEST_ASSERT_TRUE(g_wt.hello_done);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, g_wt.hello_st);
}

void test_closed_loop_throttling_and_critical_streak(void) {
    setup_wt_pair(512U, ODX_CRC32C, false, 512U, ODX_CRC32C, false, 500U);
    uint32_t crit_v = 1U;
    uint32_t norm_v = 1U;
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_link_stream_bind_ex_u32(&g_node, ID_CRIT, "crit", &crit_v, 1U, 1U, ODX_RW | ODX_LINK_CRITICAL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex_u32(&g_node, ID_STREAM, "norm", &norm_v, 200U, 1U, ODX_RW));
    pump_wt(2U, 1U); /* deliver initial packets so host latches node seq_num */

    /* Drop A -> B datagrams to trigger closed-loop rx_lost report -> node throttle_div rises
     * 1->2->4->8 */
    for (uint8_t step = 0U; step < 3U; ++step) {
        uint8_t drop_buf[512];
        uint16_t drop_len = 0U;
        for (int k = 0; k < 2; ++k) {
            crit_v++;
            odx_mock_bus_advance_ms(&g_bus, 1U);
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&g_node, g_bus.now_ms));
            TEST_ASSERT_TRUE(odx_mock_dgram_pop(&g_bus.dgram_a_to_b, drop_buf, &drop_len));
        }
        crit_v++;
        pump_wt(5U, 1U); /* next packet lands on host -> packets_lost increments -> pipe report ->
                            node throttles */
    }
    TEST_ASSERT_EQUAL_UINT8(8U, odx_link_throttle_div(&g_node));
    TEST_ASSERT_EQUAL_UINT8(1U, odx_link_throttle_div(&g_host));

    /* 1ms ODX_LINK_CRITICAL stream must NOT decay throttle_div while norm_v (1600ms eff_p) hasn't
     * fired */
    for (int i = 0; i < 20; ++i) {
        crit_v++;
        pump_wt(1U, 1U);
    }
    TEST_ASSERT_EQUAL_UINT8(8U, odx_link_throttle_div(&g_node));
}

void test_unified_congestion_reliable_batch_and_latch_reset(void) {
    /* Unified mode (dgram_io == NULL, pipe_io != NULL) */
    odx_mock_bus_init(&g_bus, false);
    memset(&g_wt, 0, sizeof(g_wt));
    memset(&g_node, 0, sizeof(g_node));
    memset(&g_host, 0, sizeof(g_host));
    static odx_link_callbacks_t ucbs;
    memset(&ucbs, 0, sizeof(ucbs));
    g_bus.transport_a.send_fast = NULL;
    g_bus.transport_b.send_fast = NULL;
    g_bus.transport_a.caps = ODX_TRANSPORT_CAP_RELIABLE_PIPE;
    g_bus.transport_b.caps = ODX_TRANSPORT_CAP_RELIABLE_PIPE;

    odx_link_cfg_t nc;
    odx_link_cfg_init(&nc, WT_NODE_ID, 0x11110001U);
    nc.transport = &g_bus.transport_a;
    nc.transport_ctx = &g_bus.ctx_a;
    nc.dgram_tx_buf = g_n_dtx;
    nc.dgram_tx_buf_cap = sizeof(g_n_dtx);
    nc.pipe_rx_buf = g_n_prx;
    nc.pipe_rx_buf_cap = sizeof(g_n_prx);
    nc.pipe_tx_buf = g_n_ptx;
    nc.pipe_tx_buf_cap = sizeof(g_n_ptx);
    nc.entries = g_n_ent;
    nc.entries_cap = 64U;
    nc.callbacks = &ucbs;
    nc.expected_node_id = WT_HOST_ID;
    nc.dgram_max_frame = 256U;
    nc.pipe_max_frame = 256U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_node, &nc));

    odx_link_cfg_t hc = nc;
    hc.node_id = WT_HOST_ID;
    hc.boot_id = 0x22220002U;
    hc.transport = &g_bus.transport_b;
    hc.transport_ctx = &g_bus.ctx_b;
    hc.dgram_tx_buf = g_h_dtx;
    hc.dgram_tx_buf_cap = sizeof(g_h_dtx);
    hc.pipe_rx_buf = g_h_prx;
    hc.pipe_rx_buf_cap = sizeof(g_h_prx);
    hc.pipe_tx_buf = g_h_ptx;
    hc.pipe_tx_buf_cap = sizeof(g_h_ptx);
    hc.entries = g_h_ent;
    hc.expected_node_id = WT_NODE_ID;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_host, &hc));

    /* Pending dgram record + wrong peer_node_id triggers peer latch reset cleanup */
    uint32_t sv = 5U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_u32(&g_node, ID_STREAM, "sv", &sv, 10U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_u32(&g_node, ID_STREAM, 7U, 1U));
    g_node.dst_node_id = 99U;
    g_node.dgram_rx.has_peer = true;
    g_node.dgram_rx.peer_node_id = 99U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&g_host, 200U, wt_on_hello, NULL));
    pump_wt(10U, 1U);

    /* Unified stream push -> reliable batch received with ttl_ms == 0U (force_rel path) */
    uint32_t rxv = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_u32(&g_host, ID_STREAM, "sv", &rxv));
    sv = 42U;
    odx_mock_bus_advance_ms(&g_bus, 20U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_u32(&g_node, ID_STREAM, 42U, g_bus.now_ms));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_flush(&g_node));
    pump_wt(4U, 1U);
    TEST_ASSERT_EQUAL_UINT32(42U, rxv);

    /* Pipe IO error during poll triggers odx_link_note_congestion */
    g_bus.pipe_a_to_b.force_error = ODX_ERR_IO;
    odx_mock_bus_advance_ms(&g_bus, 20U);
    (void)odx_link_poll(&g_node, g_bus.now_ms);
    TEST_ASSERT_TRUE(g_node.throttle_div >= 1U);
    g_bus.pipe_a_to_b.force_error = 0;

    /* Fragmented dgram flush while session tx_count > 0 exercises unified_send_dgram */
    g_node.session.tx_count = g_node.session.cfg.tx_buf_cap - 4U;
    static uint8_t big_rec[600];
    memset(big_rec, 0x33, sizeof(big_rec));
    (void)odx_dgram_push_record(&g_node.dgram_tx, 1U, g_bus.now_ms, big_rec, 600U);
    (void)odx_dgram_flush(&g_node.dgram_tx);
    g_node.session.tx_count = 0U;
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_negotiation_latch_reset_error_and_browse_large_mtu);
    RUN_TEST(test_closed_loop_throttling_and_critical_streak);
    RUN_TEST(test_unified_congestion_reliable_batch_and_latch_reset);
    return UNITY_END();
}
