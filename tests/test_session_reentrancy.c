/* SPDX-License-Identifier: Apache-2.0 */
#include <string.h>

#include "mock_io.h"
#include "unity.h"

typedef struct {
    odx_session_t *sess;
    odx_link_t *link;
    odx_status_t reent_tx_st;
    uint32_t schema_calls;
    uint32_t err_calls;
    odx_status_t last_err;
    bool feed_on_err;
    bool reinit_on_err;
    odx_session_cfg_t reinit_cfg;
    uint8_t extra_frame[128];
    uint16_t extra_len;
    bool inject_on_prepare;
    uint16_t order[8];
    uint32_t order_cnt;
    bool fail_reader;
    uint32_t browse_items;
    bool browse_done;
    bool hello_done;
    odx_link_hello_info_t hello_info;
    bool xfer_done;
    odx_status_t xfer_st;
    uint32_t sink_crc;
    uint32_t sink_commit_crc;
    bool sink_ok;
} reent_ctx_t;

static odx_mock_bus_t g_bus;
static reent_ctx_t g_rc;

void setUp(void) { memset(&g_rc, 0, sizeof(g_rc)); }
void tearDown(void) {}

static int32_t reent_reader_cb(void *ctx, uint32_t off, uint8_t *dst, uint16_t len) {
    reent_ctx_t *rc = (reent_ctx_t *)ctx;
    if (rc->fail_reader) { return (int32_t)ODX_ERR_IO; }
    if ((off == 0U) && (rc->sess != NULL)) { rc->reent_tx_st = odx_session_send_heartbeat(rc->sess, NULL); }
    for (uint16_t i = 0U; i < len; ++i) {
        dst[i] = (uint8_t)(((off + (uint32_t)i) * 31U + 7U) & 0xFFU);
    }
    return (int32_t)len;
}

static odx_status_t reent_schema_read_cb(void *ctx, uint16_t sid, uint8_t *out, uint16_t *out_len) {
    (void)sid;
    reent_ctx_t *rc = (reent_ctx_t *)ctx;
    rc->schema_calls++;
    rc->reent_tx_st = odx_session_send_heartbeat(rc->sess, NULL);
    if (*out_len < 2U) { return ODX_ERR_BUFFER_TOO_SMALL; }
    out[0] = 0x01U;
    *out_len = 1U;
    return ODX_OK;
}

static odx_status_t dummy_link_cmd(void *ctx, int64_t arg) {
    (void)ctx;
    (void)arg;
    return ODX_OK;
}

static odx_status_t reent_cmd_exec_cb(void *ctx, uint16_t cmd_id, const uint8_t *p, uint16_t l) {
    (void)p;
    (void)l;
    reent_ctx_t *rc = (reent_ctx_t *)ctx;
    if (rc->order_cnt < 8U) { rc->order[rc->order_cnt++] = cmd_id; }
    return ODX_OK;
}

static odx_status_t reent_cmd_prepare_cb(void *ctx, uint16_t cmd_id, const uint8_t *p, uint16_t l) {
    (void)p;
    (void)l;
    reent_ctx_t *rc = (reent_ctx_t *)ctx;
    if (rc->order_cnt < 8U) { rc->order[rc->order_cnt++] = cmd_id; }
    if (rc->inject_on_prepare) {
        rc->inject_on_prepare = false;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(rc->sess, rc->extra_frame, rc->extra_len));
    }
    return ODX_OK;
}

static void reent_on_comm_error(void *ctx, odx_status_t err, const odx_hdr_t *hdr) {
    (void)hdr;
    reent_ctx_t *rc = (reent_ctx_t *)ctx;
    rc->err_calls++;
    rc->last_err = err;
    if (rc->feed_on_err) {
        rc->feed_on_err = false;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(rc->sess, rc->extra_frame, rc->extra_len));
    }
    if (rc->reinit_on_err) {
        rc->reinit_on_err = false;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(rc->sess, &rc->reinit_cfg));
    }
}

static void reent_on_xfer_done(void *ctx, const odx_cmd_result_t *res) {
    reent_ctx_t *rc = (reent_ctx_t *)ctx;
    rc->xfer_done = true;
    rc->xfer_st = res->status;
}

static odx_status_t reent_sink_chunk(void *ctx, uint16_t id, uint32_t off, const uint8_t *d, uint16_t l) {
    (void)id;
    (void)off;
    reent_ctx_t *rc = (reent_ctx_t *)ctx;
    rc->sink_crc = odx_crc32c_update(rc->sink_crc, d, l);
    return ODX_OK;
}

static odx_status_t reent_sink_commit(void *ctx, uint16_t id, uint32_t sz, uint32_t crc) {
    (void)id;
    (void)sz;
    reent_ctx_t *rc = (reent_ctx_t *)ctx;
    rc->sink_commit_crc = crc;
    rc->sink_ok = (odx_crc32c_finalize(rc->sink_crc) == crc);
    return rc->sink_ok ? ODX_OK : ODX_ERR_BLOB_CRC;
}

static void reent_on_bitem(void *ctx, const odx_link_remote_item_t *it) {
    (void)it;
    reent_ctx_t *rc = (reent_ctx_t *)ctx;
    rc->browse_items++;
    if ((rc->browse_items == 1U) && (rc->extra_len > 0U)) {
        uint16_t elen = rc->extra_len;
        rc->extra_len = 0U;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(rc->link, rc->extra_frame, elen));
    }
}

static void reent_on_bdone(void *ctx, odx_status_t st, uint16_t total, uint16_t next) {
    (void)total;
    (void)next;
    reent_ctx_t *rc = (reent_ctx_t *)ctx;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, st);
    rc->browse_done = true;
}

static void reent_on_hello(void *ctx, odx_status_t st, const odx_link_hello_info_t *info) {
    reent_ctx_t *rc = (reent_ctx_t *)ctx;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, st);
    rc->hello_done = true;
    if (info != NULL) { rc->hello_info = *info; }
}

static void pump_links(odx_link_t *a, odx_link_t *b, uint32_t rounds) {
    uint8_t tmp[512];
    for (uint32_t i = 0U; i < rounds; ++i) {
        odx_mock_bus_advance_ms(&g_bus, 1U);
        (void)odx_link_poll(a, g_bus.now_ms);
        (void)odx_link_poll(b, g_bus.now_ms);
        size_t n1 = odx_mock_pipe_pop(&g_bus.pipe_a_to_b, tmp, sizeof(tmp));
        if (n1 > 0U) { TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(b, tmp, n1)); }
        size_t n2 = odx_mock_pipe_pop(&g_bus.pipe_b_to_a, tmp, sizeof(tmp));
        if (n2 > 0U) { TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(a, tmp, n2)); }
    }
}

static void test_tx_building_guard_and_cancel_paths(void) {
    odx_mock_bus_init(&g_bus, false);
    static odx_link_t node;
    static odx_link_t host;
    static uint8_t n_rx[256], n_tx[128], h_rx[256], h_tx[128], sink_rx[256];
    static odx_link_entry_t n_ent[4], h_ent[4];

    odx_link_cfg_t nc;
    odx_link_cfg_init(&nc, 1U, 0x10101010U);
    nc.pipe_io = &g_bus.pipe_io_a;
    nc.pipe_io_ctx = &g_bus.ctx_a;
    nc.pipe_rx_buf = n_rx;
    nc.pipe_rx_buf_cap = sizeof(n_rx);
    nc.pipe_tx_buf = n_tx;
    nc.pipe_tx_buf_cap = sizeof(n_tx);
    nc.entries = n_ent;
    nc.entries_cap = 4U;
    nc.expected_node_id = 2U;
    nc.pipe_max_frame = 128U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&node, &nc));

    odx_link_cfg_t hc;
    odx_link_cfg_init(&hc, 2U, 0x20202020U);
    hc.pipe_io = &g_bus.pipe_io_b;
    hc.pipe_io_ctx = &g_bus.ctx_b;
    hc.pipe_rx_buf = h_rx;
    hc.pipe_rx_buf_cap = sizeof(h_rx);
    hc.pipe_tx_buf = h_tx;
    hc.pipe_tx_buf_cap = sizeof(h_tx);
    hc.entries = h_ent;
    hc.entries_cap = 4U;
    hc.expected_node_id = 1U;
    hc.pipe_max_frame = 128U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&host, &hc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_buf_bind(&node, 1U, "b", sink_rx, sizeof(sink_rx), ODX_RW, NULL, NULL));

    /* Reentrant send inside reader() returns ODX_ERR_TX_BUSY and never overflows tx_buf_cap */
    g_rc.sess = &host.session;
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_send_buf_reader(&host, 1U, 64U, reent_reader_cb, &g_rc, ODX_QOS_BULK, reent_on_xfer_done, &g_rc));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, g_rc.reent_tx_st);
    TEST_ASSERT_FALSE(host.session.tx_building);
    pump_links(&node, &host, 8U);
    TEST_ASSERT_TRUE(g_rc.xfer_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_rc.xfer_st);

    /* Reader failure cancels tx_building so subsequent heartbeat succeeds */
    g_rc.fail_reader = true;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO,
                            odx_send_buf_reader(&host, 1U, 64U, reent_reader_cb, &g_rc, ODX_QOS_BULK, NULL, NULL));
    TEST_ASSERT_FALSE(host.session.tx_building);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_heartbeat(&host.session, NULL));

    /* Reentrant send inside on_schema_read() returns ODX_ERR_TX_BUSY without corrupting slot */
    odx_app_callbacks_t scbs;
    memset(&scbs, 0, sizeof(scbs));
    scbs.on_schema_read = reent_schema_read_cb;
    uint8_t s_rx[256], s_tx[128];
    odx_session_t srv;
    odx_session_cfg_t scfg = {&g_bus.pipe_io_a,
                              &g_bus.ctx_a,
                              &scbs,
                              &g_rc,
                              s_rx,
                              sizeof(s_rx),
                              s_tx,
                              sizeof(s_tx),
                              1U,
                              0x11112222U,
                              2U,
                              500U,
                              0U,
                              0U,
                              0U,
                              128U,
                              false,
                              NULL,
                              0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&srv, &scfg));
    g_rc.sess = &srv;
    g_rc.reent_tx_st = ODX_OK;
    uint8_t req_f[64];
    uint16_t rlen = 0U;
    odx_hdr_t rh = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_SCHEMA_REQ, 2U, ODX_FLAG_NONE, 0x22221111U, 10U, 5U, 1U, 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_PIPE, 128U, &rh, NULL, req_f, sizeof(req_f), &rlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&srv, req_f, rlen));
    TEST_ASSERT_EQUAL_UINT32(1U, g_rc.schema_calls);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, g_rc.reent_tx_st);
    TEST_ASSERT_FALSE(srv.tx_building);
}

static void test_rx_parsing_loopback_fifo_and_bad_crc_reentrancy(void) {
    odx_mock_bus_init(&g_bus, false);
    odx_app_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_cmd_exec = reent_cmd_exec_cb;
    cbs.on_cmd_prepare = reent_cmd_prepare_cb;
    cbs.on_comm_error = reent_on_comm_error;
    uint8_t rx[256], tx[128];
    odx_session_t srv;
    odx_session_cfg_t cfg = {&g_bus.pipe_io_a,
                             &g_bus.ctx_a,
                             &cbs,
                             &g_rc,
                             rx,
                             sizeof(rx),
                             tx,
                             sizeof(tx),
                             1U,
                             0xAAAA0001U,
                             2U,
                             500U,
                             0U,
                             0U,
                             0U,
                             128U,
                             false,
                             NULL,
                             0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&srv, &cfg));
    g_rc.sess = &srv;

    uint8_t coal[128];
    uint16_t l1 = 0U, l2 = 0U;
    odx_hdr_t h1 = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_CMD_PREPARE, 2U, ODX_FLAG_NONE, 0xBBBB0001U, 1U, 1U, 11U, 0U};
    odx_hdr_t h2 = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_CMD_EXEC, 2U, ODX_FLAG_NONE, 0xBBBB0001U, 2U, 2U, 22U, 0U};
    odx_hdr_t h3 = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_CMD_EXEC, 2U, ODX_FLAG_NONE, 0xBBBB0001U, 3U, 3U, 33U, 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 128U, &h1, NULL, coal, 64U, &l1, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 128U, &h2, NULL, coal + l1, 64U, &l2, NULL));
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 128U, &h3, NULL, g_rc.extra_frame, 128U, &g_rc.extra_len, NULL));
    g_rc.inject_on_prepare = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&srv, coal, (size_t)(l1 + l2)));
    TEST_ASSERT_EQUAL_UINT32(3U, g_rc.order_cnt);
    TEST_ASSERT_EQUAL_UINT16(11U, g_rc.order[0]);
    TEST_ASSERT_EQUAL_UINT16(22U, g_rc.order[1]);
    TEST_ASSERT_EQUAL_UINT16(33U, g_rc.order[2]);
    TEST_ASSERT_FALSE(srv.rx_parsing);

    /* Bad CRC frame with reentrant feed inside on_comm_error: no rx_count underflow */
    uint8_t bad_crc[64];
    uint16_t blen = 0U;
    h2.seq_or_req_id = 4U;
    h2.schema_or_cmd = 44U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 128U, &h2, NULL, bad_crc, 64U, &blen, NULL));
    bad_crc[blen - 1U] ^= 0xFFU;
    odx_hdr_t h4 = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_CMD_EXEC, 2U, ODX_FLAG_NONE, 0xBBBB0001U, 5U, 4U, 55U, 0U};
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 128U, &h4, NULL, g_rc.extra_frame, 128U, &g_rc.extra_len, NULL));
    g_rc.feed_on_err = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&srv, bad_crc, blen));
    TEST_ASSERT_EQUAL_UINT32(4U, g_rc.order_cnt);
    TEST_ASSERT_EQUAL_UINT16(55U, g_rc.order[3]);
    TEST_ASSERT_EQUAL_UINT64(0ULL, srv.rx_count);

    /* Reinitializing session inside on_comm_error exits cleanly without corrupting new state */
    g_rc.reinit_on_err = true;
    g_rc.reinit_cfg = cfg;
    g_rc.reinit_cfg.boot_id = 0xAAAA0002U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&srv, bad_crc, blen));
    TEST_ASSERT_EQUAL_UINT32(0xAAAA0002U, srv.cfg.boot_id);
    TEST_ASSERT_EQUAL_UINT64(0ULL, srv.rx_count);
    TEST_ASSERT_FALSE(srv.rx_parsing);
}

static void test_reader_crc_rollback_and_partial_hello_tx_busy(void) {
    odx_mock_bus_init(&g_bus, false);
    static odx_link_t node;
    static odx_link_t host;
    static uint8_t n_rx[512], n_tx[256], h_rx[512], h_tx[256];
    static odx_link_entry_t n_ent[4], h_ent[4];

    odx_link_cfg_t nc;
    odx_link_cfg_init(&nc, 1U, 0x11110001U);
    nc.pipe_io = &g_bus.pipe_io_a;
    nc.pipe_io_ctx = &g_bus.ctx_a;
    nc.pipe_rx_buf = n_rx;
    nc.pipe_rx_buf_cap = sizeof(n_rx);
    nc.pipe_tx_buf = n_tx;
    nc.pipe_tx_buf_cap = sizeof(n_tx);
    nc.entries = n_ent;
    nc.entries_cap = 4U;
    nc.expected_node_id = 2U;
    nc.pipe_max_frame = 256U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&node, &nc));

    odx_link_cfg_t hc;
    odx_link_cfg_init(&hc, 2U, 0x22220002U);
    hc.pipe_io = &g_bus.pipe_io_b;
    hc.pipe_io_ctx = &g_bus.ctx_b;
    hc.pipe_rx_buf = h_rx;
    hc.pipe_rx_buf_cap = sizeof(h_rx);
    hc.pipe_tx_buf = h_tx;
    hc.pipe_tx_buf_cap = sizeof(h_tx);
    hc.entries = h_ent;
    hc.entries_cap = 4U;
    hc.expected_node_id = 1U;
    hc.pipe_max_frame = 256U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&host, &hc));

    /* Partial tx_buf (< 90B free) on SCHEMA_REQ(HELLO): no false NACK_SCHEMA_UNKNOWN */
    g_bus.pipe_a_to_b.stalled = true;
    uint8_t fill_pl[172];
    memset(fill_pl, 0x41U, sizeof(fill_pl));
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_session_send_frame(&node.session, ODX_MSG_ACK, ODX_FLAG_IS_RESPONSE, 1U, 1U, 1U,
                                                   fill_pl, sizeof(fill_pl))); /* 24 + 172 + 4 = 200 -> 56 B free */
    uint8_t hreq[64];
    uint16_t hrlen = 0U;
    odx_hdr_t hh = {ODX_FRAME_MAGIC,
                    ODX_PROTO_VERSION,
                    ODX_MSG_SCHEMA_REQ,
                    2U,
                    ODX_FLAG_NONE,
                    0x22220002U,
                    5U,
                    1U,
                    ODX_LINK_SYS_HELLO,
                    0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 256U, &hh, NULL, hreq, 64U, &hrlen, NULL));
    uint64_t busy0 = node.session.stats.tx_busy;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&node, hreq, hrlen));
    TEST_ASSERT_EQUAL_UINT64(busy0 + 1ULL, node.session.stats.tx_busy);
    TEST_ASSERT_EQUAL_UINT64(200ULL, node.session.tx_count);
    TEST_ASSERT_FALSE(node.session.tx_building);

    g_bus.pipe_a_to_b.stalled = false;
    pump_links(&node, &host, 4U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&host, 500U, reent_on_hello, &g_rc));
    pump_links(&node, &host, 6U);
    TEST_ASSERT_TRUE(g_rc.hello_done);
    TEST_ASSERT_EQUAL_UINT16(256U, g_rc.hello_info.peer_pipe_max_frame);

    /* Reader + total_crc rollback on transient ODX_ERR_TX_BUSY in xfer_poll */
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_blob_bind_sink(&node, 2U, "sk", ODX_RW, reent_sink_chunk, reent_sink_commit, NULL, &g_rc));
    g_rc.sink_crc = odx_crc32c_init();
    g_rc.sess = NULL;
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_send_buf_reader(&host, 2U, 450U, reent_reader_cb, &g_rc, ODX_QOS_BULK, reent_on_xfer_done, &g_rc));
    pump_links(&node, &host, 1U); /* BLOB_START + ACK -> wait_start_ack = false, offset = 0 */
    g_bus.pipe_b_to_a.force_error = (int32_t)ODX_ERR_TX_BUSY;
    pump_links(&node, &host, 1U); /* Chunk 1 fails with ODX_ERR_TX_BUSY -> must rollback total_crc */
    g_bus.pipe_b_to_a.force_error = 0;
    pump_links(&node, &host, 16U);
    TEST_ASSERT_TRUE(g_rc.xfer_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_rc.xfer_st);
    TEST_ASSERT_TRUE(g_rc.sink_ok);

    /* Reentrant feed during browse_async on_item callback */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&node, 3U, "c", dummy_link_cmd, NULL, ODX_RW));
    g_rc.link = &host;
    odx_hdr_t ch = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_HEARTBEAT, 1U, ODX_FLAG_NONE, 0x11110001U, 99U, 5U, 0U, 0U};
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 256U, &ch, NULL, g_rc.extra_frame, 128U, &g_rc.extra_len, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&host, 0U, 500U, reent_on_bitem, reent_on_bdone, &g_rc));
    pump_links(&node, &host, 8U);
    TEST_ASSERT_TRUE(g_rc.browse_done);
    TEST_ASSERT_EQUAL_UINT32(2U, g_rc.browse_items);
}

typedef struct {
    odx_session_t *sess;
    bool inject_b;
    uint8_t sent_bytes[128];
    size_t sent_len;
} commit_rb_ctx_t;

static int32_t commit_rb_send_bytes(void *ctx, const uint8_t *data, uint16_t len) {
    commit_rb_ctx_t *c = (commit_rb_ctx_t *)ctx;
    if (c->inject_b) {
        c->inject_b = false;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_heartbeat(c->sess, NULL));
        return (int32_t)ODX_ERR_IO;
    }
    memcpy(c->sent_bytes + c->sent_len, data, len);
    c->sent_len += len;
    return (int32_t)len;
}

static void test_tx_commit_rollback_preserves_reentrant_frame_b(void) {
    uint8_t rx[256], tx[256];
    odx_session_t s;
    commit_rb_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.sess = &s;
    ctx.inject_b = true;
    odx_pipe_io_t io = {commit_rb_send_bytes, NULL, NULL};
    odx_session_cfg_t cfg = {&io, &ctx, NULL, NULL, rx, sizeof(rx), tx,    sizeof(tx), 1U, 0x12345678U,
                             2U,  500U, 0U,   0U,   0U, 128U,       false, NULL,       0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&s, &cfg));
    uint8_t pl[4] = {0x43U, 1U, 2U, 3U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_session_send_cmd_exec(&s, 7U, pl, sizeof(pl), NULL));
    TEST_ASSERT_EQUAL_UINT64(ODX_ENVELOPE_OVERHEAD, s.tx_count);
    TEST_ASSERT_EQUAL_UINT64(0ULL, s.tx_off);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&s, 10U));
    TEST_ASSERT_EQUAL_UINT64(0ULL, s.tx_count);
    TEST_ASSERT_EQUAL_UINT64(ODX_ENVELOPE_OVERHEAD, ctx.sent_len);
    odx_hdr_t out_h;
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_validate(ODX_CHANNEL_PIPE, 128U, ctx.sent_bytes, (uint16_t)ctx.sent_len, &out_h, NULL, NULL));
    TEST_ASSERT_EQUAL_UINT8(ODX_MSG_HEARTBEAT, out_h.msg_type);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_tx_building_guard_and_cancel_paths);
    RUN_TEST(test_rx_parsing_loopback_fifo_and_bad_crc_reentrancy);
    RUN_TEST(test_reader_crc_rollback_and_partial_hello_tx_busy);
    RUN_TEST(test_tx_commit_rollback_preserves_reentrant_frame_b);
    return UNITY_END();
}
