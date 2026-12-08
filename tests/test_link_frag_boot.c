/* SPDX-License-Identifier: Apache-2.0 */
#include "mock_io.h"
#include "ordatrix/ordatrix.h"
#include "unity.h"

#include <string.h>

typedef struct {
    bool log_seen;
    size_t log_len;
    char log_text[256];
    uint32_t reboot_calls;
    uint16_t reboot_node;
    uint32_t reboot_old;
    uint32_t reboot_new;
    bool stream_seen;
    float stream_val;
    bool browse_done;
    odx_status_t browse_st;
    uint16_t browse_total;
    uint16_t browse_next;
    uint16_t browse_items;
    bool cmd_done;
    odx_status_t cmd_st;
} fb_obs_t;

static odx_mock_bus_t g_bus;
static fb_obs_t g_obs;

void setUp(void) {
    odx_mock_bus_init(&g_bus, false);
    memset(&g_obs, 0, sizeof(g_obs));
}

void tearDown(void) {}

static void on_fb_log(void *ctx, odx_log_level_t lvl, uint32_t tick_ms, const char *text) {
    (void)lvl;
    (void)tick_ms;
    fb_obs_t *o = (fb_obs_t *)ctx;
    o->log_seen = true;
    o->log_len = (text != NULL) ? strlen(text) : 0U;
    if ((text != NULL) && (o->log_len < sizeof(o->log_text))) { memcpy(o->log_text, text, o->log_len + 1U); }
}

static void on_fb_reboot(void *ctx, uint16_t nid, uint32_t old_boot, uint32_t new_boot) {
    fb_obs_t *o = (fb_obs_t *)ctx;
    o->reboot_calls++;
    o->reboot_node = nid;
    o->reboot_old = old_boot;
    o->reboot_new = new_boot;
}

static void on_fb_stream(void *ctx, uint16_t id, uint32_t tick_ms, const odx_link_val_t *v) {
    (void)tick_ms;
    fb_obs_t *o = (fb_obs_t *)ctx;
    if ((id == 2U) && (v != NULL) && (v->type == (uint8_t)ODX_VAL_F32)) {
        o->stream_seen = true;
        o->stream_val = v->v.f32;
    }
}

static void on_fb_bitem(void *ctx, const odx_link_remote_item_t *it) {
    (void)it;
    ((fb_obs_t *)ctx)->browse_items++;
}

static void on_fb_bdone(void *ctx, odx_status_t st, uint16_t total, uint16_t next) {
    fb_obs_t *o = (fb_obs_t *)ctx;
    o->browse_done = true;
    o->browse_st = st;
    o->browse_total = total;
    o->browse_next = next;
}

static void on_fb_cdone(void *ctx, const odx_cmd_result_t *res) {
    fb_obs_t *o = (fb_obs_t *)ctx;
    o->cmd_done = true;
    o->cmd_st = res->status;
}

static void pump_pipe_links(odx_link_t *a, odx_link_t *b, int steps) {
    uint8_t buf[512];
    for (int i = 0; i < steps; ++i) {
        size_t n = odx_mock_pipe_pop(&g_bus.pipe_a_to_b, buf, sizeof(buf));
        if (n > 0U) { TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(b, buf, n)); }
        n = odx_mock_pipe_pop(&g_bus.pipe_b_to_a, buf, sizeof(buf));
        if (n > 0U) { TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(a, buf, n)); }
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(a, g_bus.now_ms));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(b, g_bus.now_ms));
        odx_mock_bus_advance_ms(&g_bus, 2U);
    }
}

static void init_unified_pair(odx_link_t *node, odx_link_t *host, uint16_t max_frame, uint16_t tx_cap,
                              uint32_t node_boot, odx_link_entry_t *n_ent, uint16_t n_ent_cap,
                              const odx_link_callbacks_t *hcbs, uint8_t *n_dtx, uint8_t *n_rx, uint8_t *n_tx,
                              uint8_t *h_rx, uint8_t *h_tx, size_t rx_cap) {
    odx_link_cfg_t nc;
    odx_link_cfg_init(&nc, 1U, node_boot);
    nc.pipe_io = &g_bus.pipe_io_a;
    nc.pipe_io_ctx = &g_bus.ctx_a;
    nc.dgram_tx_buf = n_dtx;
    nc.dgram_tx_buf_cap = max_frame;
    nc.pipe_rx_buf = n_rx;
    nc.pipe_rx_buf_cap = rx_cap;
    nc.pipe_tx_buf = n_tx;
    nc.pipe_tx_buf_cap = tx_cap;
    nc.pipe_max_frame = max_frame;
    nc.entries = n_ent;
    nc.entries_cap = n_ent_cap;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(node, &nc));

    odx_link_cfg_t hc;
    odx_link_cfg_init(&hc, 2U, 0x2222U);
    hc.pipe_io = &g_bus.pipe_io_b;
    hc.pipe_io_ctx = &g_bus.ctx_b;
    hc.pipe_rx_buf = h_rx;
    hc.pipe_rx_buf_cap = rx_cap;
    hc.pipe_tx_buf = h_tx;
    hc.pipe_tx_buf_cap = tx_cap;
    hc.pipe_max_frame = max_frame;
    hc.callbacks = hcbs;
    hc.app_ctx = &g_obs;
    hc.expected_node_id = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(host, &hc));
}

static void test_fb_unified_200b_log_reasm_64_128_and_tx_busy(void) {
    static uint8_t n_dtx[256], n_rx[512], n_tx[1024], h_rx[512], h_tx[1024];
    char msg200[201];
    memset(msg200, 'L', 200U);
    msg200[0] = 'A';
    msg200[199] = 'Z';
    msg200[200] = '\0';

    odx_link_callbacks_t hcbs;
    memset(&hcbs, 0, sizeof(hcbs));
    hcbs.on_log = on_fb_log;

    const uint16_t mtus[3] = {64U, 64U, 128U};
    const uint16_t tx_caps[3] = {64U, 1024U, 1024U};
    for (size_t i = 0U; i < 3U; ++i) {
        odx_mock_bus_init(&g_bus, false);
        memset(&g_obs, 0, sizeof(g_obs));
        odx_link_t node, host;
        init_unified_pair(&node, &host, mtus[i], tx_caps[i], 0x1010U, NULL, 0U, &hcbs, n_dtx, n_rx, n_tx, h_rx, h_tx,
                          sizeof(n_rx));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_log(&node, ODX_LOG_WARN, msg200));
        pump_pipe_links(&node, &host, 6);
        TEST_ASSERT_TRUE(g_obs.log_seen);
        TEST_ASSERT_EQUAL_UINT(200U, g_obs.log_len);
        TEST_ASSERT_EQUAL_STRING(msg200, g_obs.log_text);
    }

    /* Multi-fragment TX pre-check under active backpressure (tx_count > 0):
       A) tx_buf_cap < total_bytes -> ODX_ERR_TX_BUSY
       B) tx_buf_cap >= total_bytes but free < total_bytes -> ODX_ERR_TX_BUSY
       C) tx_buf_cap >= total_bytes and free >= total_bytes -> ODX_OK */
    odx_mock_bus_init(&g_bus, false);
    odx_link_t tight, sink;
    init_unified_pair(&tight, &sink, 64U, 64U, 0x1011U, NULL, 0U, &hcbs, n_dtx, n_rx, n_tx, h_rx, h_tx, sizeof(n_rx));
    g_bus.pipe_a_to_b.stalled = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_heartbeat(&tight.session, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_link_log(&tight, ODX_LOG_ERROR, msg200));
    TEST_ASSERT_EQUAL_UINT64((uint64_t)ODX_ENVELOPE_OVERHEAD, (uint64_t)tight.session.tx_count);
    uint8_t wire_chk[64];
    TEST_ASSERT_EQUAL_UINT(0U, odx_mock_pipe_pop(&g_bus.pipe_a_to_b, wire_chk, sizeof(wire_chk)));

    odx_mock_bus_init(&g_bus, false);
    init_unified_pair(&tight, &sink, 64U, 1024U, 0x1012U, NULL, 0U, &hcbs, n_dtx, n_rx, n_tx, h_rx, h_tx, sizeof(n_rx));
    g_bus.pipe_a_to_b.stalled = true;
    for (int k = 0; k < 18; ++k) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_heartbeat(&tight.session, NULL));
    }
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_link_log(&tight, ODX_LOG_ERROR, msg200));
    TEST_ASSERT_EQUAL_UINT64((uint64_t)(18U * ODX_ENVELOPE_OVERHEAD), (uint64_t)tight.session.tx_count);
    TEST_ASSERT_EQUAL_UINT(0U, odx_mock_pipe_pop(&g_bus.pipe_a_to_b, wire_chk, sizeof(wire_chk)));

    odx_mock_bus_init(&g_bus, false);
    memset(&g_obs, 0, sizeof(g_obs));
    init_unified_pair(&tight, &sink, 64U, 1024U, 0x1013U, NULL, 0U, &hcbs, n_dtx, n_rx, n_tx, h_rx, h_tx, sizeof(n_rx));
    g_bus.pipe_a_to_b.stalled = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_heartbeat(&tight.session, NULL));
    g_bus.pipe_a_to_b.stalled = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_log(&tight, ODX_LOG_WARN, msg200));
    pump_pipe_links(&tight, &sink, 8);
    TEST_ASSERT_TRUE(g_obs.log_seen);
    TEST_ASSERT_EQUAL_UINT(200U, g_obs.log_len);
    TEST_ASSERT_EQUAL_STRING(msg200, g_obs.log_text);
}

static void test_fb_peer_reboot_unified_and_dual_sync(void) {
    static uint8_t n_dtx[512], n_rx[1024], n_tx[1024], h_rx[1024], h_tx[1024];
    odx_link_entry_t n_ent[4];
    odx_link_callbacks_t hcbs;
    memset(&hcbs, 0, sizeof(hcbs));
    hcbs.on_peer_reboot = on_fb_reboot;
    hcbs.on_stream = on_fb_stream;

    /* A. Unified Mode: first frame from rebooted node is telemetry, then heartbeat/browse/SBO */
    odx_link_t node, host;
    init_unified_pair(&node, &host, 256U, 1024U, 0x1111U, n_ent, 4U, &hcbs, n_dtx, n_rx, n_tx, h_rx, h_tx,
                      sizeof(n_rx));
    float kp = 1.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f32(&node, 1U, "kp", &kp, 0.0F, 20.0F, ODX_ACCESS_RW_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_f32(&node, 2U, 10.5F, 10U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_flush(&node));
    pump_pipe_links(&node, &host, 4);
    TEST_ASSERT_EQUAL_UINT32(0U, g_obs.reboot_calls);

    odx_link_t node2, unused_h;
    init_unified_pair(&node2, &unused_h, 256U, 1024U, 0x3333U, n_ent, 4U, &hcbs, n_dtx, n_rx, n_tx, n_tx, n_tx,
                      sizeof(n_rx));
    /* Restore host pointer rx cleanly since unused_h reused n_tx */
    odx_link_cfg_t hrc;
    odx_link_cfg_init(&hrc, 2U, 0x2222U);
    hrc.pipe_io = &g_bus.pipe_io_b;
    hrc.pipe_io_ctx = &g_bus.ctx_b;
    hrc.pipe_rx_buf = h_rx;
    hrc.pipe_rx_buf_cap = sizeof(h_rx);
    hrc.pipe_tx_buf = h_tx;
    hrc.pipe_tx_buf_cap = sizeof(h_tx);
    hrc.pipe_max_frame = 256U;
    hrc.callbacks = &hcbs;
    hrc.app_ctx = &g_obs;
    hrc.expected_node_id = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f32(&node2, 1U, "kp", &kp, 0.0F, 20.0F, ODX_ACCESS_RW_SBO));

    g_obs.stream_seen = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_f32(&node2, 2U, 99.5F, 50U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_flush(&node2));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_heartbeat(&node2.session, NULL));
    pump_pipe_links(&node2, &host, 4);
    TEST_ASSERT_EQUAL_UINT32(1U, g_obs.reboot_calls);
    TEST_ASSERT_EQUAL_UINT32(0x1111U, g_obs.reboot_old);
    TEST_ASSERT_EQUAL_UINT32(0x3333U, g_obs.reboot_new);
    TEST_ASSERT_TRUE(g_obs.stream_seen);
    TEST_ASSERT_FLOAT_WITHIN(1e-3F, 99.5F, g_obs.stream_val);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&host, 0U, 500U, on_fb_bitem, on_fb_bdone, &g_obs));
    pump_pipe_links(&node2, &host, 6);
    TEST_ASSERT_TRUE(g_obs.browse_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_obs.browse_st);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_f32(&host, 1U, 6.25F, true, 500U, on_fb_cdone, &g_obs));
    pump_pipe_links(&node2, &host, 8);
    TEST_ASSERT_TRUE(g_obs.cmd_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_obs.cmd_st);
    TEST_ASSERT_FLOAT_WITHIN(1e-3F, 6.25F, kp);

    /* B. Dual-Channel Mode: reboot on pipe -> feed dgram mid-browse (still 1 reboot, browse
     * succeeds) */
    odx_mock_bus_init(&g_bus, false);
    memset(&g_obs, 0, sizeof(g_obs));
    static uint8_t d_n_dtx[ODX_DEFAULT_FRAME_SIZE], d_h_dtx[ODX_DEFAULT_FRAME_SIZE];
    static uint8_t d_n_rx[ODX_SESSION_MIN_RX_BUF], d_n_tx[ODX_SESSION_MIN_TX_BUF];
    static uint8_t d_h_rx[ODX_SESSION_MIN_RX_BUF], d_h_tx[ODX_SESSION_MIN_TX_BUF];
    odx_link_cfg_t dc_n;
    odx_link_cfg_init(&dc_n, 1U, 0x1111U);
    dc_n.dgram_io = &g_bus.dgram_io_a;
    dc_n.dgram_io_ctx = &g_bus.ctx_a;
    dc_n.pipe_io = &g_bus.pipe_io_a;
    dc_n.pipe_io_ctx = &g_bus.ctx_a;
    dc_n.dgram_tx_buf = d_n_dtx;
    dc_n.dgram_tx_buf_cap = sizeof(d_n_dtx);
    dc_n.pipe_rx_buf = d_n_rx;
    dc_n.pipe_rx_buf_cap = sizeof(d_n_rx);
    dc_n.pipe_tx_buf = d_n_tx;
    dc_n.pipe_tx_buf_cap = sizeof(d_n_tx);
    dc_n.entries = n_ent;
    dc_n.entries_cap = 4U;

    hrc.dgram_io = &g_bus.dgram_io_b;
    hrc.dgram_io_ctx = &g_bus.ctx_b;
    hrc.dgram_tx_buf = d_h_dtx;
    hrc.dgram_tx_buf_cap = sizeof(d_h_dtx);
    hrc.pipe_rx_buf = d_h_rx;
    hrc.pipe_rx_buf_cap = sizeof(d_h_rx);
    hrc.pipe_tx_buf = d_h_tx;
    hrc.pipe_tx_buf_cap = sizeof(d_h_tx);
    hrc.pipe_max_frame = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&node, &dc_n));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&host, &hrc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f32(&node, 1U, "kp", &kp, 0.0F, 20.0F, ODX_ACCESS_RW_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_f32(&node, 2U, 5.0F, 10U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_flush(&node));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_heartbeat(&node.session, NULL));
    uint8_t pkt[ODX_DEFAULT_FRAME_SIZE];
    uint16_t plen = 0U;
    while (odx_mock_dgram_pop(&g_bus.dgram_a_to_b, pkt, &plen)) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_dgram(&host, pkt, plen, 10U));
    }
    pump_pipe_links(&node, &host, 3);

    /* Subcase 1: reboot boot_id 0x4444 arrives on pipe first, then browse started, then dgram
     * arrives */
    dc_n.boot_id = 0x4444U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&node2, &dc_n));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f32(&node2, 1U, "kp", &kp, 0.0F, 20.0F, ODX_ACCESS_RW_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_heartbeat(&node2.session, NULL));
    pump_pipe_links(&node2, &host, 2);
    TEST_ASSERT_EQUAL_UINT32(1U, g_obs.reboot_calls);
    g_obs.browse_done = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&host, 0U, 500U, on_fb_bitem, on_fb_bdone, &g_obs));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_f32(&node2, 2U, 22.0F, 30U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_flush(&node2));
    while (odx_mock_dgram_pop(&g_bus.dgram_a_to_b, pkt, &plen)) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_dgram(&host, pkt, plen, 30U));
    }
    pump_pipe_links(&node2, &host, 6);
    TEST_ASSERT_EQUAL_UINT32(1U, g_obs.reboot_calls);
    TEST_ASSERT_TRUE(g_obs.browse_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_obs.browse_st);

    /* Subcase 2: reboot boot_id 0x5555 arrives on dgram first, then browse started, then pipe
     * arrives */
    dc_n.boot_id = 0x5555U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&node2, &dc_n));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f32(&node2, 1U, "kp", &kp, 0.0F, 20.0F, ODX_ACCESS_RW_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_f32(&node2, 2U, 33.0F, 60U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_flush(&node2));
    while (odx_mock_dgram_pop(&g_bus.dgram_a_to_b, pkt, &plen)) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_dgram(&host, pkt, plen, 60U));
    }
    TEST_ASSERT_EQUAL_UINT32(2U, g_obs.reboot_calls);
    g_obs.browse_done = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&host, 0U, 500U, on_fb_bitem, on_fb_bdone, &g_obs));
    pump_pipe_links(&node2, &host, 6);
    TEST_ASSERT_EQUAL_UINT32(2U, g_obs.reboot_calls);
    TEST_ASSERT_TRUE(g_obs.browse_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_obs.browse_st);
}

static void test_fb_browse_64b_and_init_raw_rollback_guards(void) {
    static uint8_t n_dtx[128], n_rx[256], n_tx[256], h_rx[256], h_tx[256];
    odx_link_entry_t n_ent[2];
    odx_link_callbacks_t hcbs;
    memset(&hcbs, 0, sizeof(hcbs));

    /* Empty browse works at 64B MTU; non-empty catalog returns ODX_ERR_BUFFER_TOO_SMALL */
    odx_link_t node, host;
    init_unified_pair(&node, &host, 64U, 256U, 0x1212U, n_ent, 2U, &hcbs, n_dtx, n_rx, n_tx, h_rx, h_tx, sizeof(n_rx));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&host, 0U, 500U, on_fb_bitem, on_fb_bdone, &g_obs));
    pump_pipe_links(&node, &host, 6);
    TEST_ASSERT_TRUE(g_obs.browse_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_obs.browse_st);
    TEST_ASSERT_EQUAL_UINT16(0U, g_obs.browse_total);

    int32_t pval = 1;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i32(&node, 1U, "p", &pval, ODX_ACCESS_RW));
    uint8_t tiny[36];
    uint16_t tlen = (uint16_t)sizeof(tiny);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL,
                            node.pipe_cbs.on_schema_read(&node, ODX_LINK_SYS_BROWSE_MASK, tiny, &tlen));

    /* Zeroed / corrupted uninitialized struct guards */
    odx_session_t us;
    memset(&us, 0, sizeof(us));
    uint8_t d4[4] = {1U, 2U, 3U, 4U};
    odx_blob_tx_t btx;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_send_blob_chunk(&us, 1U, 0U, d4, 4U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_blob_tx_init(&btx, &us, 1U, d4, 4U, 2U));
    us.effective_max_payload = ODX_MAX_PAYLOAD_1B_CRC + 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_send_blob_chunk(&us, 1U, 0U, d4, 4U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_blob_tx_init(&btx, &us, 1U, d4, 4U, 2U));

    odx_dgram_tx_t ud;
    memset(&ud, 0, sizeof(ud));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_push_record(&ud, 1U, 1U, d4, 4U));

    /* odx_link_init config guards */
    odx_link_t badl;
    odx_link_cfg_t lc;
    odx_link_cfg_init(&lc, 1U, 1U);
    lc.pipe_io = &g_bus.pipe_io_a;
    lc.pipe_io_ctx = &g_bus.ctx_a;
    lc.pipe_rx_buf = n_rx;
    lc.pipe_rx_buf_cap = sizeof(n_rx);
    lc.pipe_tx_buf = n_tx;
    lc.pipe_tx_buf_cap = sizeof(n_tx);
    lc.pipe_max_frame = 64U;
    lc.dgram_tx_buf = NULL;
    lc.dgram_tx_buf_cap = 128U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_init(&badl, &lc));
    lc.dgram_tx_buf_cap = 0U;
    lc.dgram_max_frame = 32U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_init(&badl, &lc));

    /* send_raw_frame header validation + send_bytes < 0 wraparound rollback */
    odx_session_cfg_t sc = {&g_bus.pipe_io_a, &g_bus.ctx_a, NULL, NULL, n_rx, sizeof(n_rx), n_tx,  sizeof(n_tx), 1U, 1U,
                            ODX_NODE_ID_ANY,  0U,           0U,   0U,   0U,   128U,         false, NULL,         0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&us, &sc));

    uint8_t bad_magic[32];
    memset(bad_magic, 0, sizeof(bad_magic));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_CRC, odx_session_send_raw_frame(&us, bad_magic, sizeof(bad_magic)));
    bad_magic[23] = odx_hdr_compute_crc8(bad_magic);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_MAGIC, odx_session_send_raw_frame(&us, bad_magic, sizeof(bad_magic)));

    uint8_t raw_dgram[64];
    uint16_t raw_len = 0U;
    odx_hdr_t dh = {ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_TELEMETRY_BATCH, 1U, ODX_FLAG_NONE, 1U, 1U, 1U, 1U, 4U};
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 128U, &dh, d4, raw_dgram, sizeof(raw_dgram), &raw_len, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_MSG_TYPE, odx_session_send_raw_frame(&us, raw_dgram, raw_len));

    uint8_t raw_hb[40];
    odx_hdr_t hh = {ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_HEARTBEAT, 1U, ODX_FLAG_NONE, 1U, 1U, 1U, 0U, 10U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_hdr_encode(raw_hb, &hh));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_session_send_raw_frame(&us, raw_hb, 30U));

    /* Advance tx_off near end of TX window, then verify compaction + rollback on IO error */
    us.tx_off = sizeof(n_tx) - 8U;
    us.tx_count = 0U;
    g_bus.pipe_a_to_b.force_error = (int32_t)ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_session_send_heartbeat(&us, NULL));
    TEST_ASSERT_EQUAL_UINT64(0ULL, (uint64_t)us.tx_count);
    TEST_ASSERT_EQUAL_UINT64(0ULL, (uint64_t)us.tx_off);
    g_bus.pipe_a_to_b.force_error = 0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_heartbeat(&us, NULL));
    TEST_ASSERT_EQUAL_UINT(ODX_ENVELOPE_OVERHEAD, odx_mock_pipe_pop(&g_bus.pipe_a_to_b, raw_dgram, sizeof(raw_dgram)));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_fb_unified_200b_log_reasm_64_128_and_tx_busy);
    RUN_TEST(test_fb_peer_reboot_unified_and_dual_sync);
    RUN_TEST(test_fb_browse_64b_and_init_raw_rollback_guards);
    return UNITY_END();
}
