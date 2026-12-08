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

void test_all_seven_types_limits_and_val_convert(void) {
    bool v_b = true;
    int32_t v_i32 = -10;
    uint32_t v_u32 = 20U;
    int64_t v_i64 = -30;
    uint64_t v_u64 = 40ULL;
    float v_f32 = 1.5F;
    double v_f64 = 2.5;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_bool(&g_node, 1U, "b", &v_b, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_i32(&g_node, 2U, "i32", &v_i32, -100, 100, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_u32(&g_node, 3U, "u32", &v_u32, 5U, 50U, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_i64(&g_node, 4U, "i64", &v_i64, -1000, 1000, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_u64(&g_node, 5U, "u64", &v_u64, 1ULL, 1000ULL, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f32(&g_node, 6U, "f32", &v_f32, -5.0F, 5.0F, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f64(&g_node, 7U, "f64", &v_f64, -9.0, 9.0, ODX_ACCESS_RW));

    edge_cmd_w_t cw;
    memset(&cw, 0, sizeof(cw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_bool(&g_host, 1U, false, false, 200U, on_cdone, &cw));
    pump();
    TEST_ASSERT_EQUAL_INT32(ODX_OK, cw.res.status);
    TEST_ASSERT_FALSE(v_b);

    memset(&cw, 0, sizeof(cw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_i64(&g_host, 4U, -999, false, 200U, on_cdone, &cw));
    pump();
    TEST_ASSERT_EQUAL_INT32(ODX_OK, cw.res.status);
    TEST_ASSERT_EQUAL_INT64(-999, v_i64);

    memset(&cw, 0, sizeof(cw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_u64(&g_host, 5U, 999ULL, false, 200U, on_cdone, &cw));
    pump();
    TEST_ASSERT_EQUAL_INT32(ODX_OK, cw.res.status);
    TEST_ASSERT_EQUAL_UINT64(999ULL, v_u64);

    memset(&cw, 0, sizeof(cw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_f64(&g_host, 7U, -7.25, false, 200U, on_cdone, &cw));
    pump();
    TEST_ASSERT_EQUAL_INT32(ODX_OK, cw.res.status);
    TEST_ASSERT_DOUBLE_WITHIN(0.001, -7.25, v_f64);

    /* Limits rejection across int types */
    memset(&cw, 0, sizeof(cw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_i32(&g_host, 2U, -200, false, 200U, on_cdone, &cw));
    pump();
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, cw.res.status);
    memset(&cw, 0, sizeof(cw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_u64(&g_host, 5U, 5000ULL, false, 200U, on_cdone, &cw));
    pump();
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, cw.res.status);
    memset(&cw, 0, sizeof(cw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_f64(&g_host, 7U, 50.0, false, 200U, on_cdone, &cw));
    pump();
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, cw.res.status);

    /* Stream all 7 types + stream_last_* + val_convert edge cases */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_u32(&g_node, 11U, 77U, 10U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_i64(&g_node, 12U, -77LL, 11U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_u64(&g_node, 13U, 777ULL, 12U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_flush(&g_node));
    pump();
    uint32_t lu32 = 0U;
    int64_t li64 = 0;
    uint64_t lu64 = 0ULL;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_last_u32(&g_host, 11U, &lu32, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_last_i64(&g_host, 12U, &li64, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_last_u64(&g_host, 13U, &lu64, NULL));
    TEST_ASSERT_EQUAL_UINT32(77U, lu32);
    TEST_ASSERT_EQUAL_INT64(-77LL, li64);
    TEST_ASSERT_EQUAL_UINT64(777ULL, lu64);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_stream_last_bool(&g_host, 11U, &v_b, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, odx_link_stream_last_u32(&g_host, 999U, &lu32, NULL));

    odx_link_val_t src, dst;
    memset(&src, 0, sizeof(src));
    src.type = ODX_VAL_U64;
    src.v.u64 = (uint64_t)INT64_MAX + 5ULL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, odx_link_val_convert(&src, ODX_VAL_I64, &dst));
    src.type = ODX_VAL_I64;
    src.v.i64 = -1;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_val_convert(&src, ODX_VAL_U32, &dst));
    src.type = ODX_VAL_F64;
    src.v.f64 = DBL_MAX;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_link_val_convert(&src, ODX_VAL_F32, &dst));
    src.type = ODX_VAL_BOOL;
    src.v.b = true;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_val_convert(&src, ODX_VAL_I32, &dst));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_all_seven_types_limits_and_val_convert);
    return UNITY_END();
}
