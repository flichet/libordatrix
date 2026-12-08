/* SPDX-License-Identifier: Apache-2.0 */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "mock_io.h"
#include "ordatrix/ordatrix.h"
#include "unity.h"

typedef enum { OB_IDLE = 0, OB_RUN = 1, OB_FAULT = 2 } ob_state_t;
ODX_ENUM(ob_state_t, OB_IDLE, OB_RUN, OB_FAULT);

typedef struct {
    bool get_done;
    odx_status_t get_st;
    odx_link_val_t get_val;
    bool cmd_done;
    odx_status_t cmd_st;
    int64_t last_cmd_arg;
} ob_c11_app_t;

void setUp(void) {}
void tearDown(void) {}

static void on_ob_get(void *ctx, odx_status_t st, uint16_t id, const odx_link_val_t *val) {
    (void)id;
    ob_c11_app_t *app = (ob_c11_app_t *)ctx;
    app->get_done = true;
    app->get_st = st;
    if (val != NULL) { app->get_val = *val; }
}

static void on_ob_cmd(void *ctx, const odx_cmd_result_t *res) {
    ob_c11_app_t *app = (ob_c11_app_t *)ctx;
    app->cmd_done = true;
    app->cmd_st = res->status;
}

static odx_status_t on_ob_cal(void *ctx, int64_t arg) {
    ((ob_c11_app_t *)ctx)->last_cmd_arg = arg;
    return ODX_OK;
}

static void pump_ob(odx_mock_bus_t *bus, odx_link_t *a, odx_link_t *b, int steps) {
    uint8_t buf[ODX_MAX_FRAME_SIZE + 16U];
    for (int i = 0; i < steps; ++i) {
        size_t n = odx_mock_pipe_pop(&bus->pipe_a_to_b, buf, sizeof(buf));
        if (n > 0U) { (void)odx_link_feed_bytes(b, buf, n); }
        n = odx_mock_pipe_pop(&bus->pipe_b_to_a, buf, sizeof(buf));
        if (n > 0U) { (void)odx_link_feed_bytes(a, buf, n); }
        uint16_t dlen = 0U;
        while (odx_mock_dgram_pop(&bus->dgram_a_to_b, buf, &dlen)) {
            (void)odx_link_feed_dgram(b, buf, dlen, bus->now_ms);
        }
        while (odx_mock_dgram_pop(&bus->dgram_b_to_a, buf, &dlen)) {
            (void)odx_link_feed_dgram(a, buf, dlen, bus->now_ms);
        }
        (void)odx_poll(a);
        (void)odx_poll(b);
        odx_mock_bus_advance_ms(bus, 1U);
    }
}

static uint32_t stub_transport_tick_ms(void *ctx) {
    (void)ctx;
    return 9876U;
}

static int32_t stub_transport_send(void *ctx, const uint8_t *data, uint16_t len) {
    (void)ctx;
    (void)data;
    return (int32_t)len;
}

void test_status_str_all_codes_and_abi_guards(void) {
    for (int code = 0; code >= -34; --code) {
        const char *s = odx_status_str((odx_status_t)code);
        TEST_ASSERT_NOT_NULL(s);
        TEST_ASSERT_TRUE(strcmp(s, "UNKNOWN") != 0);
    }
    TEST_ASSERT_EQUAL_STRING("OK", odx_status_str(ODX_OK));
    TEST_ASSERT_EQUAL_STRING("INVALID_ARG", odx_status_str(ODX_ERR_INVALID_ARG));
    TEST_ASSERT_EQUAL_STRING("READ_ONLY", odx_status_str(ODX_ERR_READ_ONLY));
    TEST_ASSERT_EQUAL_STRING("OUT_OF_RANGE", odx_status_str(ODX_ERR_OUT_OF_RANGE));
    TEST_ASSERT_EQUAL_STRING("SBO_NOT_ARMED", odx_status_str(ODX_ERR_SBO_NOT_ARMED));
    TEST_ASSERT_EQUAL_STRING("TOO_LARGE", odx_status_str(ODX_ERR_TOO_LARGE));
    TEST_ASSERT_EQUAL_STRING("UNKNOWN", odx_status_str((odx_status_t)-999));

    /* ABI stamp checked before zeroing target struct */
    odx_session_t sess;
    memset(&sess, 0xA5, sizeof(sess));
    odx_session_cfg_t scfg;
    memset(&scfg, 0, sizeof(scfg));
    scfg.node_id = 1U;
    scfg.boot_id = 0x10U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_init_abi(&sess, &scfg, ODX_SESSION_ABI_STAMP_ ^ 1ULL));
    TEST_ASSERT_EQUAL_UINT8(0xA5U, ((const uint8_t *)&sess)[0]);

    odx_link_t lnk;
    odx_link_cfg_t lcfg;
    odx_link_cfg_init(&lcfg, 1U, 0x10U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_init_abi(&lnk, &lcfg, ODX_ABI_STAMP ^ 1ULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_init(NULL, &lcfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_start_static(NULL, NULL, 1U, 1U, NULL, NULL, NULL, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_start_static_abi(&lnk, NULL, 1U, 1U, NULL, NULL, NULL, NULL,
                                                                           NULL, NULL, ODX_ABI_STAMP ^ 1ULL));
    TEST_ASSERT_EQUAL_UINT32(0U, odx_link_now_ms(NULL));

    static uint8_t tr_rx[ODX_DEFAULT_FRAME_SIZE * 2U];
    static uint8_t tr_tx[ODX_DEFAULT_FRAME_SIZE];
    odx_transport_t tr;
    memset(&tr, 0, sizeof(tr));
    tr.caps = ODX_TRANSPORT_CAP_RELIABLE_PIPE;
    tr.send_reliable = stub_transport_send;
    tr.get_tick_ms = stub_transport_tick_ms;
    odx_link_cfg_init(&lcfg, 1U, 0x123U);
    lcfg.transport = &tr;
    lcfg.pipe_rx_buf = tr_rx;
    lcfg.pipe_rx_buf_cap = sizeof(tr_rx);
    lcfg.pipe_tx_buf = tr_tx;
    lcfg.pipe_tx_buf_cap = sizeof(tr_tx);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &lcfg));
    TEST_ASSERT_EQUAL_UINT32(9876U, odx_link_now_ms(&lnk));
}

void test_tagged_mode_flags_reject_raw_access_bits(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    ODX_LINK_STATIC(node, 16, 256);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, ODX_START_PIPE(node, 1U, 0x1111U, &bus.pipe_io_a, &bus.ctx_a));

    float f = 1.0F;
    uint32_t u = 0U;
    ob_c11_app_t app;
    memset(&app, 0, sizeof(app));

    /* Untagged legacy ODX_LINK_SBO / ODX_RO / ODX_RW / bare tag must fail closed */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_param(&node, &f, "bad1", (odx_mode_flags_t)ODX_LINK_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_param(&node, &u, "bad2", (odx_mode_flags_t)ODX_RO));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_param(&node, &u, "bad3", (odx_mode_flags_t)ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_param(&node, &f, "bad4", (odx_mode_flags_t)0x8000U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_param(&node, &f, "bad5", (odx_mode_flags_t)0x8040U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_stream(&node, &f, "bs", 0U, (odx_mode_flags_t)ODX_LINK_RELIABLE));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cmd(&node, "bc", on_ob_cal, &app, (odx_mode_flags_t)ODX_LINK_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_param_range(&node, &f, "br", 0.0F, 5.0F, (odx_mode_flags_t)0x80U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_param(&node, &f, "bad_rw_ro", ODX_MODE_READ_WRITE | ODX_MODE_READ_ONLY));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_param(&node, &f, "bad_ro_sbo", ODX_MODE_READ_ONLY | ODX_MODE_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_param(&node, &f, "bad_rel", ODX_MODE_RELIABLE));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_stream(&node, &f, "bs_sbo", 0U, ODX_MODE_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_stream(&node, &f, "bs_rw_ro", 0U, ODX_MODE_READ_WRITE | ODX_MODE_READ_ONLY));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_stream(&node, &f, "bs_wr_ro", 0U, ODX_MODE_WRITABLE_RATE | ODX_MODE_READ_ONLY));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cmd(&node, "bad_cmd_ro", on_ob_cal, &app, ODX_MODE_READ_ONLY));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_param(&node, &f, "", ODX_MODE_READ_WRITE));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_set_unit_name(NULL, "ok_sbo", ODX_UNIT_VOLT, 0));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_set_unit_name(&node, "", ODX_UNIT_VOLT, 0));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, odx_set_unit_name(&node, "missing", ODX_UNIT_VOLT, 0));

    /* Tagged valid combinations work cleanly without false bit collisions */
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_param_range(&node, &f, "ok_sbo", 0.0F, 10.0F, ODX_MODE_READ_WRITE | ODX_MODE_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_set_unit_name(&node, "ok_sbo", ODX_UNIT_VOLT, 0));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_param(&node, &f, "ok_def", 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream(&node, &f, "ok_s_def", 0U, 0U));
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_stream(&node, &f, "ok_s_crit", 0U, ODX_MODE_CRITICAL | ODX_MODE_WRITABLE_RATE | ODX_MODE_RELIABLE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream_rx(&node, &f, "rx_s"));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_stream_rx(&node, &f, "rx_s"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cmd(&node, "ok_cmd", on_ob_cal, &app, ODX_MODE_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cmd(&node, "ok_cmd_def", on_ob_cal, &app, 0U));
    const odx_link_entry_t *pe = odx_link_find_entry(&node, odx_link_name_id("ok_sbo"), ODX_LINK_KIND_PARAM);
    TEST_ASSERT_NOT_NULL(pe);
    TEST_ASSERT_TRUE((pe->flags & ODX_LINK_SBO) != 0U);
}

void test_one_button_c11_static_pipe_all_11_scalars_and_verbs(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    ODX_LINK_STATIC(srv, 32, 256);
    ODX_LINK_STATIC(cli, 32, 256);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, ODX_START_PIPE(srv, 1U, 0xA001U, &bus.pipe_io_a, &bus.ctx_a));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, ODX_START_PIPE(cli, 2U, 0xB001U, &bus.pipe_io_b, &bus.ctx_b));

    bool vb = false;
    int8_t vi8 = -5;
    uint8_t vu8 = 10U;
    int16_t vi16 = -200;
    uint16_t vu16 = 500U;
    int32_t vi32 = -1000;
    uint32_t vu32 = 2000U;
    int64_t vi64 = -300000LL;
    uint64_t vu64 = 400000ULL;
    float vf32 = 1.25F;
    double vf64 = 2.5;
    ob_state_t vs = OB_IDLE;
    int8_t ro_i8 = 7;

    bool rb = false;
    int8_t ri8 = 0;
    uint8_t ru8 = 0U;
    int16_t ri16 = 0;
    uint16_t ru16 = 0U;
    int32_t ri32 = 0;
    uint32_t ru32 = 0U;
    int64_t ri64 = 0;
    uint64_t ru64 = 0ULL;
    float rf32 = 0.0F;
    double rf64 = 0.0;
    ob_state_t rs = OB_IDLE;
    ob_c11_app_t app;
    memset(&app, 0, sizeof(app));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_param(&srv, &vb, "pb", ODX_MODE_READ_WRITE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_param(&srv, &vi8, "pi8", ODX_MODE_READ_WRITE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_param(&srv, &vu8, "pu8", ODX_MODE_READ_WRITE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_param(&srv, &vi16, "pi16", ODX_MODE_READ_WRITE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_param(&srv, &vu16, "pu16", ODX_MODE_READ_WRITE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_param(&srv, &vf32, "pf32", ODX_MODE_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_param(&srv, &ro_i8, "pro", ODX_MODE_READ_ONLY));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_param_enum(&srv, &vs, "ps", ob_state_t, ODX_MODE_READ_WRITE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cmd(&srv, "cal", on_ob_cal, &app, ODX_MODE_SBO));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream(&srv, &vb, "sb", 0U, ODX_MODE_RELIABLE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream(&srv, &vi8, "si8", 0U, ODX_MODE_RELIABLE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream(&srv, &vu8, "su8", 0U, ODX_MODE_RELIABLE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream(&srv, &vi16, "si16", 0U, ODX_MODE_RELIABLE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream(&srv, &vu16, "su16", 0U, ODX_MODE_RELIABLE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream(&srv, &vi32, "si32", 0U, ODX_MODE_RELIABLE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream(&srv, &vu32, "su32", 0U, ODX_MODE_RELIABLE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream(&srv, &vi64, "si64", 0U, ODX_MODE_RELIABLE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream(&srv, &vu64, "su64", 0U, ODX_MODE_RELIABLE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream(&srv, &vf32, "sf32", 0U, ODX_MODE_RELIABLE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream(&srv, &vf64, "sf64", 0U, ODX_MODE_RELIABLE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream_enum(&srv, &vs, "ss", ob_state_t, 0U, ODX_MODE_RELIABLE));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream_rx(&cli, &rb, "sb"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream_rx(&cli, &ri8, "si8"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream_rx(&cli, &ru8, "su8"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream_rx(&cli, &ri16, "si16"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream_rx(&cli, &ru16, "su16"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream_rx(&cli, &ri32, "si32"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream_rx(&cli, &ru32, "su32"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream_rx(&cli, &ri64, "si64"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream_rx(&cli, &ru64, "su64"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream_rx(&cli, &rf32, "sf32"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream_rx(&cli, &rf64, "sf64"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream_rx_enum(&cli, &rs, "ss", ob_state_t));

    /* Push all 11 scalar types + enum using odx_push / odx_push_enum */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_push(&srv, "sb", (bool)true));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_push(&srv, "si8", (int8_t)-42));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_push(&srv, "su8", (uint8_t)250U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_push(&srv, "si16", (int16_t)-12345));
    pump_ob(&bus, &srv, &cli, 20);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_push(&srv, "su16", (uint16_t)60000U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_push(&srv, "si32", (int32_t)-987654));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_push(&srv, "su32", (uint32_t)123456U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_push(&srv, "si64", (int64_t)-9000000LL));
    pump_ob(&bus, &srv, &cli, 20);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_push(&srv, "su64", (uint64_t)9000000ULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_push(&srv, "sf32", 3.5F));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_push(&srv, "sf64", 6.25));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_push_enum(&srv, "ss", OB_RUN));
    pump_ob(&bus, &srv, &cli, 20);
    TEST_ASSERT_TRUE(rb);
    TEST_ASSERT_EQUAL_INT8(-42, ri8);
    TEST_ASSERT_EQUAL_UINT8(250U, ru8);
    TEST_ASSERT_EQUAL_INT16(-12345, ri16);
    TEST_ASSERT_EQUAL_UINT16(60000U, ru16);
    TEST_ASSERT_EQUAL_INT32(-987654, ri32);
    TEST_ASSERT_EQUAL_UINT32(123456U, ru32);
    TEST_ASSERT_EQUAL_INT64(-9000000LL, ri64);
    TEST_ASSERT_EQUAL_UINT64(9000000ULL, ru64);
    TEST_ASSERT_FLOAT_WITHIN(1e-4F, 3.5F, rf32);
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 6.25, rf64);
    TEST_ASSERT_EQUAL_INT(OB_RUN, rs);

    /* odx_set, odx_set_enum, odx_get, odx_call + READ_ONLY / OUT_OF_RANGE checks */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_set(&cli, "pf32", 9.5F, on_ob_cmd, &app));
    pump_ob(&bus, &srv, &cli, 20);
    TEST_ASSERT_TRUE(app.cmd_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, app.cmd_st);
    TEST_ASSERT_FLOAT_WITHIN(1e-4F, 9.5F, vf32);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_get(&cli, "pf32", on_ob_get, &app));
    pump_ob(&bus, &srv, &cli, 20);
    TEST_ASSERT_TRUE(app.get_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, app.get_st);
    odx_link_val_t f32_conv;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&app.get_val, (uint8_t)ODX_VAL_F32, &f32_conv));
    TEST_ASSERT_FLOAT_WITHIN(1e-4F, 9.5F, f32_conv.v.f32);

    app.cmd_done = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_set_enum(&cli, "ps", OB_FAULT, on_ob_cmd, &app));
    pump_ob(&bus, &srv, &cli, 20);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, app.cmd_st);
    TEST_ASSERT_EQUAL_INT(OB_FAULT, vs);

    app.cmd_done = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_call(&cli, "cal", 77, on_ob_cmd, &app));
    pump_ob(&bus, &srv, &cli, 20);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, app.cmd_st);
    TEST_ASSERT_EQUAL_INT64(77, app.last_cmd_arg);

    app.cmd_done = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_set(&cli, "pro", (int8_t)12, on_ob_cmd, &app));
    pump_ob(&bus, &srv, &cli, 20);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_READ_ONLY, app.cmd_st);

    app.cmd_done = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_set(&cli, "pi8", (int32_t)200, on_ob_cmd, &app));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_set(&cli, "pi8", (int32_t)201, on_ob_cmd, &app));
    pump_ob(&bus, &srv, &cli, 20);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, app.cmd_st);

    app.cmd_done = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_send_name(&cli, "cal", 55, true, 500U, on_ob_cmd, &app));
    pump_ob(&bus, &srv, &cli, 20);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, app.cmd_st);
    TEST_ASSERT_EQUAL_INT64(55, app.last_cmd_arg);

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_push(NULL, "sb", (bool)true));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_push(&srv, "", (bool)true));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_push(&srv, "missing", (bool)true));
}

void test_one_button_dual_and_tick_sources(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    ODX_LINK_STATIC(dn, 16, 256);
    ODX_LINK_STATIC(dh, 16, 256);
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            ODX_START_DUAL(dn, 1U, 0x33U, &bus.dgram_io_a, &bus.ctx_a, &bus.pipe_io_a, &bus.ctx_a));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_start_static(&dh, &dh_bufs_, 2U, 0x44U, &bus.dgram_io_b, &bus.ctx_b,
                                                          &bus.pipe_io_b, &bus.ctx_b, NULL, NULL));
    bus.now_ms = 1234U;
    TEST_ASSERT_EQUAL_UINT32(1234U, odx_link_now_ms(&dn));
    float f = 2.0F, rf = 0.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream(&dn, &f, "df", 0U, ODX_MODE_FAST));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream_rx(&dh, &rf, "df"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_push(&dn, "df", 8.75F));
    pump_ob(&bus, &dn, &dh, 10);
    TEST_ASSERT_FLOAT_WITHIN(1e-4F, 8.75F, rf);
}

static int32_t ob_c11_reader(void *ctx, uint32_t off, uint8_t *dst, uint16_t len) {
    const uint8_t *src = (const uint8_t *)ctx;
    if (off >= 6U) { return 0; }
    uint16_t take = ((6U - off) < (uint32_t)len) ? (uint16_t)(6U - off) : len;
    memcpy(dst, src + off, take);
    return (int32_t)take;
}

typedef struct {
    size_t buf_len;
    uint32_t blob_commits;
    uint32_t blob_bytes;
} ob_xfer_ctx_t;

static void on_ob_buf_ready(void *ctx, uint16_t id, const uint8_t *d, size_t len, odx_status_t st) {
    (void)id;
    (void)d;
    if (st == ODX_OK) { ((ob_xfer_ctx_t *)ctx)->buf_len = len; }
}
static odx_status_t on_ob_blob_chunk(void *ctx, uint16_t id, uint32_t off, const uint8_t *d, uint16_t len) {
    (void)id;
    (void)off;
    (void)d;
    ((ob_xfer_ctx_t *)ctx)->blob_bytes += (uint32_t)len;
    return ODX_OK;
}
static odx_status_t on_ob_blob_commit(void *ctx, uint16_t id, uint32_t total, uint32_t crc) {
    (void)id;
    (void)total;
    (void)crc;
    ((ob_xfer_ctx_t *)ctx)->blob_commits++;
    return ODX_OK;
}

#if ODX_MOD_PERSIST
static odx_status_t ob_nv_rd(void *ctx, uint8_t slot, uint32_t off, uint8_t *dst, size_t len) {
    memcpy(dst, ((const uint8_t *)ctx) + ((size_t)slot * 256U) + off, len);
    return ODX_OK;
}
static odx_status_t ob_nv_wr(void *ctx, uint8_t slot, const uint8_t *src, size_t len) {
    memcpy(((uint8_t *)ctx) + ((size_t)slot * 256U), src, len);
    return ODX_OK;
}
#endif
#if ODX_MOD_OTA
static odx_status_t ob_fl_er(void *ctx, uint32_t sz) {
    (void)sz;
    *(bool *)ctx = true;
    return ODX_OK;
}
static odx_status_t ob_fl_wr(void *ctx, uint32_t off, const uint8_t *d, size_t len) {
    (void)ctx;
    (void)off;
    (void)d;
    (void)len;
    return ODX_OK;
}
static void ob_fl_ab(void *ctx) { *(bool *)ctx = false; }
#endif
static void test_one_button_c11_flat_xfer_scope_persist_ota(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    ODX_LINK_STATIC(srv, 16, 256);
    ODX_LINK_STATIC(cli, 16, 256);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, ODX_START_PIPE(srv, 1U, 0x51U, &bus.pipe_io_a, &bus.ctx_a));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, ODX_START_PIPE(cli, 2U, 0x52U, &bus.pipe_io_b, &bus.ctx_b));
    uint8_t rx_buf[64];
    ob_xfer_ctx_t xctx = {0};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_buf(&srv, "bad_sbo", rx_buf, sizeof(rx_buf), ODX_MODE_SBO, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_buf(&srv, "bad_mix", rx_buf, sizeof(rx_buf),
                                                         ODX_MODE_READ_WRITE | ODX_MODE_READ_ONLY, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_buf(&srv, "bad_tag", rx_buf, sizeof(rx_buf), 0x8000U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_buf(&srv, "cfg_buf", rx_buf, sizeof(rx_buf), ODX_MODE_READ_WRITE, on_ob_buf_ready, &xctx));
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_blob(&srv, "log_blob", ODX_MODE_FAST, on_ob_blob_chunk, on_ob_blob_commit, NULL, &xctx));

    ob_c11_app_t app = {0};
    const uint8_t msg[6] = {1U, 2U, 3U, 4U, 5U, 6U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_send(&cli, "", msg, 6U, on_ob_cmd, &app));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send(&cli, "cfg_buf", msg, 6U, on_ob_cmd, &app));
    pump_ob(&bus, &srv, &cli, 20);
    TEST_ASSERT_TRUE(app.cmd_done);
    TEST_ASSERT_EQUAL_UINT32(6U, (uint32_t)xctx.buf_len);

    app.cmd_done = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_reader(&cli, "log_blob", 6U, ob_c11_reader, (void *)msg, on_ob_cmd, &app));
    pump_ob(&bus, &srv, &cli, 20);
    TEST_ASSERT_TRUE(app.cmd_done);
    TEST_ASSERT_EQUAL_UINT32(1U, xctx.blob_commits);
    TEST_ASSERT_EQUAL_UINT32(6U, xctx.blob_bytes);

#if ODX_MOD_SCOPE
    uint8_t sbuf[256];
    odx_scope_t sc;
    odx_scope_cfg_t scfg = {sbuf, sizeof(sbuf), 4U};
    int32_t sv = 10;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_init(&sc, &scfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_add_channel(&sc, 1U, ODX_VAL_I32, &sv));
    odx_scope_trig_cfg_t tcfg = {ODX_SCOPE_TRIG_MANUAL, 0U, 0.0, 0.0, 1U, 1U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_arm(&sc, &tcfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_tick(&sc, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_force_trigger(&sc));
    for (uint32_t t = 2U; (t < 10U) && (sc.state != ODX_SCOPE_STATE_CAPTURED); ++t) {
        (void)odx_scope_tick(&sc, t);
    }
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_send(&sc, &cli, "cfg_buf", NULL, NULL));
    pump_ob(&bus, &srv, &cli, 24);
    TEST_ASSERT_EQUAL_UINT32(odx_scope_export_size(&sc), (uint32_t)xctx.buf_len);
#endif
#if ODX_MOD_PERSIST
    uint8_t nv_mem[512] = {0}, pscratch[256];
    odx_persist_nv_io_t nvio = {ob_nv_rd, ob_nv_wr, NULL};
    odx_persist_cfg_t pcfg = {&nvio, nv_mem, pscratch, sizeof(pscratch), 256U};
    odx_persist_t pst;
    odx_persist_cmd_binding_t pbind;
    if (odx_persist_init(&pst, &pcfg) != ODX_OK) { TEST_FAIL(); }
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_bind(&pbind, &pst, &srv, "nv_save", ODX_MODE_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_call(&cli, "nv_save", 0, on_ob_cmd, &app));
    pump_ob(&bus, &srv, &cli, 20);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, app.cmd_st);
#endif
#if ODX_MOD_OTA
    bool fl_erased = false;
    const odx_ota_flash_io_t fio = {ob_fl_er, ob_fl_wr, ob_fl_ab};
    odx_ota_cfg_t ocfg = {&fio, &fl_erased, 512U, true, NULL, NULL, NULL, NULL, NULL, NULL, NULL};
    odx_ota_t ota;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_init(&ota, &ocfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_bind(&ota, &srv, "c11_ota", ODX_MODE_READ_WRITE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_bind_commit(&ota, &srv, "c11_ota_go"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send(&cli, "c11_ota", msg, sizeof(msg), on_ob_cmd, &app));
    pump_ob(&bus, &srv, &cli, 20);
    TEST_ASSERT_TRUE(fl_erased);
    TEST_ASSERT_EQUAL_INT(ODX_OTA_STATE_VERIFIED, ota.state);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_call(&cli, "c11_ota_go", 0, on_ob_cmd, &app));
    pump_ob(&bus, &srv, &cli, 20);
    TEST_ASSERT_EQUAL_INT(ODX_OTA_STATE_COMMITTED, ota.state);
#endif
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_status_str_all_codes_and_abi_guards);
    RUN_TEST(test_tagged_mode_flags_reject_raw_access_bits);
    RUN_TEST(test_one_button_c11_static_pipe_all_11_scalars_and_verbs);
    RUN_TEST(test_one_button_dual_and_tick_sources);
    RUN_TEST(test_one_button_c11_flat_xfer_scope_persist_ota);
    return UNITY_END();
}
