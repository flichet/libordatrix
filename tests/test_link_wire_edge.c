/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include <float.h>
#include <limits.h>
#include <string.h>
#include "mock_io.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/ordatrix.h"

typedef struct {
    odx_status_t reject_write;
    uint32_t stream_calls;
    uint32_t log_calls;
    uint32_t reboot_calls;
    uint32_t err_calls;
    odx_status_t last_err;
} edge_cap_t;

typedef struct {
    bool done;
    odx_cmd_result_t res;
} edge_cmd_w_t;

typedef struct {
    bool done;
    odx_status_t st;
    uint16_t id;
    odx_link_val_t val;
} edge_pget_w_t;

typedef struct {
    bool done;
    odx_status_t st;
} edge_req_w_t;

static odx_mock_bus_t g_bus;

static odx_link_t g_node;

static odx_link_t g_host;

static edge_cap_t g_ncap;

static edge_cap_t g_hcap;

static uint8_t g_nutx[ODX_DEFAULT_FRAME_SIZE];

static uint8_t g_ntrx[4096];

static uint8_t g_nttx[4096];

static odx_link_entry_t g_nents[16];

static odx_link_rx_sample_t g_nrxc[8];

static uint8_t g_hutx[ODX_DEFAULT_FRAME_SIZE];

static uint8_t g_htrx[4096];

static uint8_t g_httx[4096];

static odx_link_entry_t g_hents[8];

static odx_link_rx_sample_t g_hrxc[16];

static odx_status_t on_pw(void *ctx, uint16_t id, const odx_link_val_t *v) {
    (void)id;
    (void)v;
    return ((edge_cap_t *)ctx)->reject_write;
}

static void on_st(void *ctx, uint16_t id, uint32_t t, const odx_link_val_t *v) {
    (void)id;
    (void)t;
    (void)v;
    ((edge_cap_t *)ctx)->stream_calls++;
}

static void on_lg(void *ctx, odx_log_level_t l, uint32_t t, const char *s) {
    (void)l;
    (void)t;
    (void)s;
    ((edge_cap_t *)ctx)->log_calls++;
}

static void on_rb(void *ctx, uint16_t n, uint32_t o, uint32_t nb) {
    (void)n;
    (void)o;
    (void)nb;
    ((edge_cap_t *)ctx)->reboot_calls++;
}

static void on_er(void *ctx, odx_status_t e, const odx_hdr_t *h) {
    (void)h;
    edge_cap_t *c = (edge_cap_t *)ctx;
    c->err_calls++;
    c->last_err = e;
}

static void on_cdone(void *ctx, const odx_cmd_result_t *r) {
    edge_cmd_w_t *w = (edge_cmd_w_t *)ctx;
    w->done = true;
    w->res = *r;
}

static void on_pgdone(void *ctx, odx_status_t st, uint16_t pid, const odx_link_val_t *v) {
    edge_pget_w_t *w = (edge_pget_w_t *)ctx;
    w->done = true;
    w->st = st;
    w->id = pid;
    if (v != NULL) { w->val = *v; }
}

static void on_hdone(void *ctx, odx_status_t st, const odx_link_hello_info_t *info) {
    (void)info;
    edge_req_w_t *w = (edge_req_w_t *)ctx;
    w->done = true;
    w->st = st;
}

static void on_bdone(void *ctx, odx_status_t st, uint16_t tot, uint16_t nxt) {
    (void)tot;
    (void)nxt;
    edge_req_w_t *w = (edge_req_w_t *)ctx;
    w->done = true;
    w->st = st;
}

static uint32_t g_cmd_cnt;

static odx_status_t cnt_cmd(void *ctx, int64_t arg) {
    (void)ctx;
    (void)arg;
    g_cmd_cnt++;
    return ODX_OK;
}

static void pump(void) {
    uint8_t ub[ODX_DEFAULT_FRAME_SIZE + 16U];
    uint16_t ul = 0U;
    uint8_t tb[4096];
    for (int i = 0; i < 16; ++i) {
        bool p = false;
        while (odx_mock_dgram_pop(&g_bus.dgram_a_to_b, ub, &ul)) {
            (void)odx_link_feed_dgram(&g_host, ub, ul, g_bus.now_ms);
            p = true;
        }
        while (odx_mock_dgram_pop(&g_bus.dgram_b_to_a, ub, &ul)) {
            (void)odx_link_feed_dgram(&g_node, ub, ul, g_bus.now_ms);
            p = true;
        }
        size_t n1 = odx_mock_pipe_pop(&g_bus.pipe_a_to_b, tb, sizeof(tb));
        if (n1 > 0U) {
            (void)odx_link_feed_bytes(&g_host, tb, n1);
            p = true;
        }
        size_t n2 = odx_mock_pipe_pop(&g_bus.pipe_b_to_a, tb, sizeof(tb));
        if (n2 > 0U) {
            (void)odx_link_feed_bytes(&g_node, tb, n2);
            p = true;
        }
        (void)odx_link_poll(&g_node, g_bus.now_ms);
        (void)odx_link_poll(&g_host, g_bus.now_ms);
        if (!p) { break; }
    }
}

static const odx_link_callbacks_t k_cbs = {on_pw, NULL, on_st, on_lg, NULL, on_rb, on_er};

void setUp(void) {
    odx_mock_bus_init(&g_bus, false);
    memset(&g_ncap, 0, sizeof(g_ncap));
    memset(&g_hcap, 0, sizeof(g_hcap));
    g_cmd_cnt = 0U;
    odx_link_cfg_t nc = {&g_bus.dgram_io_a,
                         &g_bus.ctx_a,
                         &g_bus.pipe_io_a,
                         &g_bus.ctx_a,
                         g_nutx,
                         sizeof(g_nutx),
                         g_ntrx,
                         sizeof(g_ntrx),
                         g_nttx,
                         sizeof(g_nttx),
                         g_nents,
                         16U,
                         g_nrxc,
                         8U,
                         &k_cbs,
                         &g_ncap,
                         1U,
                         0x11110001U,
                         2U,
                         51001U,
                         0U,
                         0U,
                         500U,
                         0U,
                         0U,
                         200U,
                         500U,
                         0U,
                         0U,
                         NULL,
                         NULL,
                         ODX_CRC32C,
                         false,
                         0U};
    odx_link_cfg_t hc = {&g_bus.dgram_io_b,
                         &g_bus.ctx_b,
                         &g_bus.pipe_io_b,
                         &g_bus.ctx_b,
                         g_hutx,
                         sizeof(g_hutx),
                         g_htrx,
                         sizeof(g_htrx),
                         g_httx,
                         sizeof(g_httx),
                         g_hents,
                         8U,
                         g_hrxc,
                         16U,
                         &k_cbs,
                         &g_hcap,
                         2U,
                         0x22220002U,
                         1U,
                         52002U,
                         0U,
                         0U,
                         500U,
                         0U,
                         0U,
                         200U,
                         500U,
                         0U,
                         0U,
                         NULL,
                         NULL,
                         ODX_CRC32C,
                         false,
                         0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_node, &nc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_host, &hc));
}

void tearDown(void) {}

void test_init_guards_stage_cancel_timeout_and_wire_fuzz(void) {
    /* Null / bad node_id / boot_id / DGRAM-only & PIPE-only & duplicate IDs */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_init(NULL, NULL));
    odx_link_t tmp;
    odx_link_cfg_t bad = g_node.cfg;
    bad.entries_cap = 1U;
    bad.entries = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_init(&tmp, &bad));
    bad = g_node.cfg;
    bad.node_id = ODX_NODE_ID_ANY;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_NODE_ID, odx_link_init(&tmp, &bad));
    bad = g_node.cfg;
    bad.boot_id = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_BOOT_ID, odx_link_init(&tmp, &bad));

    odx_link_t pipe_only;
    odx_link_cfg_t tc = {NULL,
                         NULL,
                         &g_bus.pipe_io_a,
                         &g_bus.ctx_a,
                         NULL,
                         0U,
                         g_ntrx,
                         sizeof(g_ntrx),
                         g_nttx,
                         sizeof(g_nttx),
                         NULL,
                         0U,
                         NULL,
                         0U,
                         NULL,
                         NULL,
                         1U,
                         1U,
                         2U,
                         0U,
                         0U,
                         0U,
                         0U,
                         0U,
                         0U,
                         0U,
                         0U,
                         0U,
                         0U,
                         NULL,
                         NULL,
                         ODX_CRC32C,
                         false,
                         0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&pipe_only, &tc));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_i32(&pipe_only, 1U, 5, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_log(&pipe_only, ODX_LOG_INFO, "x"));

    /* Duplicate ID, oversize name, invalid limits, prepare staging vs cancel & reboot */
    int32_t x = 5;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_i32(&g_node, 10U, "ok", &x, 0, 10, ODX_ACCESS_RW_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_reg_i32(&g_node, 10U, "dup", &x, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(
        ODX_ERR_INVALID_ARG,
        odx_link_param_reg_i32(&g_node, 11U, "name_longer_than_31_characters_now", &x, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_param_bind_i32(&g_node, 11U, "badlim", &x, 10, 0, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&g_node, 20U, "cmd", cnt_cmd, NULL, ODX_ACCESS_RW_SBO));

    /* on_param_write rejection */
    g_ncap.reject_write = ODX_ERR_REJECTED;
    edge_cmd_w_t cw;
    memset(&cw, 0, sizeof(cw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_i32(&g_host, 10U, 7, true, 200U, on_cdone, &cw));
    pump();
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, cw.res.status);
    TEST_ASSERT_EQUAL_INT32(5, x);
    g_ncap.reject_write = ODX_OK;

    /* Prepare manually with reversed CBOR key order {"val": 8, "id": 10}, check x unchanged until
     * cancel */
    uint8_t rev_cbor[32];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, rev_cbor, sizeof(rev_cbor));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "val");
    odx_cbor_enc_int(&enc, 8);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 10U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_prepare(&g_host.session, ODX_LINK_SYS_PARAM_WRITE, rev_cbor,
                                                                 (uint16_t)odx_cbor_enc_size(&enc), NULL));
    pump();
    TEST_ASSERT_TRUE(g_node.staged_param_valid);
    TEST_ASSERT_EQUAL_INT32(5, x); /* Still unchanged before commit */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_cancel(&g_host.session, ODX_LINK_SYS_PARAM_WRITE, NULL));
    pump();
    TEST_ASSERT_FALSE(g_node.staged_param_valid);

    /* Timeout anchor when get_tick_ms == NULL & peer_reboot aborting pending schema req */
    odx_link_t noclk;
    odx_pipe_io_t nclk_io = {g_bus.pipe_io_b.send_bytes, NULL, NULL};
    odx_link_cfg_t nc2 = {NULL,     NULL,
                          &nclk_io, &g_bus.ctx_b,
                          NULL,     0U,
                          g_htrx,   sizeof(g_htrx),
                          g_httx,   sizeof(g_httx),
                          NULL,     0U,
                          NULL,     0U,
                          NULL,     NULL,
                          2U,       0x33330001U,
                          1U,       0U,
                          0U,       0U,
                          0U,       0U,
                          0U,       200U,
                          50U,      0U,
                          0U,       NULL,
                          NULL,     ODX_CRC32C,
                          false,    0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&noclk, &nc2));
    edge_pget_w_t pg;
    memset(&pg, 0, sizeof(pg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&noclk, 10U, 50U, on_pgdone, &pg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&noclk, 0x00100000U)); /* anchors high uptime clock */
    TEST_ASSERT_FALSE(pg.done);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_link_poll(&noclk, 0x00100060U));
    TEST_ASSERT_TRUE(pg.done);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, pg.st);

    /* Concurrent schema req TX_BUSY + peer reboot canceling browse */
    edge_req_w_t bw;
    memset(&bw, 0, sizeof(bw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&noclk, 0U, 500U, NULL, on_bdone, &bw));
    edge_req_w_t hw;
    memset(&hw, 0, sizeof(hw));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_link_hello_req_async(&noclk, 500U, on_hdone, &hw));
    uint8_t hb[ODX_DEFAULT_FRAME_SIZE];
    uint16_t hbl = 0U;
    odx_hdr_t hbh = {ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_HEARTBEAT, 1U, 0U, 111U, 1U, 0U, 0U, 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &hbh, NULL, hb, sizeof(hb), &hbl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&noclk, hb, hbl));
    hbh.boot_id = 222U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &hbh, NULL, hb, sizeof(hb), &hbl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&noclk, hb, hbl));
    TEST_ASSERT_TRUE(bw.done);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_BOOT_ID, bw.st);

    /* Bad DGRAM stream & log payloads ignored safely */
    uint8_t bad_rec[12];
    memset(bad_rec, 0, sizeof(bad_rec));
    odx_le_write_u16(&bad_rec[0], 10U);
    bad_rec[2] = ODX_VAL_BOOL;
    bad_rec[4] = 9U; /* invalid bool > 1 */
    uint8_t dgram_pl[ODX_DEFAULT_MAX_PAYLOAD];
    odx_le_write_u16(&dgram_pl[0], 12U);
    odx_le_write_u16(&dgram_pl[2], 1U);
    odx_le_write_u32(&dgram_pl[4], 0U);
    odx_le_write_u32(&dgram_pl[8], 1U);
    memcpy(&dgram_pl[12], bad_rec, 12U);
    odx_hdr_t uh = {ODX_FRAME_MAGIC,
                    ODX_PROTO_VERSION,
                    ODX_MSG_TELEMETRY_BATCH,
                    1U,
                    0U,
                    0x11110001U,
                    999U,
                    1U,
                    ODX_LINK_SCHEMA_STREAM,
                    24U};
    uint8_t uf[ODX_DEFAULT_FRAME_SIZE];
    uint16_t ufl = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &uh, dgram_pl, uf, sizeof(uf), &ufl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_dgram(&g_host, uf, ufl, 10U));
    TEST_ASSERT_EQUAL_UINT32(0U, g_hcap.stream_calls);

    uint8_t bad_log[6] = {ODX_LOG_INFO, 4U, 'a', '\0', 'b', 'c'};
    odx_le_write_u16(&dgram_pl[0], 6U);
    odx_le_write_u16(&dgram_pl[2], 1U);
    odx_le_write_u32(&dgram_pl[4], 0U);
    odx_le_write_u32(&dgram_pl[8], 2U);
    memcpy(&dgram_pl[12], bad_log, 6U);
    uh.seq_or_req_id = 1000U;
    uh.schema_or_cmd = ODX_LINK_SCHEMA_LOG;
    uh.payload_len = 18U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &uh, dgram_pl, uf, sizeof(uf), &ufl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_dgram(&g_host, uf, ufl, 10U));
    TEST_ASSERT_EQUAL_UINT32(0U, g_hcap.log_calls);

    /* Replayed command frame is idempotent */
    uint8_t cf[ODX_DEFAULT_FRAME_SIZE];
    uint16_t cfl = 0U;
    odx_hdr_t ch = {ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_CMD_EXEC, 2U, 0U, 0x22220002U, 777U, 1U, 20U, 0U};
    /* First arm & test SBO replay */
    (void)ch;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&g_node, 21U, "cmd_exec", cnt_cmd, NULL, ODX_ACCESS_RW));
    ch.schema_or_cmd = 21U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &ch, NULL, cf, sizeof(cf), &cfl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_node, cf, cfl));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_node, cf, cfl));
    TEST_ASSERT_EQUAL_UINT32(1U, g_cmd_cnt);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_init_guards_stage_cancel_timeout_and_wire_fuzz);
    return UNITY_END();
}
