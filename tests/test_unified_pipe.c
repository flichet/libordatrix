/* SPDX-License-Identifier: Apache-2.0 */
#include "mock_io.h"
#include "ordatrix/ordatrix.h"
#include "unity.h"

#include <math.h>
#include <string.h>

typedef struct {
    bool stream_seen;
    uint16_t stream_id;
    float stream_val;
    bool log_seen;
    bool cmd_done;
    odx_status_t cmd_status;
    int64_t cmd_arg;
    uint32_t hello_ep_calls;
    uint16_t hello_ep_val;
    uint16_t browse_count;
    uint16_t browse_ids[16];
    bool browse_done;
    odx_status_t browse_status;
    uint32_t blob_done_size;
    bool frag_seen;
    uint16_t frag_len;
    uint8_t frag_buf[256];
} uni_app_t;

static odx_mock_bus_t g_bus;
static uni_app_t g_app;

void setUp(void) {
    odx_mock_bus_init(&g_bus, false);
    memset(&g_app, 0, sizeof(g_app));
}

void tearDown(void) {}

static void pump_links(odx_link_t *a, odx_link_t *b, int steps) {
    uint8_t buf[512];
    for (int s = 0; s < steps; ++s) {
        size_t n = odx_mock_pipe_pop(&g_bus.pipe_a_to_b, buf, sizeof(buf));
        if (n > 0U) { TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(b, buf, n)); }
        n = odx_mock_pipe_pop(&g_bus.pipe_b_to_a, buf, sizeof(buf));
        if (n > 0U) { TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(a, buf, n)); }
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(a, g_bus.now_ms));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(b, g_bus.now_ms));
        odx_mock_bus_advance_ms(&g_bus, 2U);
    }
}

static void on_cmd_done(void *ctx, const odx_cmd_result_t *res) {
    uni_app_t *app = (uni_app_t *)ctx;
    app->cmd_done = true;
    app->cmd_status = res->status;
}

static odx_status_t on_cmd_exec(void *ctx, int64_t arg) {
    uni_app_t *app = (uni_app_t *)ctx;
    app->cmd_arg = arg;
    return ODX_OK;
}

static void on_stream(void *ctx, uint16_t id, uint32_t tick_ms, const odx_link_val_t *v) {
    (void)tick_ms;
    uni_app_t *app = (uni_app_t *)ctx;
    app->stream_seen = true;
    app->stream_id = id;
    if ((v != NULL) && (v->type == (uint8_t)ODX_VAL_F32)) { app->stream_val = v->v.f32; }
}

static void on_log(void *ctx, odx_log_level_t lvl, uint32_t tick_ms, const char *text) {
    (void)lvl;
    (void)tick_ms;
    uni_app_t *app = (uni_app_t *)ctx;
    if ((text != NULL) && (strcmp(text, "unified ok") == 0)) { app->log_seen = true; }
}

static void on_hello_ep(void *ctx, uint16_t remote_dgram_ep) {
    uni_app_t *app = (uni_app_t *)ctx;
    app->hello_ep_calls++;
    app->hello_ep_val = remote_dgram_ep;
}

static void on_browse_item(void *ctx, const odx_link_remote_item_t *it) {
    uni_app_t *app = (uni_app_t *)ctx;
    if ((it != NULL) && (app->browse_count < 16U)) { app->browse_ids[app->browse_count++] = it->id; }
}

static void on_browse_done(void *ctx, odx_status_t st, uint16_t total, uint16_t next) {
    (void)total;
    (void)next;
    uni_app_t *app = (uni_app_t *)ctx;
    app->browse_done = true;
    app->browse_status = st;
}

static void on_hello_done(void *ctx, odx_status_t st, const odx_link_hello_info_t *info) {
    uni_app_t *app = (uni_app_t *)ctx;
    app->cmd_done = true;
    app->cmd_status = st;
    if (info != NULL) { app->hello_ep_val = info->dgram_ep; }
}

static void test_unified_pipe_resync_and_sbo_stream(void) {
    uint8_t n_dtx[512], n_rx[1024], n_tx[512], h_dtx[512], h_rx[1024], h_tx[512];
    odx_link_entry_t n_ent[8], h_ent[8];
    odx_link_rx_sample_t n_rxc[4], h_rxc[4];
    odx_link_callbacks_t hcbs;
    memset(&hcbs, 0, sizeof(hcbs));
    hcbs.on_stream = on_stream;
    hcbs.on_log = on_log;
    hcbs.on_hello_ep = on_hello_ep;
    odx_link_cfg_t nc;
    odx_link_cfg_init(&nc, 1U, 0x1010U);
    nc.pipe_io = &g_bus.pipe_io_a;
    nc.pipe_io_ctx = &g_bus.ctx_a;
    nc.dgram_tx_buf = n_dtx;
    nc.dgram_tx_buf_cap = (uint16_t)sizeof(n_dtx);
    nc.pipe_rx_buf = n_rx;
    nc.pipe_rx_buf_cap = sizeof(n_rx);
    nc.pipe_tx_buf = n_tx;
    nc.pipe_tx_buf_cap = sizeof(n_tx);
    nc.pipe_max_frame = 256U;
    nc.entries = n_ent;
    nc.entries_cap = 8U;
    nc.rx_cache = n_rxc;
    nc.rx_cache_cap = 4U;
    odx_link_cfg_t hc;
    odx_link_cfg_init(&hc, 2U, 0x2020U);
    hc.pipe_io = &g_bus.pipe_io_b;
    hc.pipe_io_ctx = &g_bus.ctx_b;
    hc.dgram_tx_buf = h_dtx;
    hc.dgram_tx_buf_cap = (uint16_t)sizeof(h_dtx);
    hc.pipe_rx_buf = h_rx;
    hc.pipe_rx_buf_cap = sizeof(h_rx);
    hc.pipe_tx_buf = h_tx;
    hc.pipe_tx_buf_cap = sizeof(h_tx);
    hc.pipe_max_frame = 256U;
    hc.entries = h_ent;
    hc.entries_cap = 8U;
    hc.rx_cache = h_rxc;
    hc.rx_cache_cap = 4U;
    hc.callbacks = &hcbs;
    hc.app_ctx = &g_app;
    hc.expected_node_id = 1U;
    odx_link_t node;
    odx_link_t host;
    float kp = 1.0F;
    float temp = 20.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&node, &nc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&host, &hc));
    TEST_ASSERT_TRUE(node.unified_mode);
    TEST_ASSERT_TRUE(host.unified_mode);
    TEST_ASSERT_EQUAL_UINT16(256U, node.session.effective_max_frame);
    TEST_ASSERT_EQUAL_UINT16(256U, node.dgram_tx.effective_max_frame);
    TEST_ASSERT_EQUAL_UINT16(256U, node.dgram_rx.effective_max_frame);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f32(&node, 1U, "kp", &kp, 0.0F, 10.0F, ODX_ACCESS_RW_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_f32(&node, 2U, "temp", &temp, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&node, 3U, "cal", on_cmd_exec, &g_app, ODX_ACCESS_RW_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_hello_req_async(&host, 500U, on_hello_done, &g_app));
    pump_links(&node, &host, 8);
    TEST_ASSERT_TRUE(g_app.cmd_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_app.cmd_status);
    TEST_ASSERT_EQUAL_UINT16(0U, g_app.hello_ep_val);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&host, 0U, 500U, on_browse_item, on_browse_done, &g_app));
    pump_links(&node, &host, 8);
    TEST_ASSERT_TRUE(g_app.browse_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_app.browse_status);
    TEST_ASSERT_EQUAL_UINT16(3U, g_app.browse_count);
    /* Inject garbage + false 'O''X' header prefix BEFORE SBO + stream traffic -> +1 B resync must
     * recover */
    const uint8_t junk[9] = {'O', 'X', 0xFFU, 0x10U, 0x01U, 0x00U, 0xAAU, 'O', 'X'};
    TEST_ASSERT_EQUAL_UINT(sizeof(junk), odx_mock_pipe_push_raw(&g_bus.pipe_a_to_b, junk, sizeof(junk)));
    TEST_ASSERT_EQUAL_UINT(sizeof(junk), odx_mock_pipe_push_raw(&g_bus.pipe_b_to_a, junk, sizeof(junk)));
    g_app.cmd_done = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_f32(&host, 1U, 4.5F, true, 500U, on_cmd_done, &g_app));
    pump_links(&node, &host, 12);
    TEST_ASSERT_TRUE(g_app.cmd_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_app.cmd_status);
    TEST_ASSERT_FLOAT_WITHIN(1e-4F, 4.5F, kp);
    g_app.cmd_done = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_send(&host, 3U, 77, true, 500U, on_cmd_done, &g_app));
    pump_links(&node, &host, 12);
    TEST_ASSERT_TRUE(g_app.cmd_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_app.cmd_status);
    TEST_ASSERT_EQUAL_INT64(77, g_app.cmd_arg);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_f32(&node, 2U, 42.25F, g_bus.now_ms));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_flush(&node));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_log(&node, ODX_LOG_INFO, "unified ok"));
    pump_links(&node, &host, 10);
    float last_val = 0.0F;
    TEST_ASSERT_TRUE(g_app.stream_seen);
    TEST_ASSERT_EQUAL_UINT16(2U, g_app.stream_id);
    TEST_ASSERT_FLOAT_WITHIN(1e-4F, 42.25F, g_app.stream_val);
    TEST_ASSERT_TRUE(g_app.log_seen);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_last_f32(&host, 2U, &last_val, NULL));
    TEST_ASSERT_FLOAT_WITHIN(1e-4F, 42.25F, last_val);
    TEST_ASSERT_GREATER_THAN_UINT64(0ULL, odx_session_stats(&host.session)->resync_bytes);
    TEST_ASSERT_GREATER_THAN_UINT64(0ULL, odx_session_stats(&node.session)->resync_bytes);
}

static void on_frag_rec(void *ctx, const odx_hdr_t *hdr, const uint8_t *rec, uint16_t len) {
    (void)hdr;
    uni_app_t *app = (uni_app_t *)ctx;
    app->frag_seen = true;
    app->frag_len = len;
    if (len <= sizeof(app->frag_buf)) { memcpy(app->frag_buf, rec, len); }
}

static odx_status_t on_blob_start(void *ctx, uint16_t bt, uint32_t total, uint32_t crc) {
    (void)ctx;
    (void)bt;
    (void)total;
    (void)crc;
    return ODX_OK;
}
static odx_status_t on_blob_chunk(void *ctx, uint32_t off, const uint8_t *d, uint16_t l) {
    (void)ctx;
    (void)off;
    (void)d;
    (void)l;
    return ODX_OK;
}
static odx_status_t on_blob_finish(void *ctx, uint16_t bt, uint32_t total, uint32_t crc) {
    (void)bt;
    (void)crc;
    ((uni_app_t *)ctx)->blob_done_size = total;
    return ODX_OK;
}

static void test_adaptive_max_frame_bounds_frag_blob_and_browse(void) {
    /* 1. Invalid max_frame_size guards (<64 or > ceiling) */
    uint8_t d_buf[128], rx_buf[256], tx_buf[128];
    odx_dgram_tx_t dtx;
    odx_dgram_tx_cfg_t dtc;
    memset(&dtc, 0, sizeof(dtc));
    dtc.io = &g_bus.dgram_io_a;
    dtc.io_ctx = &g_bus.ctx_a;
    dtc.tx_buf = d_buf;
    dtc.tx_buf_cap = sizeof(d_buf);
    dtc.node_id = 1U;
    dtc.boot_id = 1U;
    dtc.max_frame_size = 63U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_tx_init(&dtx, &dtc));
    dtc.max_frame_size = ODX_MAX_FRAME_SIZE + 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_tx_init(&dtx, &dtc));
    dtc.max_frame_size = 64U;
    dtc.tx_buf_cap = 63U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_dgram_tx_init(&dtx, &dtc));
    odx_session_t sess;
    odx_session_cfg_t sc;
    memset(&sc, 0, sizeof(sc));
    sc.io = &g_bus.pipe_io_a;
    sc.io_ctx = &g_bus.ctx_a;
    sc.rx_buf = rx_buf;
    sc.rx_buf_cap = sizeof(rx_buf);
    sc.tx_buf = tx_buf;
    sc.tx_buf_cap = sizeof(tx_buf);
    sc.node_id = 1U;
    sc.boot_id = 1U;
    sc.max_frame_size = 63U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_init(&sess, &sc));
    sc.max_frame_size = ODX_MAX_FRAME_SIZE + 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_init(&sess, &sc));
    sc.max_frame_size = 128U;
    sc.rx_buf_cap = 255U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_session_init(&sess, &sc));
    /* 2. Dgram fragmentation at minimum 64B max_frame_size (payload=36, frag data=24) */
    dtc.tx_buf_cap = sizeof(d_buf);
    dtc.max_frame_size = 64U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_init(&dtx, &dtc));
    odx_app_callbacks_t dcbs;
    memset(&dcbs, 0, sizeof(dcbs));
    dcbs.on_telemetry = on_frag_rec;
    uint8_t reasm[256];
    odx_dgram_rx_t drx;
    odx_dgram_rx_cfg_t drc;
    memset(&drc, 0, sizeof(drc));
    drc.io = &g_bus.dgram_io_b;
    drc.callbacks = &dcbs;
    drc.app_ctx = &g_app;
    drc.reasm_buf = reasm;
    drc.reasm_buf_cap = (uint16_t)sizeof(reasm);
    drc.max_frame_size = 64U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_init(&drx, &drc));
    uint8_t big_rec[100];
    for (size_t i = 0U; i < sizeof(big_rec); ++i) {
        big_rec[i] = (uint8_t)(i ^ 0x5AU);
    }
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_push_record(&dtx, 7U, 50U, big_rec, sizeof(big_rec)));
    uint8_t pkt[128];
    uint16_t plen = 0U;
    int frags = 0;
    while (odx_mock_dgram_pop(&g_bus.dgram_a_to_b, pkt, &plen)) {
        TEST_ASSERT_LESS_OR_EQUAL_UINT16(64U, plen);
        frags++;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&drx, pkt, plen, 51U));
    }
    TEST_ASSERT_EQUAL_INT(5, frags);
    TEST_ASSERT_TRUE(g_app.frag_seen);
    TEST_ASSERT_EQUAL_UINT16(sizeof(big_rec), g_app.frag_len);
    TEST_ASSERT_EQUAL_MEMORY(big_rec, g_app.frag_buf, sizeof(big_rec));
    /* 3. Session send_raw_frame bounds/TX_BUSY + adaptive 128B BLOB transfer */
    sc.rx_buf_cap = 256U;
    sc.max_frame_size = 128U;
    sc.allow_dgram_frames = true;
    odx_app_callbacks_t scbs;
    memset(&scbs, 0, sizeof(scbs));
    scbs.on_blob_start = on_blob_start;
    scbs.on_blob_chunk = on_blob_chunk;
    scbs.on_blob_finish = on_blob_finish;
    uint8_t rx2[256], tx2[128];
    odx_session_cfg_t sc2 = sc;
    sc2.io = &g_bus.pipe_io_b;
    sc2.io_ctx = &g_bus.ctx_b;
    sc2.callbacks = &scbs;
    sc2.app_ctx = &g_app;
    sc2.rx_buf = rx2;
    sc2.tx_buf = tx2;
    sc2.allow_dgram_frames = false;
    odx_session_t s_rx;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&sess, &sc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&s_rx, &sc2));
    uint8_t bad_raw[130];
    memset(bad_raw, 0, sizeof(bad_raw));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_send_raw_frame(NULL, bad_raw, 32U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_session_send_raw_frame(&sess, bad_raw, 24U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_CRC, odx_session_send_raw_frame(&sess, bad_raw, 27U));
    bad_raw[23] = odx_hdr_compute_crc8(bad_raw);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_session_send_raw_frame(&sess, bad_raw, 27U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED, odx_session_send_raw_frame(&sess, bad_raw, 129U));
    g_bus.pipe_a_to_b.stalled = true;
    uint8_t raw_dgram[128];
    uint16_t raw_len = 0U;
    odx_hdr_t rh = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_TELEMETRY_BATCH, 1U, ODX_FLAG_NONE, 1U, 1U, 1U, 1U, 64U};
    uint8_t pl64[64];
    memset(pl64, 0x3AU, sizeof(pl64));
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 128U, &rh, pl64, raw_dgram, sizeof(raw_dgram), &raw_len, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_raw_frame(&sess, raw_dgram, raw_len));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_session_send_raw_frame(&sess, raw_dgram, raw_len));
    g_bus.pipe_a_to_b.stalled = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&sess, 10U));
    /* Drain queued dgram frame into s_rx (allow_dgram_frames == false): rejected safely via resync
     */
    uint8_t drain_tmp[128];
    size_t dgot = odx_mock_pipe_pop(&g_bus.pipe_a_to_b, drain_tmp, sizeof(drain_tmp));
    if (dgot > 0U) {
        (void)odx_session_feed(&s_rx, drain_tmp, dgot);
        TEST_ASSERT_GREATER_THAN_UINT64(0ULL, odx_session_stats(&s_rx)->resync_bytes);
    }
    uint8_t blob_data[300];
    for (size_t i = 0U; i < sizeof(blob_data); ++i) {
        blob_data[i] = (uint8_t)i;
    }
    odx_blob_tx_t btx;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED, odx_blob_tx_init(&btx, &sess, 1U, blob_data, sizeof(blob_data), 93U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_init(&btx, &sess, 1U, blob_data, sizeof(blob_data), 92U));
    TEST_ASSERT_EQUAL_UINT16(92U, btx.chunk_size); /* 128 - 28 - 8 */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_send_start(&btx, NULL));
    while (btx.offset < btx.total_size) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_send_next_chunk(&btx, NULL));
    }
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_send_finish(&btx, NULL));
    uint8_t pbuf[512];
    size_t got = 0U;
    while ((got = odx_mock_pipe_pop(&g_bus.pipe_a_to_b, pbuf, sizeof(pbuf))) > 0U) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s_rx, pbuf, got));
    }
    while ((got = odx_mock_pipe_pop(&g_bus.pipe_b_to_a, pbuf, sizeof(pbuf))) > 0U) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&sess, pbuf, got));
    }
    TEST_ASSERT_EQUAL_UINT32(sizeof(blob_data), g_app.blob_done_size);
    /* 4. Paginated browse at 128B Unified pipe across 12 entries */
    uint8_t n_dtx[256], n_rx[512], n_tx[256], h_dtx[256], h_rx[512], h_tx[256];
    odx_link_entry_t n_ent[16], h_ent[16];
    odx_link_cfg_t nc, hc;
    odx_link_cfg_init(&nc, 1U, 0x10U);
    nc.pipe_io = &g_bus.pipe_io_a;
    nc.pipe_io_ctx = &g_bus.ctx_a;
    nc.dgram_tx_buf = n_dtx;
    nc.dgram_tx_buf_cap = sizeof(n_dtx);
    nc.pipe_rx_buf = n_rx;
    nc.pipe_rx_buf_cap = sizeof(n_rx);
    nc.pipe_tx_buf = n_tx;
    nc.pipe_tx_buf_cap = sizeof(n_tx);
    nc.pipe_max_frame = 128U;
    nc.entries = n_ent;
    nc.entries_cap = 16U;
    odx_link_cfg_init(&hc, 2U, 0x20U);
    hc.pipe_io = &g_bus.pipe_io_b;
    hc.pipe_io_ctx = &g_bus.ctx_b;
    hc.dgram_tx_buf = h_dtx;
    hc.dgram_tx_buf_cap = sizeof(h_dtx);
    hc.pipe_rx_buf = h_rx;
    hc.pipe_rx_buf_cap = sizeof(h_rx);
    hc.pipe_tx_buf = h_tx;
    hc.pipe_tx_buf_cap = sizeof(h_tx);
    hc.pipe_max_frame = 128U;
    hc.entries = h_ent;
    hc.entries_cap = 16U;
    odx_link_t ln, lh;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&ln, &nc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lh, &hc));
    uint32_t vals[12] = {0};
    for (uint16_t i = 0U; i < 12U; ++i) {
        char nm[16];
        nm[0] = 'p';
        nm[1] = (char)('a' + i);
        nm[2] = '\0';
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_u32(&ln, (uint16_t)(i + 1U), nm, &vals[i], ODX_ACCESS_RW));
    }
    g_app.browse_count = 0U;
    g_app.browse_done = false;
    uint16_t cursor = 0U;
    for (int p = 0; p < 16; ++p) {
        g_app.browse_done = false;
        TEST_ASSERT_EQUAL_INT32(ODX_OK,
                                odx_link_browse_async(&lh, cursor, 500U, on_browse_item, on_browse_done, &g_app));
        pump_links(&ln, &lh, 8);
        TEST_ASSERT_TRUE(g_app.browse_done);
        TEST_ASSERT_EQUAL_INT32(ODX_OK, g_app.browse_status);
        if (g_app.browse_count >= 12U) { break; }
        cursor = g_app.browse_count;
    }
    TEST_ASSERT_EQUAL_UINT16(12U, g_app.browse_count);
    /* Extra edge checks: NULL on_dgram_frame, force_error tx_busy, NULL get_tick_ms, bad cfg */
    sc2.allow_dgram_frames = true;
    sc2.on_dgram_frame = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&s_rx, &sc2));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s_rx, raw_dgram, raw_len));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_send_raw_frame(&sess, NULL, 32U));
    g_bus.pipe_a_to_b.stalled = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_raw_frame(&sess, raw_dgram, raw_len));
    g_bus.pipe_a_to_b.force_error = (int32_t)ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_session_send_raw_frame(&sess, raw_dgram, raw_len));
    g_bus.pipe_a_to_b.force_error = 0;
    g_bus.pipe_a_to_b.stalled = false;
    odx_pipe_io_t nclk_io = {g_bus.pipe_io_a.send_bytes, NULL, NULL};
    odx_link_cfg_t lc_min;
    odx_link_cfg_init(&lc_min, 1U, 0x99U);
    lc_min.pipe_io = &nclk_io;
    lc_min.pipe_io_ctx = &g_bus.ctx_a;
    lc_min.pipe_rx_buf = n_rx;
    lc_min.pipe_rx_buf_cap = sizeof(n_rx);
    lc_min.pipe_tx_buf = n_tx;
    lc_min.pipe_tx_buf_cap = sizeof(n_tx);
    lc_min.pipe_max_frame = 128U;
    odx_link_t lt;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lt, &lc_min));
    lc_min.pipe_max_frame = 32U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_init(&lt, &lc_min));
    lc_min.pipe_max_frame = 256U;
    lc_min.dgram_tx_buf = n_dtx;
    lc_min.dgram_tx_buf_cap = 32U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_link_init(&lt, &lc_min));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_unified_pipe_resync_and_sbo_stream);
    RUN_TEST(test_adaptive_max_frame_bounds_frag_blob_and_browse);
    return UNITY_END();
}
