/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"

#include <math.h>
#include <string.h>

#include "mock_io.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/ordatrix.h"
#if !defined(ODX_HAS_MODULE_GUARDS) || defined(ODX_TEST_HAS_SCOPE)
#define ODX_MOD_SCOPE 1
#include "ordatrix/odx_scope.h"
#else
#define ODX_MOD_SCOPE 0
#endif
#if !defined(ODX_HAS_MODULE_GUARDS) || defined(ODX_TEST_HAS_PERSIST)
#define ODX_MOD_PERSIST 1
#include "ordatrix/odx_persist.h"
#else
#define ODX_MOD_PERSIST 0
#endif
#if !defined(ODX_HAS_MODULE_GUARDS) || defined(ODX_TEST_HAS_OTA)
#define ODX_MOD_OTA 1
#include "ordatrix/odx_ota.h"
#else
#define ODX_MOD_OTA 0
#endif

#if ODX_MOD_SCOPE
static odx_mock_bus_t g_bus;
static odx_link_t g_node, g_host;
static uint8_t g_n_utx[ODX_DEFAULT_FRAME_SIZE], g_h_utx[ODX_DEFAULT_FRAME_SIZE];
static uint8_t g_n_trx[4096], g_n_ttx[4096], g_h_trx[4096], g_h_ttx[4096];
static odx_link_entry_t g_n_entries[32], g_h_entries[32];
static odx_link_rx_sample_t g_n_rxc[8], g_h_rxc[8];

typedef struct {
    bool done;
    odx_cmd_result_t res;
} cmd_cap_t;
typedef struct {
    bool done;
    size_t len;
    odx_status_t st;
} buf_cap_t;

static void on_cmd_done(void *ctx, const odx_cmd_result_t *r) {
    cmd_cap_t *c = (cmd_cap_t *)ctx;
    c->done = true;
    c->res = *r;
}

static void on_buf_done(void *ctx, uint16_t id, const uint8_t *d, size_t len, odx_status_t st) {
    (void)id;
    (void)d;
    buf_cap_t *b = (buf_cap_t *)ctx;
    b->done = true;
    b->len = len;
    b->st = st;
}

static void init_links(void) {
    static const odx_link_callbacks_t k_cbs = {NULL, NULL, NULL, NULL, NULL, NULL, NULL};
    odx_mock_bus_init(&g_bus, false);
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
                           32U,
                           g_n_rxc,
                           8U,
                           &k_cbs,
                           NULL,
                           1U,
                           0x1001U,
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
                           32U,
                           g_h_rxc,
                           8U,
                           &k_cbs,
                           NULL,
                           2U,
                           0x2002U,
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
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_node, &ncfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_host, &hcfg));
}

static void pump_links(int steps) {
    uint8_t dbuf[ODX_DEFAULT_FRAME_SIZE + 16U];
    uint16_t dlen = 0U;
    uint8_t pbuf[4096];
    for (int i = 0; i < steps; ++i) {
        odx_mock_bus_advance_ms(&g_bus, 1U);
        (void)odx_link_poll(&g_node, g_bus.now_ms);
        (void)odx_link_poll(&g_host, g_bus.now_ms);
        while (odx_mock_dgram_pop(&g_bus.dgram_a_to_b, dbuf, &dlen)) {
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_dgram(&g_host, dbuf, dlen, g_bus.now_ms));
        }
        while (odx_mock_dgram_pop(&g_bus.dgram_b_to_a, dbuf, &dlen)) {
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_dgram(&g_node, dbuf, dlen, g_bus.now_ms));
        }
        size_t n1 = odx_mock_pipe_pop(&g_bus.pipe_a_to_b, pbuf, sizeof(pbuf));
        if (n1 > 0U) { TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_host, pbuf, n1)); }
        size_t n2 = odx_mock_pipe_pop(&g_bus.pipe_b_to_a, pbuf, sizeof(pbuf));
        if (n2 > 0U) { TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_node, pbuf, n2)); }
    }
}

void setUp(void) { init_links(); }
void tearDown(void) {}

#if ODX_MOD_SCOPE
void test_scope_ring_wrap_pretrigger_and_link_stream(void) {
    uint8_t ring[8U * 13U];
    odx_scope_t sc;
    odx_scope_cfg_t cfg = {ring, sizeof(ring), 8U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_init(&sc, &cfg));

    bool b = false;
    int32_t i32 = 0;
    float f32 = 0.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_add_channel(&sc, 10U, ODX_VAL_BOOL, &b));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_add_channel(&sc, 20U, ODX_VAL_I32, &i32));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_add_channel(&sc, 30U, ODX_VAL_F32, &f32));
    TEST_ASSERT_EQUAL_UINT32(13U, sc.row_stride);

    odx_scope_trig_cfg_t trig = {ODX_SCOPE_TRIG_RISING, 2U, 5.0, 0.0, 2U, 4U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_arm(&sc, &trig));

    /* Decimation 2: ticks 0,2,4,6,8,10,12,14,16,18,20,22 produce sampled rows.
       f32 = tick/3 => row @16 has f32=5.33 (>=5.0), prev @14 had 4.67 (<5.0) => trigger! */
    for (uint32_t t = 0U; t < 32U; ++t) {
        b = (t & 2U) != 0U;
        i32 = (int32_t)(t * 100U);
        f32 = (float)t / 3.0F;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_tick(&sc, t));
    }
    TEST_ASSERT_EQUAL_INT(ODX_SCOPE_STATE_CAPTURED, sc.state);
    uint32_t exp_sz = odx_scope_export_size(&sc);
    TEST_ASSERT_EQUAL_UINT32(24U + (3U * 4U) + (8U * 13U), exp_sz);

    uint8_t linear[256];
    uint32_t pos = 0U;
    while (pos < exp_sz) {
        int32_t got = odx_scope_read_chunk(&sc, pos, linear + pos, 5U);
        TEST_ASSERT_GREATER_THAN_INT32(0, got);
        pos += (uint32_t)got;
    }
    TEST_ASSERT_EQUAL_UINT32(ODX_SCOPE_MAGIC, odx_le_read_u32(&linear[0]));
    TEST_ASSERT_EQUAL_UINT16(3U, odx_le_read_u16(&linear[6]));
    TEST_ASSERT_EQUAL_UINT32(8U, odx_le_read_u32(&linear[8]));
    for (uint32_t r = 0U; r < 8U; ++r) {
        uint32_t ts = odx_le_read_u32(&linear[24U + 12U + (r * 13U)]);
        TEST_ASSERT_EQUAL_UINT32(8U + (r * 2U), ts);
    }

    uint8_t host_rx[256];
    buf_cap_t bcap = {false, 0U, ODX_ERR_INCOMPLETE};
    cmd_cap_t scap = {false, {0}};
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_buf_bind(&g_host, 50U, "scope", host_rx, sizeof(host_rx), ODX_RW, on_buf_done, &bcap));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_send_via_link(&sc, &g_node, 50U, on_cmd_done, &scap));
    pump_links(24);
    TEST_ASSERT_TRUE(scap.done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, scap.res.status);
    TEST_ASSERT_TRUE(bcap.done);
    TEST_ASSERT_EQUAL_UINT32(exp_sz, (uint32_t)bcap.len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(linear, host_rx, exp_sz);
}

void test_scope_triggers_nan_and_guards(void) {
    uint8_t small_ring[16];
    odx_scope_t sc;
    odx_scope_cfg_t cfg = {small_ring, sizeof(small_ring), 2U};
    double d = 10.0;
    /* Overflow and BLOB ceiling guards in init / add_channel */
    odx_scope_cfg_t ovf_cfg = {small_ring, SIZE_MAX, 0x40000001U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_init(&sc, &ovf_cfg));
    uint32_t max_rows_init = (ODX_MAX_BLOB_SIZE - ODX_SCOPE_HDR_SIZE) / ODX_SCOPE_TS_SIZE;
    odx_scope_cfg_t blob_cfg = {small_ring, SIZE_MAX, max_rows_init};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_init(&sc, &blob_cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TOO_LARGE, odx_scope_add_channel(&sc, 1U, ODX_VAL_F64, &d));
    TEST_ASSERT_EQUAL_UINT8(0U, sc.channel_count);

    cfg.sample_buf = small_ring;
    cfg.sample_buf_cap = sizeof(small_ring);
    cfg.sample_depth = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_init(&sc, &cfg));
    /* 2 * (4 + 8) = 24 > 16 -> reject cleanly */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_scope_add_channel(&sc, 1U, ODX_VAL_F64, &d));

    uint8_t ring[4U * 12U];
    cfg.sample_buf = ring;
    cfg.sample_buf_cap = sizeof(ring);
    cfg.sample_depth = 4U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_init(&sc, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_add_channel(&sc, 1U, ODX_VAL_F64, &d));

    odx_scope_trig_cfg_t bad = {ODX_SCOPE_TRIG_RISING, 0U, (double)NAN, 0.0, 1U, 1U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_arm(&sc, &bad));

    odx_scope_trig_cfg_t win = {ODX_SCOPE_TRIG_WINDOW_OUT, 0U, -1.0, 1.0, 1U, 1U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_arm(&sc, &win));
    d = 0.0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_tick(&sc, 1U));
    d = (double)NAN; /* NaN sample must not trigger window_out */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_tick(&sc, 2U));
    TEST_ASSERT_EQUAL_INT(ODX_SCOPE_STATE_ARMED_READY, sc.state);
    d = -2.0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_tick(&sc, 3U));
    TEST_ASSERT_EQUAL_INT(ODX_SCOPE_STATE_POST_TRIGGER, sc.state);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_tick(&sc, 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_tick(&sc, 5U));
    TEST_ASSERT_EQUAL_INT(ODX_SCOPE_STATE_CAPTURED, sc.state);

    /* Manual + force_trigger */
    odx_scope_trig_cfg_t man = {ODX_SCOPE_TRIG_MANUAL, 0U, 0.0, 0.0, 1U, 2U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_arm(&sc, &man));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_tick(&sc, 10U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_force_trigger(&sc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_tick(&sc, 11U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_tick(&sc, 12U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_tick(&sc, 13U));
    TEST_ASSERT_EQUAL_INT(ODX_SCOPE_STATE_CAPTURED, sc.state);
}
#endif /* ODX_MOD_SCOPE */

#else
void setUp(void) {}
void tearDown(void) {}
#endif
int main(void) {
    UNITY_BEGIN();
#if ODX_MOD_SCOPE
    RUN_TEST(test_scope_ring_wrap_pretrigger_and_link_stream);
    RUN_TEST(test_scope_triggers_nan_and_guards);
#endif
    return UNITY_END();
}
