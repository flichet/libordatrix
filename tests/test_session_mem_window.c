/* SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include <string.h>

#include "mock_io.h"
#include "ordatrix/odx_blob.h"
#include "unity.h"

typedef struct {
    uint32_t exec_cnt;
    uint16_t last_cmd;
    uint8_t last_pl[128];
    uint16_t last_pl_len;
    uint32_t blob_bytes;
    uint32_t blob_crc;
    bool blob_done;
} win_srv_t;

static odx_mock_bus_t g_bus;
static win_srv_t g_srv;

static odx_status_t srv_exec_cb(void *ctx, uint16_t cmd_id, const uint8_t *p, uint16_t len) {
    win_srv_t *s = (win_srv_t *)ctx;
    s->exec_cnt++;
    s->last_cmd = cmd_id;
    s->last_pl_len = len;
    if ((len > 0U) && (len <= sizeof(s->last_pl))) { memcpy(s->last_pl, p, len); }
    return ODX_OK;
}

static odx_status_t srv_blob_start(void *ctx, uint16_t bt, uint32_t sz, uint32_t crc) {
    (void)bt;
    (void)sz;
    (void)crc;
    win_srv_t *s = (win_srv_t *)ctx;
    s->blob_bytes = 0U;
    s->blob_crc = odx_crc32c_init();
    s->blob_done = false;
    return ODX_OK;
}

static odx_status_t srv_blob_chunk(void *ctx, uint32_t off, const uint8_t *d, uint16_t len) {
    win_srv_t *s = (win_srv_t *)ctx;
    if (off != s->blob_bytes) { return ODX_ERR_BLOB_OFFSET; }
    s->blob_crc = odx_crc32c_update(s->blob_crc, d, len);
    s->blob_bytes += len;
    return ODX_OK;
}

static odx_status_t srv_blob_finish(void *ctx, uint16_t bt, uint32_t sz, uint32_t crc) {
    (void)bt;
    (void)sz;
    win_srv_t *s = (win_srv_t *)ctx;
    s->blob_done = (odx_crc32c_finalize(s->blob_crc) == crc);
    return s->blob_done ? ODX_OK : ODX_ERR_BLOB_CRC;
}

static void make_cbor_bstr(uint8_t *dst, uint8_t len, uint8_t seed) {
    dst[0] = (uint8_t)(0x40U + len);
    for (uint8_t i = 0U; i < len; ++i) {
        dst[1U + i] = (uint8_t)(seed + i * 13U);
    }
}

static void drain_pipe_7b(odx_session_t *tx, odx_session_t *rx, odx_mock_pipe_t *p, uint32_t step) {
    uint8_t chunk[7];
    uint32_t guard = 0U;
    while (((tx->tx_count > 0U) || (p->count > 0U)) && (guard < 512U)) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(tx, step + guard));
        size_t got = odx_mock_pipe_pop(p, chunk, sizeof(chunk));
        if (got > 0U) { TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(rx, chunk, got)); }
        guard++;
    }
    TEST_ASSERT_EQUAL_UINT64(0ULL, tx->tx_count);
    TEST_ASSERT_EQUAL_UINT64(0ULL, p->count);
}

void setUp(void) {}
void tearDown(void) {}

static void test_footprint_eliminated_frame_buffers(void) {
    printf("sizeof(odx_session_t)=%u sizeof(odx_link_t)=%u\n", (unsigned)sizeof(odx_session_t),
           (unsigned)sizeof(odx_link_t));
    TEST_ASSERT_LESS_THAN_UINT32(2048U, (uint32_t)sizeof(odx_session_t));
    TEST_ASSERT_LESS_THAN_UINT32(3072U, (uint32_t)sizeof(odx_link_t));
}

static void test_sliding_window_compaction_and_resync(void) {
    memset(&g_srv, 0, sizeof(g_srv));
    odx_mock_bus_init(&g_bus, false);
    g_bus.pipe_a_to_b.max_send_chunk = 7U;
    g_bus.pipe_b_to_a.max_send_chunk = 7U;

    static uint8_t n_rx[256];
    static uint8_t n_tx[128];
    static uint8_t h_rx[256];
    static uint8_t h_tx[128];
    odx_app_callbacks_t scbs;
    memset(&scbs, 0, sizeof(scbs));
    scbs.on_cmd_exec = srv_exec_cb;
    scbs.on_blob_start = srv_blob_start;
    scbs.on_blob_chunk = srv_blob_chunk;
    scbs.on_blob_finish = srv_blob_finish;
    odx_app_callbacks_t hcbs;
    memset(&hcbs, 0, sizeof(hcbs));

    odx_session_t node;
    odx_session_t host;
    odx_session_cfg_t nc = {&g_bus.pipe_io_a,
                            &g_bus.ctx_a,
                            &scbs,
                            &g_srv,
                            n_rx,
                            sizeof(n_rx),
                            n_tx,
                            sizeof(n_tx),
                            1U,
                            0x11110001U,
                            2U,
                            500U,
                            0U,
                            0U,
                            0U,
                            128U,
                            false,
                            NULL,
                            0U};
    odx_session_cfg_t hc = {&g_bus.pipe_io_b,
                            &g_bus.ctx_b,
                            &hcbs,
                            NULL,
                            h_rx,
                            sizeof(h_rx),
                            h_tx,
                            sizeof(h_tx),
                            2U,
                            0x22220002U,
                            1U,
                            500U,
                            0U,
                            0U,
                            0U,
                            128U,
                            false,
                            NULL,
                            0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&node, &nc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&host, &hc));

    /* Force TX compaction with tx_off > 0 and tx_count > 0: 41 + 41 + 50 B frames inside 128 B */
    uint8_t pl13[13];
    uint8_t pl22[22];
    make_cbor_bstr(pl13, 12U, 0x10U);
    make_cbor_bstr(pl22, 21U, 0x50U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_exec(&host, 1U, pl13, sizeof(pl13), NULL));
    TEST_ASSERT_EQUAL_UINT64(7U, host.tx_off);
    TEST_ASSERT_EQUAL_UINT64(34U, host.tx_count);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_exec(&host, 2U, pl13, sizeof(pl13), NULL));
    TEST_ASSERT_EQUAL_UINT64(14U, host.tx_off);
    TEST_ASSERT_EQUAL_UINT64(68U, host.tx_count);
    /* Tail free is 128 - (14 + 68) = 46 < 50, while avail is 60 >= 50 -> triggers memmove */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_exec(&host, 3U, pl22, sizeof(pl22), NULL));
    TEST_ASSERT_EQUAL_UINT64(7U, host.tx_off);
    TEST_ASSERT_EQUAL_UINT64(111U, host.tx_count);
    drain_pipe_7b(&host, &node, &g_bus.pipe_b_to_a, 10U);
    drain_pipe_7b(&node, &host, &g_bus.pipe_a_to_b, 20U);
    TEST_ASSERT_EQUAL_UINT32(3U, g_srv.exec_cnt);
    TEST_ASSERT_EQUAL_UINT16(3U, g_srv.last_cmd);
    TEST_ASSERT_EQUAL_MEMORY(pl22, g_srv.last_pl, sizeof(pl22));

    /* Multi-round TX/RX wrap + noise resync + partial feed forcing rx_compact with rx_count > 0 */
    uint8_t var_pl[24];
    for (uint32_t r = 0U; r < 32U; ++r) {
        uint8_t blen = (uint8_t)(4U + (r % 20U));
        make_cbor_bstr(var_pl, blen, (uint8_t)(r * 7U));
        uint8_t noise[5] = {0x4FU, 0x00U, 0x58U, (uint8_t)(r & 0xFFU), 0xAAU};
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&node, noise, sizeof(noise)));
        TEST_ASSERT_EQUAL_INT32(
            ODX_OK, odx_session_send_cmd_exec(&host, (uint16_t)(10U + r), var_pl, (uint16_t)(1U + blen), NULL));
        drain_pipe_7b(&host, &node, &g_bus.pipe_b_to_a, 100U + r * 10U);
        drain_pipe_7b(&node, &host, &g_bus.pipe_a_to_b, 200U + r * 10U);
    }
    TEST_ASSERT_EQUAL_UINT32(35U, g_srv.exec_cnt);
    TEST_ASSERT_TRUE(node.stats.resync_bytes >= 160ULL);

    /* Bip-buffer RX wrap while rx_off > 0 and rx_count > 0:
     * feed 200 garbage bytes + first 20 bytes of fraw in one shot -> rx_off=200, rx_count=20. */
    uint8_t fraw[128];
    uint8_t fpl[98];
    fpl[0] = 0x58U;
    fpl[1] = 96U;
    for (uint8_t i = 0U; i < 96U; ++i) {
        fpl[2U + i] = (uint8_t)(0x99U + i * 13U);
    }
    odx_hdr_t h = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_CMD_EXEC, 2U, ODX_FLAG_NONE, 0x22220002U, 900U, 50U, 0x77U, 98U};
    uint16_t flen = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 128U, &h, fpl, fraw, sizeof(fraw), &flen, NULL));
    uint8_t lead[220];
    memset(lead, 0x33U, 200U);
    memcpy(lead + 200U, fraw, 20U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&node, lead, sizeof(lead)));
    TEST_ASSERT_EQUAL_UINT64(200ULL, node.rx_off);
    TEST_ASSERT_EQUAL_UINT64(20ULL, node.rx_count);
    TEST_ASSERT_EQUAL_MEMORY(fraw, n_rx + node.rx_off, 20U);
    /* Feed remaining 106B + a 28B heartbeat (134B > tail_free=36) to wrap cleanly into Part B */
    uint8_t hb_raw[32];
    uint16_t hb_len = 0U;
    odx_hdr_t hbh = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_HEARTBEAT, 2U, ODX_FLAG_NONE, 0x22220002U, 901U, 51U, 0U, 0U};
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 128U, &hbh, NULL, hb_raw, sizeof(hb_raw), &hb_len, NULL));
    uint8_t tail_feed[160];
    size_t rem_len = (size_t)(flen - 20U);
    memcpy(tail_feed, fraw + 20U, rem_len);
    memcpy(tail_feed + rem_len, hb_raw, hb_len);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&node, tail_feed, rem_len + hb_len));
    drain_pipe_7b(&node, &host, &g_bus.pipe_a_to_b, 450U);
    TEST_ASSERT_EQUAL_UINT64(0ULL, node.rx_off);
    TEST_ASSERT_EQUAL_UINT64(0ULL, node.rx_count);
    TEST_ASSERT_EQUAL_UINT32(36U, g_srv.exec_cnt);
    TEST_ASSERT_EQUAL_UINT16(0x77U, g_srv.last_cmd);
    TEST_ASSERT_EQUAL_MEMORY(fpl, g_srv.last_pl, 98U);

    /* Direct odx_session_send_blob_chunk with 7 B partial send_bytes */
    uint8_t blob_data[160];
    for (size_t i = 0U; i < sizeof(blob_data); ++i) {
        blob_data[i] = (uint8_t)((i * 29U + 5U) & 0xFFU);
    }
    uint32_t bcrc = odx_crc32c(blob_data, sizeof(blob_data));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_blob_start(&host, 0x01U, (uint32_t)sizeof(blob_data), bcrc, NULL));
    drain_pipe_7b(&host, &node, &g_bus.pipe_b_to_a, 500U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_blob_chunk(&host, 0x01U, 0U, blob_data, 80U, NULL));
    drain_pipe_7b(&host, &node, &g_bus.pipe_b_to_a, 600U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_blob_chunk(&host, 0x01U, 80U, blob_data + 80U, 80U, NULL));
    drain_pipe_7b(&host, &node, &g_bus.pipe_b_to_a, 700U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_session_send_blob_finish(&host, 0x01U, (uint32_t)sizeof(blob_data), bcrc, NULL));
    drain_pipe_7b(&host, &node, &g_bus.pipe_b_to_a, 800U);
    drain_pipe_7b(&node, &host, &g_bus.pipe_a_to_b, 900U);
    TEST_ASSERT_TRUE(g_srv.blob_done);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)sizeof(blob_data), g_srv.blob_bytes);
}

typedef struct {
    bool hello_done;
    odx_status_t hello_st;
    bool browse_done;
    uint16_t browse_items;
    uint16_t browse_total;
    uint16_t browse_next;
    bool xfer_done;
    odx_status_t xfer_st;
    bool buf_ready;
    size_t buf_len;
} link_win_st_t;

static link_win_st_t g_lw;

static int32_t pull_pattern_reader(void *ctx, uint32_t off, uint8_t *dst, uint16_t len) {
    (void)ctx;
    for (uint16_t i = 0U; i < len; ++i) {
        dst[i] = (uint8_t)(((off + (uint32_t)i) * 17U + 3U) & 0xFFU);
    }
    return (int32_t)len;
}

static void lw_on_hello(void *ctx, odx_status_t st, const odx_link_hello_info_t *info) {
    (void)ctx;
    (void)info;
    g_lw.hello_done = true;
    g_lw.hello_st = st;
}

static void lw_on_bitem(void *ctx, const odx_link_remote_item_t *it) {
    (void)ctx;
    (void)it;
    g_lw.browse_items++;
}

static void lw_on_bdone(void *ctx, odx_status_t st, uint16_t total, uint16_t next) {
    (void)ctx;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, st);
    g_lw.browse_done = true;
    g_lw.browse_total = total;
    g_lw.browse_next = next;
}

static void lw_on_xfer_done(void *ctx, const odx_cmd_result_t *res) {
    (void)ctx;
    g_lw.xfer_done = true;
    g_lw.xfer_st = res->status;
}

static void lw_on_buf_ready(void *ctx, uint16_t id, const uint8_t *d, size_t len, odx_status_t st) {
    (void)ctx;
    (void)id;
    (void)d;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, st);
    g_lw.buf_ready = true;
    g_lw.buf_len = len;
}

static void pump_links_7b(odx_link_t *a, odx_link_t *b, uint32_t steps) {
    uint8_t tmp[7];
    for (uint32_t i = 0U; i < steps; ++i) {
        odx_mock_bus_advance_ms(&g_bus, 1U);
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(a, g_bus.now_ms));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(b, g_bus.now_ms));
        size_t n1 = odx_mock_pipe_pop(&g_bus.pipe_a_to_b, tmp, sizeof(tmp));
        if (n1 > 0U) { TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(b, tmp, n1)); }
        size_t n2 = odx_mock_pipe_pop(&g_bus.pipe_b_to_a, tmp, sizeof(tmp));
        if (n2 > 0U) { TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(a, tmp, n2)); }
    }
}

static void test_link_reader_and_schema_inplace_7b(void) {
    memset(&g_lw, 0, sizeof(g_lw));
    odx_mock_bus_init(&g_bus, false);
    g_bus.pipe_a_to_b.max_send_chunk = 7U;
    g_bus.pipe_b_to_a.max_send_chunk = 7U;

    static odx_link_t node;
    static odx_link_t host;
    static uint8_t n_prx[256];
    static uint8_t n_ptx[128];
    static uint8_t h_prx[256];
    static uint8_t h_ptx[128];
    static odx_link_entry_t n_ent[4];
    static odx_link_entry_t h_ent[4];
    static uint8_t rx_target[512];

    odx_link_cfg_t nc;
    odx_link_cfg_init(&nc, 1U, 0x11112222U);
    nc.pipe_io = &g_bus.pipe_io_a;
    nc.pipe_io_ctx = &g_bus.ctx_a;
    nc.pipe_rx_buf = n_prx;
    nc.pipe_rx_buf_cap = sizeof(n_prx);
    nc.pipe_tx_buf = n_ptx;
    nc.pipe_tx_buf_cap = sizeof(n_ptx);
    nc.entries = n_ent;
    nc.entries_cap = 4U;
    nc.expected_node_id = 2U;
    nc.pipe_max_frame = 128U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&node, &nc));

    odx_link_cfg_t hc;
    odx_link_cfg_init(&hc, 2U, 0x33334444U);
    hc.pipe_io = &g_bus.pipe_io_b;
    hc.pipe_io_ctx = &g_bus.ctx_b;
    hc.pipe_rx_buf = h_prx;
    hc.pipe_rx_buf_cap = sizeof(h_prx);
    hc.pipe_tx_buf = h_ptx;
    hc.pipe_tx_buf_cap = sizeof(h_ptx);
    hc.entries = h_ent;
    hc.entries_cap = 4U;
    hc.expected_node_id = 1U;
    hc.pipe_max_frame = 128U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&host, &hc));

    int32_t gain = 7;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i32(&node, 1U, "g", &gain, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_buf_bind(&node, 2U, "b", rx_target, sizeof(rx_target), ODX_RW, lw_on_buf_ready, NULL));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&host, 500U, lw_on_hello, NULL));
    pump_links_7b(&node, &host, 60U);
    TEST_ASSERT_TRUE(g_lw.hello_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_lw.hello_st);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&host, 0U, 500U, lw_on_bitem, lw_on_bdone, NULL));
    pump_links_7b(&node, &host, 80U);
    TEST_ASSERT_TRUE(g_lw.browse_done);
    TEST_ASSERT_EQUAL_UINT16(2U, g_lw.browse_total);
    if (g_lw.browse_next < g_lw.browse_total) {
        g_lw.browse_done = false;
        TEST_ASSERT_EQUAL_INT32(ODX_OK,
                                odx_link_browse_async(&host, g_lw.browse_next, 500U, lw_on_bitem, lw_on_bdone, NULL));
        pump_links_7b(&node, &host, 80U);
        TEST_ASSERT_TRUE(g_lw.browse_done);
    }
    TEST_ASSERT_EQUAL_UINT16(2U, g_lw.browse_items);

    /* Single-frame odx_send_buf_reader (80 <= 100) */
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_send_buf_reader(&host, 2U, 80U, pull_pattern_reader, NULL, ODX_QOS_BULK, lw_on_xfer_done, NULL));
    pump_links_7b(&node, &host, 60U);
    TEST_ASSERT_TRUE(g_lw.xfer_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_lw.xfer_st);
    TEST_ASSERT_TRUE(g_lw.buf_ready);
    TEST_ASSERT_EQUAL_UINT64(80ULL, g_lw.buf_len);
    for (uint16_t i = 0U; i < 80U; ++i) {
        TEST_ASSERT_EQUAL_UINT8((uint8_t)((i * 17U + 3U) & 0xFFU), rx_target[i]);
    }

    /* Multi-chunk odx_send_buf_reader (512 > 100) */
    g_lw.xfer_done = false;
    g_lw.buf_ready = false;
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_send_buf_reader(&host, 2U, 512U, pull_pattern_reader, NULL, ODX_QOS_BULK, lw_on_xfer_done, NULL));
    pump_links_7b(&node, &host, 300U);
    TEST_ASSERT_TRUE(g_lw.xfer_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_lw.xfer_st);
    TEST_ASSERT_TRUE(g_lw.buf_ready);
    TEST_ASSERT_EQUAL_UINT64(512ULL, g_lw.buf_len);
    for (uint16_t i = 0U; i < 512U; ++i) {
        TEST_ASSERT_EQUAL_UINT8((uint8_t)((i * 17U + 3U) & 0xFFU), rx_target[i]);
    }
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_footprint_eliminated_frame_buffers);
    RUN_TEST(test_sliding_window_compaction_and_resync);
    RUN_TEST(test_link_reader_and_schema_inplace_7b);
    return UNITY_END();
}
