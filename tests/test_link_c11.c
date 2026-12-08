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
    uint16_t id;
    odx_link_val_t val;
} pget_wait_t;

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

static void on_pget_done(void *ctx, odx_status_t st, uint16_t pid, const odx_link_val_t *v) {
    pget_wait_t *w = (pget_wait_t *)ctx;
    w->done = true;
    w->st = st;
    w->id = pid;
    if (v != NULL) { w->val = *v; }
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

void test_link_stream_batching_tick_ms_and_log(void) {
    float rx_temp = 0.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_f32(&g_host, 10U, "rx_temp", &rx_temp));
    float bound_curr = 3.25F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_f32(&g_node, 15U, "curr", &bound_curr, 25U));
    /* Heterogeneous signals sent with distinct tick_ms must batch into ONE DGRAM packet */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_f32(&g_node, 10U, 42.5F, 101U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_i32(&g_node, 11U, -1500, 102U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bool(&g_node, 12U, true, 103U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_f64(&g_node, 13U, -99.125, 104U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_flush(&g_node));
    TEST_ASSERT_EQUAL_UINT32(1U, g_bus.dgram_a_to_b.enqueued);
    pump_links();
    TEST_ASSERT_EQUAL_UINT32(5U, g_hcap.stream_calls);
    TEST_ASSERT_EQUAL_UINT16(10U, g_hcap.stream_ids[0]);
    TEST_ASSERT_EQUAL_UINT16(15U, g_hcap.stream_ids[4]);
    TEST_ASSERT_EQUAL_UINT32(101U, g_hcap.stream_ticks[0]);
    TEST_ASSERT_EQUAL_UINT32(102U, g_hcap.stream_ticks[1]);
    TEST_ASSERT_EQUAL_UINT32(103U, g_hcap.stream_ticks[2]);
    TEST_ASSERT_EQUAL_UINT32(104U, g_hcap.stream_ticks[3]);
    TEST_ASSERT_FLOAT_WITHIN(0.001F, 42.5F, rx_temp);
    float last_t = 0.0F;
    uint32_t t_tick = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_last_f32(&g_host, 10U, &last_t, &t_tick));
    TEST_ASSERT_EQUAL_UINT32(101U, t_tick);
    TEST_ASSERT_FLOAT_WITHIN(0.001F, 42.5F, last_t);
    int32_t last_rpm = 0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_last_i32(&g_host, 11U, &last_rpm, NULL));
    TEST_ASSERT_EQUAL_INT32(-1500, last_rpm);
    /* Periodic bound stream in odx_link_poll */
    odx_mock_bus_advance_ms(&g_bus, 30U);
    bound_curr = 8.75F;
    pump_links();
    float got_c = 0.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_last_f32(&g_host, 15U, &got_c, NULL));
    TEST_ASSERT_FLOAT_WITHIN(0.001F, 8.75F, got_c);
    /* Reject NaN stream & oversize log; valid log delivery */
    uint32_t qnan_bits = 0x7FC00000U;
    float qnan_f = 0.0F;
    memcpy(&qnan_f, &qnan_bits, sizeof(qnan_f));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_link_stream_f32(&g_node, 10U, qnan_f, 200U));
    char long_log[260];
    memset(long_log, 'A', sizeof(long_log) - 1U);
    long_log[sizeof(long_log) - 1U] = '\0';
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED, odx_link_log(&g_node, ODX_LOG_WARN, long_log));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_log(&g_node, ODX_LOG_WARN, "Overcurrent tripped"));
    pump_links();
    TEST_ASSERT_EQUAL_UINT32(1U, g_hcap.log_calls);
    TEST_ASSERT_EQUAL_INT((int)ODX_LOG_WARN, (int)g_hcap.last_log_lvl);
    TEST_ASSERT_EQUAL_STRING("Overcurrent tripped", g_hcap.last_log_msg);
}

void test_link_param_rw_sbo_bounds_and_exec_bypass_rejected(void) {
    float kp = 1.5F;
    int32_t mode = 1;
    uint32_t limit = 100U;
    bool armed = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i32(&g_node, 1U, "ro_mode", &mode, ODX_ACCESS_RO));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_u32(&g_node, 2U, "rw_limit", &limit, 10U, 500U, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_link_param_bind_f32(&g_node, 3U, "sbo_kp", &kp, 0.0F, 10.0F, ODX_ACCESS_RW_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_bool(&g_node, 4U, "internal_en", NULL, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_bool(&g_node, 5U, "armed_flag", &armed, ODX_ACCESS_RW_SBO));

    /* Read param over PIPE */
    pget_wait_t pg;
    memset(&pg, 0, sizeof(pg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&g_host, 3U, 500U, on_pget_done, &pg));
    pump_links();
    TEST_ASSERT_TRUE(pg.done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, pg.st);
    odx_link_val_t f32_v;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&pg.val, ODX_VAL_F32, &f32_v));
    TEST_ASSERT_FLOAT_WITHIN(0.001F, 1.5F, f32_v.v.f32);

    /* Attempt to bypass SBO via single-phase CMD_EXEC(0xFF01) MUST return ODX_ERR_SBO_NOT_ARMED */
    cmd_wait_t cw;
    memset(&cw, 0, sizeof(cw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_f32(&g_host, 3U, 4.25F, false, 500U, on_cmd_done, &cw));
    pump_links();
    TEST_ASSERT_TRUE(cw.done);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SBO_NOT_ARMED, cw.res.status);
    TEST_ASSERT_FLOAT_WITHIN(0.001F, 1.5F, kp);

    /* Valid two-phase SBO write updates *kp */
    memset(&cw, 0, sizeof(cw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_f32(&g_host, 3U, 4.25F, true, 500U, on_cmd_done, &cw));
    pump_links();
    TEST_ASSERT_TRUE(cw.done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, cw.res.status);
    TEST_ASSERT_FLOAT_WITHIN(0.001F, 4.25F, kp);
    TEST_ASSERT_EQUAL_UINT32(1U, g_ncap.changed_calls);

    /* Out-of-bounds rejection & RO rejection & NaN rejection */
    memset(&cw, 0, sizeof(cw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_f32(&g_host, 3U, 99.0F, true, 500U, on_cmd_done, &cw));
    pump_links();
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, cw.res.status);
    TEST_ASSERT_FLOAT_WITHIN(0.001F, 4.25F, kp);

    memset(&cw, 0, sizeof(cw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_i32(&g_host, 1U, 99, false, 500U, on_cmd_done, &cw));
    pump_links();
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_READ_ONLY, cw.res.status);

    uint32_t qnan_bits = 0x7FC00000U;
    float qnan_f = 0.0F;
    memcpy(&qnan_f, &qnan_bits, sizeof(qnan_f));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE,
                            odx_link_param_set_f32(&g_host, 3U, qnan_f, true, 500U, on_cmd_done, &cw));

    /* RW param supports both Exec and Prepare->Commit */
    memset(&cw, 0, sizeof(cw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_u32(&g_host, 2U, 250U, false, 500U, on_cmd_done, &cw));
    pump_links();
    TEST_ASSERT_EQUAL_INT32(ODX_OK, cw.res.status);
    TEST_ASSERT_EQUAL_UINT32(250U, limit);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_link_stream_batching_tick_ms_and_log);
    RUN_TEST(test_link_param_rw_sbo_bounds_and_exec_bypass_rejected);
    return UNITY_END();
}
