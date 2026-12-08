/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include <float.h>
#include <limits.h>
#include <stdint.h>
#include <string.h>
#include "mock_io.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/ordatrix.h"

typedef struct {
    bool done;
    odx_cmd_result_t res;
} guard_cmd_w_t;

typedef struct {
    bool done;
    odx_status_t st;
    uint16_t id;
    odx_link_val_t val;
} guard_pg_w_t;

typedef struct {
    bool done;
    odx_status_t st;
    uint16_t tot;
    uint16_t nxt;
    uint32_t items;
} guard_br_w_t;

typedef struct {
    bool done;
    odx_status_t st;
    odx_link_hello_info_t info;
} guard_hl_w_t;

static odx_mock_bus_t g_bus;

static odx_link_t g_node;

static odx_link_t g_host;

static uint8_t g_n_utx[ODX_DEFAULT_FRAME_SIZE];

static uint8_t g_n_trx[4096];

static uint8_t g_n_ttx[4096];

static odx_link_entry_t g_n_ent[16];

static odx_link_rx_sample_t g_n_rx[4];

static uint8_t g_h_utx[ODX_DEFAULT_FRAME_SIZE];

static uint8_t g_h_trx[4096];

static uint8_t g_h_ttx[4096];

static odx_link_entry_t g_h_ent[8];

static odx_link_rx_sample_t g_h_rx[4];

static void on_cdone(void *c, const odx_cmd_result_t *r) {
    guard_cmd_w_t *w = (guard_cmd_w_t *)c;
    w->done = true;
    w->res = *r;
}

static void on_pg(void *c, odx_status_t st, uint16_t id, const odx_link_val_t *v) {
    guard_pg_w_t *w = (guard_pg_w_t *)c;
    w->done = true;
    w->st = st;
    w->id = id;
    if (v != NULL) { w->val = *v; }
}

static void on_hl(void *c, odx_status_t st, const odx_link_hello_info_t *info) {
    guard_hl_w_t *w = (guard_hl_w_t *)c;
    w->done = true;
    w->st = st;
    if (info != NULL) { w->info = *info; }
}

static void on_bi(void *c, const odx_link_remote_item_t *it) {
    (void)it;
    ((guard_br_w_t *)c)->items++;
}

static void on_bd(void *c, odx_status_t st, uint16_t t, uint16_t n) {
    guard_br_w_t *w = (guard_br_w_t *)c;
    w->done = true;
    w->st = st;
    w->tot = t;
    w->nxt = n;
}

void setUp(void) {
    odx_mock_bus_init(&g_bus, false);
    odx_link_cfg_t nc = {&g_bus.dgram_io_a,
                         &g_bus.ctx_a,
                         &g_bus.pipe_io_a,
                         &g_bus.ctx_a,
                         g_n_utx,
                         sizeof(g_n_utx),
                         g_n_trx,
                         sizeof(g_n_trx),
                         g_n_ttx,
                         sizeof(g_n_ttx),
                         g_n_ent,
                         16U,
                         g_n_rx,
                         4U,
                         NULL,
                         NULL,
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
                         g_h_utx,
                         sizeof(g_h_utx),
                         g_h_trx,
                         sizeof(g_h_trx),
                         g_h_ttx,
                         sizeof(g_h_ttx),
                         g_h_ent,
                         8U,
                         g_h_rx,
                         4U,
                         NULL,
                         NULL,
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

void test_guards_null_and_init_errors(void) {
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_feed_dgram(NULL, g_n_utx, 10U, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_feed_bytes(NULL, g_n_trx, 10U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_poll(NULL, 0U));
    odx_link_set_local_dgram_ep(NULL, 1U);
    odx_link_set_expected_node_id(NULL, 1U);
    odx_link_cancel_pending_schema(NULL, ODX_ERR_IO);
    TEST_ASSERT_NULL(odx_link_find_entry(NULL, 1U, ODX_LINK_KIND_PARAM));
    TEST_ASSERT_NULL(odx_link_find_entry(&g_node, 99U, ODX_LINK_KIND_PARAM));
    odx_link_t tmp;
    odx_link_cfg_t bad = g_node.cfg;
    bad.rx_cache_cap = 2U;
    bad.rx_cache = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_init(&tmp, &bad));
    bad = g_node.cfg;
    bad.dgram_tx_buf = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_init(&tmp, &bad));
    bad = g_node.cfg;
    bad.expected_node_id = 0U;
    /* dgram_rx_init failure with non-NULL reasm? force small pipe_rx_buf */
    bad = g_node.cfg;
    bad.pipe_rx_buf_cap = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_link_init(&tmp, &bad));
    odx_link_cfg_t uonly = {&g_bus.dgram_io_a,
                            &g_bus.ctx_a,
                            NULL,
                            NULL,
                            g_n_utx,
                            sizeof(g_n_utx),
                            NULL,
                            0U,
                            NULL,
                            0U,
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
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&tmp, &uonly));
    odx_link_set_expected_node_id(&tmp, 3U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_feed_bytes(&tmp, g_n_trx, 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_cmd_send(&tmp, 1U, 0, false, 10U, on_cdone, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_get_async(&tmp, 1U, 10U, on_pg, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_send_hello_ep(&tmp, 1U, 10U, on_cdone, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_hello_req_async(&tmp, 10U, on_hl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_browse_async(&tmp, 0U, 10U, on_bi, on_bd, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_flush(&tmp));
    odx_link_cfg_t tonly = {NULL,
                            NULL,
                            &g_bus.pipe_io_a,
                            &g_bus.ctx_a,
                            NULL,
                            0U,
                            g_n_trx,
                            sizeof(g_n_trx),
                            g_n_ttx,
                            sizeof(g_n_ttx),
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
    odx_link_t tlink;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&tlink, &tonly));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&tlink, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_flush(&tlink));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_flush(NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_log_at(NULL, ODX_LOG_INFO, 0U, "a"));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_log_at(&g_node, (odx_log_level_t)99, 0U, "a"));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_log_at(&g_node, ODX_LOG_INFO, 0U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_val(NULL, 1U, NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_set_val(NULL, 1U, NULL, false, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_last_val(NULL, 1U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_last_i32(&g_host, 1U, NULL, NULL));
    odx_link_val_t iv = {99U, {0}};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_val(&g_node, 1U, &iv, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_set_val(&g_host, 1U, &iv, false, 10U, NULL, NULL));
    odx_link_val_t nf;
    uint32_t nan_bits = 0x7FC00000U;
    memset(&nf, 0, sizeof(nf));
    nf.type = (uint8_t)ODX_VAL_F32;
    memcpy(&nf.v.f32, &nan_bits, sizeof(nan_bits));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_link_param_set_val(&g_host, 1U, &nf, false, 10U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_param_bind_val(NULL, 0U, NULL, ODX_VAL_NONE, NULL, false, NULL, NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_stream_bind_val(NULL, 0U, NULL, ODX_VAL_NONE, NULL, 0U, false));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_cmd_bind(NULL, 0U, NULL, NULL, NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_i32(&g_host, 1U, "rx", NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_bind_rx_i32(&g_host, 1U, "rx2", NULL));
    /* Unbound defaults (flags=0 -> READ), capacity full, val_convert NULL/all pairs */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_f32(&g_node, 50U, "def_ro", NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_i32(&g_node, 51U, "unb_lim", NULL, -5, 5, ODX_ACCESS_RW));
    TEST_ASSERT_NOT_NULL(odx_link_find_entry(&g_node, 50U, ODX_LINK_KIND_PARAM));
    odx_link_val_t s, d;
    memset(&s, 0, sizeof(s));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_val_convert(NULL, ODX_VAL_I32, &d));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_val_convert(&s, 99U, &d));
    s.type = ODX_VAL_I32;
    s.v.i32 = -5;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&s, ODX_VAL_I64, &d));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_val_convert(&s, ODX_VAL_U32, &d));
    s.v.i32 = 42;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&s, ODX_VAL_U64, &d));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_val_convert(&s, ODX_VAL_F64, &d));
    s.type = ODX_VAL_I64;
    s.v.i64 = (int64_t)INT32_MAX + 10LL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, odx_link_val_convert(&s, ODX_VAL_I32, &d));
    s.v.i64 = 123LL;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&s, ODX_VAL_I32, &d));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&s, ODX_VAL_U32, &d));
    s.type = ODX_VAL_U32;
    s.v.u32 = 88U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&s, ODX_VAL_I64, &d));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&s, ODX_VAL_U64, &d));
    s.type = ODX_VAL_U64;
    s.v.u64 = (uint64_t)UINT32_MAX + 5ULL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, odx_link_val_convert(&s, ODX_VAL_U32, &d));
    s.v.u64 = 99ULL;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&s, ODX_VAL_U32, &d));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&s, ODX_VAL_I32, &d));
    s.type = ODX_VAL_F32;
    s.v.f32 = 1.5F;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_val_convert(&s, ODX_VAL_I32, &d));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&s, ODX_VAL_F64, &d));
    s.type = ODX_VAL_F64;
    s.v.f64 = 2.5;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&s, ODX_VAL_F32, &d));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_guards_null_and_init_errors);
    return UNITY_END();
}
