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

static uint8_t g_rx_buf[4096];

static uint8_t g_tx_buf[4096];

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

static void wt_on_single(void *ctx, const odx_cmd_result_t *res) {
    size_t idx = (size_t)(uintptr_t)ctx;
    g_wt.single_cnt++;
    if (idx < 4U) { g_wt.single_res[idx] = *res; }
}

static void wt_on_long(void *ctx, const odx_cmd_result_t *res) {
    (void)ctx;
    g_wt.long_done = true;
    g_wt.long_res = *res;
}

static odx_status_t wt_sink_chunk(void *ctx, uint16_t id, uint32_t off, const uint8_t *d, uint16_t len) {
    (void)ctx;
    (void)id;
    (void)off;
    (void)d;
    (void)len;
    return ODX_OK;
}

static odx_status_t wt_sink_commit(void *ctx, uint16_t id, uint32_t total, uint32_t crc) {
    (void)ctx;
    (void)id;
    (void)total;
    (void)crc;
    g_wt.commit_ok = true;
    return ODX_OK;
}

static void wt_sink_abort(void *ctx, uint16_t id, odx_status_t reason) {
    (void)ctx;
    g_wt.abort_cnt++;
    g_wt.abort_id = id;
    g_wt.abort_reason = reason;
}

static odx_status_t wt_on_cmd(void *ctx, int64_t arg) {
    (void)ctx;
    g_wt.cmd_hit = true;
    g_wt.cmd_arg = arg;
    return ODX_OK;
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

void test_xfer_timeouts_sink_abort_rx_assembly_and_sbo_flag(void) {
    setup_wt_pair(256U, ODX_CRC32C, false, 256U, ODX_CRC32C, false, 50U);

    /* Reject ODX_LINK_SBO on BUF and BLOB */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_buf_bind(&g_node, ID_BUF, "bad_sbo", g_rx_buf, sizeof(g_rx_buf), ODX_SBO, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(
        ODX_ERR_INVALID_ARG,
        odx_blob_bind_sink(&g_node, ID_SINK, "bad_sink", ODX_SBO, wt_sink_chunk, wt_sink_commit, wt_sink_abort, NULL));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_bind_sink(&g_node, ID_SINK, "sink", ODX_RW, wt_sink_chunk, wt_sink_commit,
                                                       wt_sink_abort, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&g_node, ID_CMD, "cmd", wt_on_cmd, NULL, ODX_RW));

    /* tx_xfer timeout + best-effort BLOB_ABORT -> sink on_abort */
    for (size_t i = 0U; i < sizeof(g_tx_buf); ++i) {
        g_tx_buf[i] = (uint8_t)i;
    }
    pump_wt(1U, 1U);
    g_bus.pipe_a_to_b.stalled = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&g_host, ID_SINK, g_tx_buf, 1024U, ODX_QOS_BULK, wt_on_long, NULL));
    pump_wt(1U, 1U); /* node receives BLOB_START; host misses ACK */
    TEST_ASSERT_TRUE(g_node.rx_xfer.active);
    TEST_ASSERT_TRUE(g_host.tx_xfer.active);
    pump_wt(1U, 55U); /* host times out and sends BLOB_ABORT */
    pump_wt(1U, 1U);  /* node polls BLOB_ABORT and calls sink on_abort */
    TEST_ASSERT_TRUE(g_wt.long_done);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, g_wt.long_res.status);
    TEST_ASSERT_FALSE(g_host.tx_xfer.active);
    TEST_ASSERT_EQUAL_UINT32(1U, g_wt.abort_cnt);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, g_wt.abort_reason);
    TEST_ASSERT_FALSE(g_node.rx_xfer.active);

    /* Sink on_abort on disconnect while receiving */
    g_bus.pipe_a_to_b.stalled = false;
    (void)odx_mock_pipe_pop(&g_bus.pipe_a_to_b, g_rx_buf, sizeof(g_rx_buf));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&g_host, ID_SINK, g_tx_buf, 1024U, ODX_QOS_BULK, wt_on_long, NULL));
    pump_wt(1U, 1U);
    TEST_ASSERT_TRUE(g_node.session.blob_rx.active);
    TEST_ASSERT_TRUE(g_node.rx_xfer.active);
    odx_link_on_disconnect(&g_node);
    TEST_ASSERT_FALSE(g_node.session.blob_rx.active);
    TEST_ASSERT_FALSE(g_node.rx_xfer.active);
    TEST_ASSERT_EQUAL_UINT32(2U, g_wt.abort_cnt);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, g_wt.abort_reason);

    /* Reconnect & test pending_singles timeout + disconnect + reboot + reset_latch cleanup */
    setup_wt_pair(256U, ODX_CRC32C, false, 256U, ODX_CRC32C, false, 40U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_buf_bind(&g_node, ID_BUF, "b", g_rx_buf, sizeof(g_rx_buf), ODX_RW, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&g_node, ID_CMD, "c", wt_on_cmd, NULL, ODX_RW));
    pump_wt(1U, 1U);
    g_bus.pipe_a_to_b.stalled = true;
    const uint8_t s4[4] = {1U, 2U, 3U, 4U};
    for (size_t i = 0U; i < 4U; ++i) {
        TEST_ASSERT_EQUAL_INT32(
            ODX_OK, odx_send_buf(&g_host, ID_BUF, s4, sizeof(s4), ODX_QOS_BULK, wt_on_single, (void *)(uintptr_t)i));
    }
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY,
                            odx_send_buf(&g_host, ID_BUF, s4, sizeof(s4), ODX_QOS_BULK, wt_on_single, NULL));
    pump_wt(1U, 45U);
    TEST_ASSERT_EQUAL_UINT32(4U, g_wt.single_cnt);
    for (size_t i = 0U; i < 4U; ++i) {
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, g_wt.single_res[i].status);
        TEST_ASSERT_FALSE(g_host.pending_singles[i].active);
    }

    g_wt.single_cnt = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&g_host, ID_BUF, s4, sizeof(s4), ODX_QOS_BULK, wt_on_single, NULL));
    odx_link_on_disconnect(&g_host);
    TEST_ASSERT_EQUAL_UINT32(1U, g_wt.single_cnt);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, g_wt.single_res[0].status);

    g_host.circuit_tripped = false;
    g_wt.single_cnt = 0U;
    for (uint32_t pass = 0U; pass < 2U; ++pass) {
        uint8_t hb[64];
        uint16_t hlen = 0U;
        odx_hdr_t hh = {ODX_FRAME_MAGIC,
                        ODX_PROTO_VERSION,
                        ODX_MSG_HEARTBEAT,
                        WT_NODE_ID,
                        0U,
                        (pass == 0U) ? 0x11110001U : 0x99990001U,
                        pass + 1U,
                        1U,
                        0U,
                        0U};
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 256U, &hh, NULL, hb, 64U, &hlen, NULL));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_host, hb, hlen));
        if (pass == 0U) {
            TEST_ASSERT_EQUAL_INT32(ODX_OK,
                                    odx_send_buf(&g_host, ID_BUF, s4, sizeof(s4), ODX_QOS_BULK, wt_on_single, NULL));
        }
    }
    TEST_ASSERT_EQUAL_UINT32(1U, g_wt.single_cnt);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_BOOT_ID, g_wt.single_res[0].status);

    g_host.circuit_tripped = false;
    g_wt.single_cnt = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&g_host, ID_BUF, s4, sizeof(s4), ODX_QOS_BULK, wt_on_single, NULL));
    odx_link_set_expected_node_id(&g_host, 99U);
    TEST_ASSERT_EQUAL_UINT32(1U, g_wt.single_cnt);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_NODE_ID, g_wt.single_res[0].status);

    /* rx_assembly_timeout_ms recovers valid short frame sitting behind truncated partial frame */
    g_bus.pipe_a_to_b.stalled = false;
    (void)odx_mock_pipe_pop(&g_bus.pipe_b_to_a, g_rx_buf, sizeof(g_rx_buf));
    uint8_t partial_and_cmd[128];
    odx_hdr_t ph = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_CMD_EXEC, WT_HOST_ID, 0U, 0x22220001U, 50U, 1U, ID_CMD, 100U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_hdr_encode(partial_and_cmd, &ph));
    uint8_t cbor_arg[16];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cbor_arg, sizeof(cbor_arg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_map(&enc, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_cstr(&enc, "arg"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_int(&enc, 7));
    uint8_t valid_cmd[64];
    uint16_t vlen = 0U;
    odx_hdr_t vh = {ODX_FRAME_MAGIC,
                    ODX_PROTO_VERSION,
                    ODX_MSG_CMD_EXEC,
                    WT_HOST_ID,
                    0U,
                    0x22220001U,
                    51U,
                    1U,
                    ID_CMD,
                    (uint16_t)odx_cbor_enc_size(&enc)};
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_PIPE, 256U, &vh, cbor_arg, valid_cmd, 64U, &vlen, NULL));
    memcpy(partial_and_cmd + ODX_HDR_SIZE, valid_cmd, vlen);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_node, partial_and_cmd, (size_t)(ODX_HDR_SIZE + vlen)));
    TEST_ASSERT_FALSE(g_wt.cmd_hit);
    TEST_ASSERT_TRUE(g_node.session.rx_count > 0U);
    pump_wt(1U, 100U);
    TEST_ASSERT_FALSE(g_wt.cmd_hit);
    pump_wt(1U, 500U); /* triggers 500 ms rx_assembly_timeout_ms -> resyncs to valid_cmd */
    TEST_ASSERT_TRUE(g_wt.cmd_hit);
    TEST_ASSERT_EQUAL_INT64(7, g_wt.cmd_arg);
}

void test_next_wait_zero_spin(void) {
    setup_wt_pair(256U, ODX_CRC32C, false, 256U, ODX_CRC32C, false, 200U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_buf_bind(&g_node, ID_BUF, "b", g_rx_buf, sizeof(g_rx_buf), ODX_RW, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&g_node, ID_CMD, "c", wt_on_cmd, NULL, ODX_RW));
    float sig = 1.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex_f32(&g_node, ID_STREAM, "s", &sig, 100U, 10U, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_set_deadband(&g_node, ID_STREAM, 5.0, 20U));

    /* Spin #1: rx_count > 0 does not return 0; tx_xfer waiting ACK does not return 0;
     * tx_xfer ready while client_txn busy does not return 0 */
    pump_wt(1U, 10U);
    uint8_t half[8] = {0x4FU, 0x58U, 1U, 0x30U, 2U, 0U, 0U, 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_node, half, sizeof(half)));
    uint32_t w_rx = odx_link_next_wait(&g_node, g_bus.now_ms);
    TEST_ASSERT_TRUE((w_rx > 0U) && (w_rx <= ODX_RX_ASSEMBLY_DEFAULT_MS));
    g_node.session.rx_count = 0U;
    g_node.session.rx_off = 0U;

    g_bus.pipe_a_to_b.stalled = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&g_host, ID_BUF, g_tx_buf, 1024U, ODX_QOS_BULK, wt_on_long, NULL));
    uint32_t w_ack = odx_link_next_wait(&g_host, g_bus.now_ms);
    TEST_ASSERT_GREATER_THAN_UINT32(0U, w_ack);
    g_bus.pipe_a_to_b.stalled = false;
    pump_wt(1U, 1U); /* BLOB_START ACK received -> !wait_start_ack */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_send(&g_host, ID_CMD, 1, false, 150U, NULL, NULL));
    g_host.tx_xfer.wait_start_ack = false;
    TEST_ASSERT_TRUE(g_host.tx_xfer.active);
    TEST_ASSERT_TRUE(odx_session_txn_busy(&g_host.session));
    TEST_ASSERT_EQUAL_UINT64(0ULL, g_host.session.tx_count);
    TEST_ASSERT_GREATER_THAN_UINT32(0U, odx_link_next_wait(&g_host, g_bus.now_ms));

    /* Spin #2: deadband heartbeat_ms < eff_p waits until next eff_p sample tick */
    g_bus.now_ms += 24U; /* elapsed since last_tx_ms & last_sample_ms (at +10ms) = 25 >= 20, < 100 */
    uint32_t w_db = odx_link_next_wait(&g_node, g_bus.now_ms);
    TEST_ASSERT_EQUAL_UINT32(75U, w_db);

    /* Spin #3: dgram_tx.pending_rec_count > 0 with flush_interval_ms == 0 after TX_BUSY */
    g_bus.dgram_a_to_b.count = ODX_MOCK_DGRAM_Q_CAP;
    sig = 20.0F;
    pump_wt(1U, 75U); /* sample at 100 ms hits TX_BUSY */
    TEST_ASSERT_TRUE(g_node.dgram_tx.pending_rec_count > 0U);
    TEST_ASSERT_TRUE(g_node.dgram_flush_retry);
    TEST_ASSERT_EQUAL_UINT32(1U, odx_link_next_wait(&g_node, g_bus.now_ms));
    g_bus.dgram_a_to_b.head = 0U;
    g_bus.dgram_a_to_b.tail = 0U;
    g_bus.dgram_a_to_b.count = 0U;
    odx_mock_bus_advance_ms(&g_bus, 1U);
    TEST_ASSERT_EQUAL_UINT32(0U, odx_link_next_wait(&g_node, g_bus.now_ms));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&g_node, g_bus.now_ms));
    TEST_ASSERT_EQUAL_UINT16(0U, g_node.dgram_tx.pending_rec_count);
    TEST_ASSERT_FALSE(g_node.dgram_flush_retry);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_xfer_timeouts_sink_abort_rx_assembly_and_sbo_flag);
    RUN_TEST(test_next_wait_zero_spin);
    return UNITY_END();
}
