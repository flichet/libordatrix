/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include <limits.h>
#include <string.h>
#include "mock_io.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/ordatrix.h"

typedef struct {
    odx_status_t reject_write_st;
    uint32_t write_hook_calls;
    uint32_t changed_calls;
    uint16_t last_changed_id;
    uint32_t stream_calls;
    uint16_t stream_ids[16];
    uint32_t stream_ticks[16];
    odx_link_val_t stream_vals[16];
    uint32_t log_calls;
    odx_log_level_t last_log_lvl;
    uint32_t last_log_tick;
    char last_log_msg[ODX_LINK_LOG_MAX_TEXT + 1U];
    uint32_t hello_dgram_calls;
    uint16_t hello_dgram_port;
    uint32_t reboot_calls;
    uint32_t err_calls;
    odx_status_t last_err;
} link_test_cap_t;

typedef struct {
    bool done;
    odx_cmd_result_t res;
} cmd_wait_t;

typedef struct {
    bool done;
    odx_status_t st;
    odx_link_hello_info_t info;
} hello_wait_t;

typedef struct {
    bool done;
    odx_status_t st;
    uint16_t total;
    uint16_t next;
    odx_link_remote_item_t items[80];
    uint16_t count;
} browse_wait_t;

typedef struct {
    uint32_t calls;
    int64_t last_arg;
    odx_status_t ret;
} cmd_fn_cap_t;

static odx_mock_bus_t g_bus;

static odx_link_t g_node;

static odx_link_t g_host;

static link_test_cap_t g_ncap;

static link_test_cap_t g_hcap;

static uint8_t g_n_utx[ODX_DEFAULT_FRAME_SIZE];

static uint8_t g_n_trx[4096];

static uint8_t g_n_ttx[4096];

static odx_link_entry_t g_n_entries[80];

static odx_link_rx_sample_t g_n_rxc[16];

static uint8_t g_h_utx[ODX_DEFAULT_FRAME_SIZE];

static uint8_t g_h_trx[4096];

static uint8_t g_h_ttx[4096];

static odx_link_entry_t g_h_entries[16];

static odx_link_rx_sample_t g_h_rxc[32];

static odx_status_t cb_param_write(void *ctx, uint16_t pid, const odx_link_val_t *v) {
    (void)pid;
    (void)v;
    link_test_cap_t *c = (link_test_cap_t *)ctx;
    c->write_hook_calls++;
    return c->reject_write_st;
}

static void cb_param_changed(void *ctx, uint16_t pid, const odx_link_val_t *v) {
    (void)v;
    link_test_cap_t *c = (link_test_cap_t *)ctx;
    c->changed_calls++;
    c->last_changed_id = pid;
}

static void cb_stream(void *ctx, uint16_t sid, uint32_t tick_ms, const odx_link_val_t *val) {
    link_test_cap_t *c = (link_test_cap_t *)ctx;
    if (c->stream_calls < 16U) {
        c->stream_ids[c->stream_calls] = sid;
        c->stream_ticks[c->stream_calls] = tick_ms;
        c->stream_vals[c->stream_calls] = *val;
    }
    c->stream_calls++;
}

static void cb_log(void *ctx, odx_log_level_t lvl, uint32_t tick_ms, const char *msg) {
    link_test_cap_t *c = (link_test_cap_t *)ctx;
    c->log_calls++;
    c->last_log_lvl = lvl;
    c->last_log_tick = tick_ms;
    size_t n = strlen(msg);
    if (n > ODX_LINK_LOG_MAX_TEXT) { n = ODX_LINK_LOG_MAX_TEXT; }
    memcpy(c->last_log_msg, msg, n);
    c->last_log_msg[n] = '\0';
}

static void cb_hello_dgram(void *ctx, uint16_t uport) {
    link_test_cap_t *c = (link_test_cap_t *)ctx;
    c->hello_dgram_calls++;
    c->hello_dgram_port = uport;
}

static void cb_reboot(void *ctx, uint16_t nid, uint32_t ob, uint32_t nb) {
    (void)nid;
    (void)ob;
    (void)nb;
    ((link_test_cap_t *)ctx)->reboot_calls++;
}

static void cb_err(void *ctx, odx_status_t err, const odx_hdr_t *hdr) {
    (void)hdr;
    link_test_cap_t *c = (link_test_cap_t *)ctx;
    c->err_calls++;
    c->last_err = err;
}

static void on_cmd_done(void *ctx, const odx_cmd_result_t *r) {
    cmd_wait_t *w = (cmd_wait_t *)ctx;
    w->done = true;
    w->res = *r;
}

static void on_hello_done(void *ctx, odx_status_t st, const odx_link_hello_info_t *info) {
    hello_wait_t *w = (hello_wait_t *)ctx;
    w->done = true;
    w->st = st;
    if (info != NULL) { w->info = *info; }
}

static void on_browse_item(void *ctx, const odx_link_remote_item_t *item) {
    browse_wait_t *w = (browse_wait_t *)ctx;
    if (w->count < 80U) { w->items[w->count++] = *item; }
}

static void on_browse_done(void *ctx, odx_status_t st, uint16_t total, uint16_t next) {
    browse_wait_t *w = (browse_wait_t *)ctx;
    w->done = true;
    w->st = st;
    w->total = total;
    w->next = next;
}

static odx_status_t test_cmd_handler(void *ctx, int64_t arg) {
    cmd_fn_cap_t *c = (cmd_fn_cap_t *)ctx;
    c->calls++;
    c->last_arg = arg;
    return c->ret;
}

static void pump_links(void) {
    uint8_t dgram_buf[ODX_DEFAULT_FRAME_SIZE + 16U];
    uint16_t ulen = 0U;
    uint8_t pipe_buf[4096];
    for (int i = 0; i < 16; ++i) {
        (void)odx_link_poll(&g_node, g_bus.now_ms);
        (void)odx_link_poll(&g_host, g_bus.now_ms);
        bool prog = false;
        while (odx_mock_dgram_pop(&g_bus.dgram_a_to_b, dgram_buf, &ulen)) {
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_dgram(&g_host, dgram_buf, ulen, g_bus.now_ms));
            prog = true;
        }
        while (odx_mock_dgram_pop(&g_bus.dgram_b_to_a, dgram_buf, &ulen)) {
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_dgram(&g_node, dgram_buf, ulen, g_bus.now_ms));
            prog = true;
        }
        size_t tn1 = odx_mock_pipe_pop(&g_bus.pipe_a_to_b, pipe_buf, sizeof(pipe_buf));
        if (tn1 > 0U) {
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_host, pipe_buf, tn1));
            prog = true;
        }
        size_t tn2 = odx_mock_pipe_pop(&g_bus.pipe_b_to_a, pipe_buf, sizeof(pipe_buf));
        if (tn2 > 0U) {
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_node, pipe_buf, tn2));
            prog = true;
        }
        if (!prog) { break; }
    }
}

static const odx_link_callbacks_t k_cbs = {cb_param_write, cb_param_changed, cb_stream, cb_log,
                                           cb_hello_dgram, cb_reboot,        cb_err};

void setUp(void) {
    odx_mock_bus_init(&g_bus, false);
    memset(&g_ncap, 0, sizeof(g_ncap));
    memset(&g_hcap, 0, sizeof(g_hcap));
    memset(&g_node, 0, sizeof(g_node));
    memset(&g_host, 0, sizeof(g_host));
    odx_link_cfg_t ncfg = {&g_bus.dgram_io_a,
                           &g_bus.ctx_a,
                           &g_bus.pipe_io_a,
                           &g_bus.ctx_a,
                           g_n_utx,
                           sizeof(g_n_utx),
                           g_n_trx,
                           sizeof(g_n_trx),
                           g_n_ttx,
                           sizeof(g_n_ttx),
                           g_n_entries,
                           80U,
                           g_n_rxc,
                           16U,
                           &k_cbs,
                           &g_ncap,
                           1U,
                           0x11110001U,
                           2U,
                           41001U,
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
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_node, &ncfg));
    odx_link_cfg_t hcfg = {&g_bus.dgram_io_b,
                           &g_bus.ctx_b,
                           &g_bus.pipe_io_b,
                           &g_bus.ctx_b,
                           g_h_utx,
                           sizeof(g_h_utx),
                           g_h_trx,
                           sizeof(g_h_trx),
                           g_h_ttx,
                           sizeof(g_h_ttx),
                           g_h_entries,
                           16U,
                           g_h_rxc,
                           32U,
                           &k_cbs,
                           &g_hcap,
                           2U,
                           0x22220002U,
                           1U,
                           42002U,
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
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_host, &hcfg));
}

void tearDown(void) {}

void test_link_browse_pagination_over_50_and_commands(void) {
    static float p_vars[35];
    static int32_t s_vars[20];
    cmd_fn_cap_t c_rw = {0};
    cmd_fn_cap_t c_sbo = {0};

    for (uint16_t i = 0U; i < 35U; ++i) {
        p_vars[i] = (float)i * 0.5F;
        char nm[32] = {'p', '_', (char)('0' + (i / 10U)), (char)('0' + (i % 10U)), '\0'};
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f32(&g_node, (uint16_t)(100U + i), nm, &p_vars[i], 0.0F,
                                                                100.0F, ODX_ACCESS_RW));
    }
    for (uint16_t i = 0U; i < 20U; ++i) {
        s_vars[i] = (int32_t)i;
        char nm[32] = {'s', '_', (char)('0' + (i / 10U)), (char)('0' + (i % 10U)), '\0'};
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_i32(&g_node, (uint16_t)(200U + i), nm, &s_vars[i], 0U));
    }
    for (uint16_t i = 0U; i < 10U; ++i) {
        char nm[32] = {'c', '_', (char)('0' + i), '\0'};
        uint8_t fl = (i >= 5U) ? (uint8_t)ODX_ACCESS_RW_SBO : (uint8_t)ODX_ACCESS_RW;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&g_node, (uint16_t)(300U + i), nm, test_cmd_handler,
                                                          (i >= 5U) ? &c_sbo : &c_rw, fl));
    }

    /* Handshake HELLO_DGRAM + SCHEMA_REQ(0xFF00) */
    cmd_wait_t hcw;
    memset(&hcw, 0, sizeof(hcw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_send_hello_ep(&g_host, 42002U, 500U, on_cmd_done, &hcw));
    pump_links();
    TEST_ASSERT_TRUE(hcw.done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, hcw.res.status);
    TEST_ASSERT_EQUAL_UINT32(1U, g_ncap.hello_dgram_calls);
    TEST_ASSERT_EQUAL_UINT16(42002U, g_ncap.hello_dgram_port);

    hello_wait_t hw;
    memset(&hw, 0, sizeof(hw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_hello_req_async(&g_host, 500U, on_hello_done, &hw));
    pump_links();
    TEST_ASSERT_TRUE(hw.done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, hw.st);
    TEST_ASSERT_EQUAL_UINT16(1U, hw.info.node_id);
    TEST_ASSERT_EQUAL_UINT16(41001U, hw.info.dgram_ep);
    TEST_ASSERT_EQUAL_UINT16(65U, hw.info.catalog_count);

    /* Paginated browse across multiple PIPE frames (65 items total) */
    browse_wait_t bw;
    memset(&bw, 0, sizeof(bw));
    uint16_t cursor = 0U;
    uint32_t pages = 0U;
    do {
        bw.done = false;
        TEST_ASSERT_EQUAL_INT32(ODX_OK,
                                odx_link_browse_async(&g_host, cursor, 500U, on_browse_item, on_browse_done, &bw));
        pump_links();
        TEST_ASSERT_TRUE(bw.done);
        TEST_ASSERT_EQUAL_INT32(ODX_OK, bw.st);
        TEST_ASSERT_TRUE(bw.next > cursor);
        cursor = bw.next;
        pages++;
    } while (cursor < bw.total);
    TEST_ASSERT_TRUE(pages >= 2U);
    TEST_ASSERT_EQUAL_UINT16(65U, bw.count);
    TEST_ASSERT_EQUAL_UINT16(100U, bw.items[0].id);
    TEST_ASSERT_EQUAL_UINT16(309U, bw.items[64].id);

    /* Normal command with arg & SBO command bypass rejection */
    cmd_wait_t cw;
    memset(&cw, 0, sizeof(cw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_send(&g_host, 300U, -987654321LL, false, 500U, on_cmd_done, &cw));
    pump_links();
    TEST_ASSERT_EQUAL_INT32(ODX_OK, cw.res.status);
    TEST_ASSERT_EQUAL_UINT32(1U, c_rw.calls);
    TEST_ASSERT_EQUAL_INT64(-987654321LL, c_rw.last_arg);

    memset(&cw, 0, sizeof(cw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_send(&g_host, 305U, 42, false, 500U, on_cmd_done, &cw));
    pump_links();
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SBO_NOT_ARMED, cw.res.status);
    TEST_ASSERT_EQUAL_UINT32(0U, c_sbo.calls);

    memset(&cw, 0, sizeof(cw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_send(&g_host, 305U, 42, true, 500U, on_cmd_done, &cw));
    pump_links();
    TEST_ASSERT_EQUAL_INT32(ODX_OK, cw.res.status);
    TEST_ASSERT_EQUAL_UINT32(1U, c_sbo.calls);
    TEST_ASSERT_EQUAL_INT64(42, c_sbo.last_arg);
}

static void feed_browse_raw(const uint8_t *cb, size_t clen) {
    uint8_t fr[256];
    uint16_t fl = 0U;
    odx_hdr_t h = {ODX_FRAME_MAGIC,
                   ODX_PROTO_VERSION,
                   ODX_MSG_SCHEMA_RESP,
                   1U,
                   ODX_FLAG_IS_RESPONSE,
                   0x11110001U,
                   g_host.session.pending_req.req_id,
                   0U,
                   ODX_LINK_SYS_BROWSE_MASK,
                   (uint16_t)clen};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 512U, &h, cb, fr, sizeof(fr), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_host, fr, fl));
}

void test_browse_decode_item_errors_and_bool_limits_schema(void) {
    /* BOOL param with ODX_LINK_LIMITS hits bool_u64 in schema_read & browse */
    bool bval = true;
    odx_link_val_t bmin = {.type = ODX_VAL_BOOL, .v.b = false};
    odx_link_val_t bmax = {.type = ODX_VAL_BOOL, .v.b = true};
    odx_param_opts_t bpo = {0};
    bpo.id = 200U;
    bpo.has_limits = true;
    bpo.min_val = bmin;
    bpo.max_val = bmax;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_add(&g_node, "blim", ODX_VAL_BOOL, &bval, &bpo));
    bpo.has_limits = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_add(&g_node, "blim", ODX_VAL_BOOL, &bval, &bpo));
    browse_wait_t bw;
    memset(&bw, 0, sizeof(bw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&g_host, 0U, 500U, on_browse_item, on_browse_done, &bw));
    pump_links();
    TEST_ASSERT_TRUE(bw.done && (bw.st == ODX_OK) && (bw.count >= 1U));

    /* Malformed browse items covering invalid si, enum_id, cmd+val, missing max, si without unit, unknown key */
    uint8_t cb[192];
    odx_cbor_enc_t e;
    for (int mode = 0; mode < 10; ++mode) {
        memset(&bw, 0, sizeof(bw));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&g_host, 0U, 500U, on_browse_item, on_browse_done, &bw));
        odx_cbor_enc_init(&e, cb, sizeof(cb));
        (void)odx_cbor_enc_map(&e, 4U);
        (void)odx_cbor_enc_cstr(&e, "total");
        (void)odx_cbor_enc_uint(&e, 1U);
        (void)odx_cbor_enc_cstr(&e, "cursor");
        (void)odx_cbor_enc_uint(&e, 0U);
        (void)odx_cbor_enc_cstr(&e, "next");
        (void)odx_cbor_enc_uint(&e, 1U);
        (void)odx_cbor_enc_cstr(&e, "items");
        (void)odx_cbor_enc_array(&e, 1U);
        uint32_t kcnt = (mode == 2 || mode == 4) ? 6U : 5U;
        (void)odx_cbor_enc_map(&e, kcnt);
        (void)odx_cbor_enc_cstr(&e, "id");
        (void)odx_cbor_enc_uint(&e, 10U);
        (void)odx_cbor_enc_cstr(&e, "kind");
        (void)odx_cbor_enc_uint(&e, (mode == 3 || mode == 9) ? ODX_LINK_KIND_CMD : ODX_LINK_KIND_PARAM);
        (void)odx_cbor_enc_cstr(&e, "type");
        (void)odx_cbor_enc_uint(&e, (mode == 3 || mode == 9) ? ODX_VAL_NONE
                                    : (mode == 5)            ? ODX_VAL_F32
                                    : (mode == 6)            ? 99U
                                                             : ODX_VAL_I32);
        (void)odx_cbor_enc_cstr(&e, "name");
        (void)odx_cbor_enc_cstr(&e, "it");
        if (mode == 0) {
            (void)odx_cbor_enc_cstr(&e, "e");
            (void)odx_cbor_enc_uint(&e, 0ULL);
        } else if (mode == 1) {
            (void)odx_cbor_enc_cstr(&e, "p");
            (void)odx_cbor_enc_int(&e, 30);
        } else if (mode == 2) {
            (void)odx_cbor_enc_cstr(&e, "u");
            (void)odx_cbor_enc_uint(&e, 0U);
            (void)odx_cbor_enc_cstr(&e, "p");
            (void)odx_cbor_enc_int(&e, -3);
        } else if (mode == 3) {
            (void)odx_cbor_enc_cstr(&e, "val");
            (void)odx_cbor_enc_int(&e, 1);
        } else if (mode == 4) {
            (void)odx_cbor_enc_cstr(&e, "min");
            (void)odx_cbor_enc_int(&e, 1);
            (void)odx_cbor_enc_cstr(&e, "extra_k");
            (void)odx_cbor_enc_bool(&e, true);
        } else if (mode == 5) {
            (void)odx_cbor_enc_cstr(&e, "e");
            (void)odx_cbor_enc_uint(&e, 1U);
        } else if (mode == 6) {
            (void)odx_cbor_enc_cstr(&e, "extra");
            (void)odx_cbor_enc_uint(&e, 7U);
        } else if (mode == 7) {
            (void)odx_cbor_enc_cstr(&e, "e");
            (void)odx_cbor_enc_uint(&e, 256ULL);
        } else if (mode == 8) {
            (void)odx_cbor_enc_cstr(&e, "p");
            (void)odx_cbor_enc_int(&e, -30);
        } else {
            (void)odx_cbor_enc_cstr(&e, "max");
            (void)odx_cbor_enc_int(&e, 1);
        }
        feed_browse_raw(cb, odx_cbor_enc_size(&e));
        TEST_ASSERT_TRUE(bw.done);
    }
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_link_browse_pagination_over_50_and_commands);
    RUN_TEST(test_browse_decode_item_errors_and_bool_limits_schema);
    return UNITY_END();
}
