/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "mock_io.h"
#include "ordatrix/ordatrix.h"

typedef enum { IDLE = 0, MANUAL_TARGET = 1, REGULATOR = 2 } drive_mode_t;
ODX_ENUM(drive_mode_t, IDLE, MANUAL_TARGET, REGULATOR);

typedef enum { SIG_FAULT = -1, SIG_IDLE = 0, SIG_RUN = 1 } signed_mode_t;
ODX_ENUM(signed_mode_t, SIG_FAULT, SIG_IDLE, SIG_RUN);

typedef struct {
    int64_t cmd_arg;
    uint32_t cmd_hits;
    bool done;
    odx_status_t done_st;
    odx_nack_reason_t done_nack;
} flat_c11_app_t;

void setUp(void) {}
void tearDown(void) {}

static odx_status_t on_start_drive(void *ctx, int64_t arg) {
    flat_c11_app_t *app = (flat_c11_app_t *)ctx;
    app->cmd_arg = arg;
    app->cmd_hits++;
    return ODX_OK;
}

static void on_flat_cmd_done(void *ctx, const odx_cmd_result_t *res) {
    flat_c11_app_t *app = (flat_c11_app_t *)ctx;
    app->done = true;
    app->done_st = res->status;
    app->done_nack = res->nack_reason;
}

static void pump_bus(odx_mock_bus_t *bus, odx_link_t *a, odx_link_t *b, uint32_t ticks) {
    for (uint32_t i = 0U; i < ticks; ++i) {
        odx_mock_bus_advance_ms(bus, 2U);
        (void)odx_link_poll(a, bus->now_ms);
        (void)odx_link_poll(b, bus->now_ms);
        uint8_t pkt[ODX_MAX_FRAME_SIZE + 16U];
        uint16_t plen = 0U;
        size_t n = 0U;
        while ((n = odx_mock_pipe_pop(&bus->pipe_a_to_b, pkt, sizeof(pkt))) > 0U) {
            (void)odx_link_feed_bytes(b, pkt, n);
        }
        while ((n = odx_mock_pipe_pop(&bus->pipe_b_to_a, pkt, sizeof(pkt))) > 0U) {
            (void)odx_link_feed_bytes(a, pkt, n);
        }
        while (odx_mock_dgram_pop(&bus->dgram_a_to_b, pkt, &plen)) {
            (void)odx_link_feed_dgram(b, pkt, plen, bus->now_ms);
        }
        while (odx_mock_dgram_pop(&bus->dgram_b_to_a, pkt, &plen)) {
            (void)odx_link_feed_dgram(a, pkt, plen, bus->now_ms);
        }
    }
}

void test_flat_c11_readme_snippet_and_wire_enforcement(void) {
    static uint8_t n_dtx[512], n_rx[1024], n_tx[1024], p_dtx[512], p_rx[1024], p_tx[1024];
    static odx_link_entry_t n_entries[16], p_entries[16];
    static odx_link_rx_sample_t p_rxc[8];
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);

    odx_link_t node, peer;
    odx_link_cfg_t ncfg, pcfg;
    odx_link_cfg_init(&ncfg, 1U, 100U);
    ncfg.dgram_io = &bus.dgram_io_a;
    ncfg.dgram_io_ctx = &bus.ctx_a;
    ncfg.pipe_io = &bus.pipe_io_a;
    ncfg.pipe_io_ctx = &bus.ctx_a;
    ncfg.dgram_tx_buf = n_dtx;
    ncfg.dgram_tx_buf_cap = (uint16_t)sizeof(n_dtx);
    ncfg.pipe_rx_buf = n_rx;
    ncfg.pipe_rx_buf_cap = sizeof(n_rx);
    ncfg.pipe_tx_buf = n_tx;
    ncfg.pipe_tx_buf_cap = sizeof(n_tx);
    ncfg.entries = n_entries;
    ncfg.entries_cap = 16U;
    ncfg.expected_node_id = 2U;

    odx_link_cfg_init(&pcfg, 2U, 200U);
    pcfg.dgram_io = &bus.dgram_io_b;
    pcfg.dgram_io_ctx = &bus.ctx_b;
    pcfg.pipe_io = &bus.pipe_io_b;
    pcfg.pipe_io_ctx = &bus.ctx_b;
    pcfg.dgram_tx_buf = p_dtx;
    pcfg.dgram_tx_buf_cap = (uint16_t)sizeof(p_dtx);
    pcfg.pipe_rx_buf = p_rx;
    pcfg.pipe_rx_buf_cap = sizeof(p_rx);
    pcfg.pipe_tx_buf = p_tx;
    pcfg.pipe_tx_buf_cap = sizeof(p_tx);
    pcfg.entries = p_entries;
    pcfg.entries_cap = 16U;
    pcfg.rx_cache = p_rxc;
    pcfg.rx_cache_cap = 8U;
    pcfg.expected_node_id = 1U;

    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_init(&node, &ncfg));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_init(&peer, &pcfg));

    flat_c11_app_t app;
    memset(&app, 0, sizeof(app));
    float vbus = 24.0F, kp = 1.5F, max_current = 30.0F, rx_vbus = 0.0F;
    drive_mode_t current_mode = IDLE, mode_request = IDLE, rx_mode = IDLE;
    signed_mode_t sig_mode = SIG_IDLE;
    int32_t i_lim = 10;

    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_stream(&node, &vbus, "Bus voltage", 10U, ODX_MODE_FAST));
    TEST_ASSERT_EQUAL_INT(ODX_OK,
                          odx_stream_enum(&node, &current_mode, "Current mode", drive_mode_t, 0U, ODX_MODE_RELIABLE));
    TEST_ASSERT_EQUAL_INT(ODX_OK,
                          odx_param_enum(&node, &mode_request, "Mode request", drive_mode_t, ODX_MODE_READ_WRITE));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_param(&node, &kp, "Kp gain", ODX_MODE_READ_WRITE));
    TEST_ASSERT_EQUAL_INT(ODX_OK,
                          odx_param_range(&node, &max_current, "Max current", 0.0F, 50.0F, ODX_MODE_DOUBLE_CONFIRM));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_cmd(&node, "Start drive", on_start_drive, &app, ODX_MODE_DOUBLE_CONFIRM));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_param_enum(&node, &sig_mode, "Signed mode", signed_mode_t, ODX_MODE_READ_WRITE));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_param_range(&node, &i_lim, "Int limit", 0, 100, ODX_MODE_READ_WRITE));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_set_unit_name(&node, "Bus voltage", ODX_UNIT_VOLT, ODX_SI_NONE));

    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_stream_rx(&peer, &rx_vbus, "Bus voltage"));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_stream_rx_enum(&peer, &rx_mode, "Current mode", drive_mode_t));

    /* Check signed vs unsigned enum inference */
    const odx_link_entry_t *eu = odx_link_find_entry(&node, odx_link_name_id("Mode request"), ODX_LINK_KIND_PARAM);
    const odx_link_entry_t *es = odx_link_find_entry(&node, odx_link_name_id("Signed mode"), ODX_LINK_KIND_PARAM);
    TEST_ASSERT_NOT_NULL(eu);
    TEST_ASSERT_NOT_NULL(es);
    TEST_ASSERT_EQUAL_UINT8((((drive_mode_t)(-1) > (drive_mode_t)(0)) ? (uint8_t)ODX_VAL_U32 : (uint8_t)ODX_VAL_I32),
                            eu->val_type);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)ODX_VAL_I32, es->val_type);

    /* Non-SBO write to DoubleConfirm param rejected; SBO write succeeds; out-of-range rejected */
    odx_link_val_t v;
    v.type = (uint8_t)ODX_VAL_F32;
    v.v.f32 = 12.5F;
    app.done = false;
    TEST_ASSERT_EQUAL_INT(ODX_OK,
                          odx_link_param_set_name(&peer, "Max current", &v, false, 500U, on_flat_cmd_done, &app));
    pump_bus(&bus, &node, &peer, 20U);
    TEST_ASSERT_TRUE(app.done);
    TEST_ASSERT_EQUAL_INT(ODX_ERR_SBO_NOT_ARMED, app.done_st);

    app.done = false;
    TEST_ASSERT_EQUAL_INT(ODX_OK,
                          odx_link_param_set_name(&peer, "Max current", &v, true, 500U, on_flat_cmd_done, &app));
    pump_bus(&bus, &node, &peer, 20U);
    TEST_ASSERT_TRUE(app.done);
    TEST_ASSERT_EQUAL_INT(ODX_OK, app.done_st);
    TEST_ASSERT_FLOAT_WITHIN(1e-4F, 12.5F, max_current);

    v.v.f32 = 99.0F;
    app.done = false;
    TEST_ASSERT_EQUAL_INT(ODX_OK,
                          odx_link_param_set_name(&peer, "Max current", &v, true, 500U, on_flat_cmd_done, &app));
    pump_bus(&bus, &node, &peer, 20U);
    TEST_ASSERT_TRUE(app.done);
    TEST_ASSERT_EQUAL_INT(ODX_ERR_OUT_OF_RANGE, app.done_st);

    /* Auto-SBO by name on DoubleConfirm command */
    app.done = false;
    TEST_ASSERT_EQUAL_INT(ODX_OK,
                          odx_link_cmd_send_name_sbo(&peer, "Start drive", 42, -1, 500U, on_flat_cmd_done, &app));
    pump_bus(&bus, &node, &peer, 25U);
    TEST_ASSERT_TRUE(app.done);
    TEST_ASSERT_EQUAL_INT(ODX_OK, app.done_st);
    TEST_ASSERT_EQUAL_INT64(42, app.cmd_arg);

    /* Reliable enum push arrives at rx_mode, fast dgram arrives at rx_vbus */
    odx_link_val_t mv;
    mv.type = (uint8_t)ODX_VAL_U32;
    mv.v.u32 = (uint32_t)REGULATOR;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_push_name(&node, "Current mode", &mv, bus.now_ms, ODX_QOS_RELIABLE));
    pump_bus(&bus, &node, &peer, 25U);
    TEST_ASSERT_EQUAL_INT(REGULATOR, rx_mode);
    TEST_ASSERT_FLOAT_WITHIN(1e-4F, 24.0F, rx_vbus);
}

void test_flat_c11_conflicting_flags_and_unit_lookup(void) {
    static uint8_t dtx[512], rx[1024], tx[1024];
    static odx_link_entry_t entries[16];
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    odx_link_t link;
    odx_link_cfg_t cfg;
    odx_link_cfg_init(&cfg, 1U, 1U);
    cfg.dgram_io = &bus.dgram_io_a;
    cfg.dgram_io_ctx = &bus.ctx_a;
    cfg.pipe_io = &bus.pipe_io_a;
    cfg.pipe_io_ctx = &bus.ctx_a;
    cfg.dgram_tx_buf = dtx;
    cfg.dgram_tx_buf_cap = (uint16_t)sizeof(dtx);
    cfg.pipe_rx_buf = rx;
    cfg.pipe_rx_buf_cap = sizeof(rx);
    cfg.pipe_tx_buf = tx;
    cfg.pipe_tx_buf_cap = sizeof(tx);
    cfg.entries = entries;
    cfg.entries_cap = 16U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_init(&link, &cfg));

    float f = 1.0F;
    flat_c11_app_t app = {0};
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_param(&link, &f, "bad1", (odx_mode_flags_t)0x80U));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_param(&link, &f, "bad2", ODX_MODE_READ_WRITE | ODX_MODE_READ_ONLY));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG,
                          odx_param(&link, &f, "bad3", ODX_MODE_READ_ONLY | ODX_MODE_DOUBLE_CONFIRM));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_param(&link, &f, "bad4", ODX_MODE_RELIABLE));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_param(&link, &f, "bad5", ODX_MODE_WRITABLE_RATE));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_param(&link, &f, "bad6", ODX_MODE_CRITICAL));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_stream(&link, &f, "bad7", 10U, ODX_MODE_DOUBLE_CONFIRM));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG,
                          odx_stream(&link, &f, "bad8", 10U, ODX_MODE_READ_ONLY | ODX_MODE_WRITABLE_RATE));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_cmd(&link, "bad9", on_start_drive, &app, ODX_MODE_RELIABLE));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_cmd(&link, "bad10", on_start_drive, &app, ODX_MODE_READ_ONLY));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_cmd(&link, "bad11", on_start_drive, &app, ODX_MODE_WRITABLE_RATE));
    TEST_ASSERT_EQUAL_UINT16(0U, link.entry_count);

    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_set_unit_name(&link, "", ODX_UNIT_VOLT, ODX_SI_NONE));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_SCHEMA_UNKNOWN, odx_set_unit_name(&link, "missing", ODX_UNIT_VOLT, ODX_SI_NONE));

    /* Conflicting read_only + sbo/double_confirm via odx_param_opts_t */
    odx_param_opts_t ro_sbo = {0};
    ro_sbo.read_only = true;
    ro_sbo.sbo = true;
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_param_add(&link, "ro_sbo", ODX_VAL_F32, &f, &ro_sbo));
    odx_param_opts_t ro_dc = {0};
    ro_dc.read_only = true;
    ro_dc.double_confirm = true;
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_param_add(&link, "ro_dc", ODX_VAL_F32, &f, &ro_dc));

    /* Narrow scalar parity in odx_param_range */
    int8_t ni8 = 5;
    uint8_t nu8 = 10U;
    int16_t ni16 = -50;
    uint16_t nu16 = 500U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_param_range(&link, &ni8, "ni8", (int8_t)-10, (int8_t)10, ODX_MODE_READ_WRITE));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_param_range(&link, &nu8, "nu8", (uint8_t)0U, (uint8_t)20U, ODX_MODE_READ_WRITE));
    TEST_ASSERT_EQUAL_INT(ODX_OK,
                          odx_param_range(&link, &ni16, "ni16", (int16_t)-100, (int16_t)100, ODX_MODE_READ_WRITE));
    TEST_ASSERT_EQUAL_INT(ODX_OK,
                          odx_param_range(&link, &nu16, "nu16", (uint16_t)0U, (uint16_t)1000U, ODX_MODE_READ_WRITE));
    const odx_link_entry_t *ei8 = odx_link_find_entry(&link, odx_link_name_id("ni8"), ODX_LINK_KIND_PARAM);
    TEST_ASSERT_NOT_NULL(ei8);
    TEST_ASSERT_EQUAL_UINT8(1U, ei8->bound_size);
    odx_link_val_t bad_u8 = {0};
    bad_u8.type = (uint8_t)ODX_VAL_U32;
    bad_u8.v.u32 = 300U;
    TEST_ASSERT_NOT_EQUAL(
        ODX_OK,
        odx_link_entry_check_limits(odx_link_find_entry(&link, odx_link_name_id("nu8"), ODX_LINK_KIND_PARAM), &bad_u8));
}

void test_flat_api_guards_periodic_reliable_streams_and_sbo(void) {
    static uint8_t n_rx[1024], n_tx[1024], p_rx[1024], p_tx[1024];
    static odx_link_entry_t n_entries[16], p_entries[16];
    static odx_link_rx_sample_t p_rxc[8];
    static odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);

    /* Pipe-only links (has_dgram_tx = false) with CAP_NONE vs CAP_RELIABLE_PIPE */
    static odx_link_t node, peer;
    odx_link_cfg_t ncfg, pcfg;
    odx_link_cfg_init(&ncfg, 1U, 100U);
    ncfg.pipe_io = &bus.pipe_io_a;
    ncfg.pipe_io_ctx = &bus.ctx_a;
    ncfg.pipe_rx_buf = n_rx;
    ncfg.pipe_rx_buf_cap = sizeof(n_rx);
    ncfg.pipe_tx_buf = n_tx;
    ncfg.pipe_tx_buf_cap = sizeof(n_tx);
    ncfg.entries = n_entries;
    ncfg.entries_cap = 16U;
    ncfg.pipe_req_timeout_ms = 100U;
    pcfg = ncfg;
    pcfg.node_id = 2U;
    pcfg.boot_id = 200U;
    pcfg.pipe_io = &bus.pipe_io_b;
    pcfg.pipe_io_ctx = &bus.ctx_b;
    pcfg.pipe_rx_buf = p_rx;
    pcfg.pipe_rx_buf_cap = sizeof(p_rx);
    pcfg.pipe_tx_buf = p_tx;
    pcfg.pipe_tx_buf_cap = sizeof(p_tx);
    pcfg.entries = p_entries;
    pcfg.rx_cache = p_rxc;
    pcfg.rx_cache_cap = 8U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_init(&node, &ncfg));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_init(&peer, &pcfg));

    /* Flat helper error guards & odx_set_unit_name branches */
    int32_t p32 = 1;
    odx_link_val_t minv = {.type = ODX_VAL_I32, .v.i32 = 0};
    odx_link_val_t maxv = {.type = ODX_VAL_I32, .v.i32 = 10};
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_param_range_val(&node, "r1", ODX_VAL_I32, &p32, 4U, NULL, &maxv,
                                                                        ODX_MODE_READ_WRITE));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_param_range_val(&node, "r2", ODX_VAL_I32, &p32, 4U, &minv, NULL,
                                                                        ODX_MODE_READ_WRITE));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG,
                          odx_link_param_enum_flat(&node, "ef", ODX_VAL_I32, &p32, NULL, 4U, (odx_mode_flags_t)0x80U));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_stream_enum_flat(&node, "sf", ODX_VAL_I32, &p32, NULL, 4U, 10U,
                                                                         (odx_mode_flags_t)0x80U));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_cmd(&node, "badc", on_start_drive, NULL, (odx_mode_flags_t)0x80U));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_set_unit_name(NULL, "a", ODX_UNIT_VOLT, ODX_SI_NONE));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_set_unit_name(&node, NULL, ODX_UNIT_VOLT, ODX_SI_NONE));

    /* Double-confirm flat param + cmd, reliable periodic stream, & rx lookup */
    flat_c11_app_t app = {0};
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_param(&node, &p32, "dc_p", ODX_MODE_DOUBLE_CONFIRM));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_param(&peer, &p32, "dc_p", ODX_MODE_DOUBLE_CONFIRM));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_cmd(&node, "dc_c", on_start_drive, &app, ODX_MODE_DOUBLE_CONFIRM));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_stream(&node, &p32, "rel_p", 20U, ODX_MODE_RELIABLE | ODX_MODE_CRITICAL));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_rx_add(&peer, "rel_p", ODX_VAL_I32, NULL, 0U));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_set_unit_name(&node, "rel_p", ODX_UNIT_WATT, ODX_SI_KILO));

    /* Pipe-only link polls & waits on periodic reliable stream (event_push commit) */
    TEST_ASSERT_EQUAL_UINT32(0U, odx_link_next_wait(&node, bus.now_ms));
    pump_bus(&bus, &node, &peer, 12U);
    odx_link_val_t lv = {0};
    uint32_t ltick = 0U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_last_name(&peer, "rel_p", &lv, &ltick));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_stream_last_name(NULL, "rel_p", &lv, &ltick));
    TEST_ASSERT_GREATER_THAN_UINT32(0U, odx_link_next_wait(&node, bus.now_ms));

    /* Concurrent auto_sbo TX_BUSY & NULL link exec_auto_sbo guard + non-NULL callback */
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_param(&node, &p32, "norm_p", ODX_MODE_READ_WRITE));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_param(&peer, &p32, "norm_p", ODX_MODE_READ_WRITE));
    odx_link_val_t nv = {.type = ODX_VAL_I32, .v.i32 = 99};
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_set_name_sbo(&peer, "norm_p", &nv, -1, 100U, on_flat_cmd_done, &app));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_TX_BUSY,
                          odx_link_param_set_name_sbo(&peer, "norm_p", &nv, -1, 100U, on_flat_cmd_done, &app));
    pump_bus(&bus, &node, &peer, 12U);
    TEST_ASSERT_TRUE(app.done);

    /* Reliable pipe cap path for odx_link_send_entry_reliable + poll_streams */
    node.eff_transport_caps = ODX_TRANSPORT_CAP_RELIABLE_PIPE;
    odx_mock_bus_advance_ms(&bus, 40U);
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_poll(&node, bus.now_ms));

    /* Additional flat / opts / stream_val_qos / auto_sbo_done branches */
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_param(&node, &p32, "ro_ok", ODX_MODE_READ_ONLY));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_stream(&node, &p32, "swr", 10U, ODX_MODE_WRITABLE_RATE));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG,
                          odx_param_range(&node, &p32, "bad_r", (int32_t)0, (int32_t)10, (odx_mode_flags_t)0x80U));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_param_get_name(&node, "", 50U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_stream_push_name(NULL, "rel_p", &lv, 0U, ODX_QOS_RELIABLE));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_stream_push_name(&node, "rel_p", NULL, 0U, ODX_QOS_RELIABLE));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_stream_last_name(&peer, "", &lv, &ltick));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_stream_add(&node, "rel_p", ODX_VAL_I32, &p32, NULL));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_log_at(NULL, ODX_LOG_INFO, 1U, "hi"));

    /* Auto-SBO with arg == 0 and escalated execution failure when user_cb != NULL */
    app.done = false;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_cmd(&peer, "arg0_c", on_start_drive, &app, ODX_MODE_DOUBLE_CONFIRM));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_cmd_send_name_sbo(&node, "arg0_c", 0, -1, 100U, on_flat_cmd_done, &app));
    bus.pipe_a_to_b.stalled = true;
    uint8_t nack_pl[ODX_NACK_PAYLOAD_SIZE];
    odx_le_write_i32(&nack_pl[0], (int32_t)ODX_ERR_SBO_NOT_ARMED);
    odx_le_write_u16(&nack_pl[4], (uint16_t)ODX_NACK_SBO_NOT_ARMED);
    odx_le_write_u16(&nack_pl[6], 0U);
    odx_hdr_t nh = {ODX_FRAME_MAGIC,
                    ODX_PROTO_VERSION,
                    ODX_MSG_NACK,
                    2U,
                    ODX_FLAG_IS_RESPONSE,
                    1U,
                    node.session.client_txn.active_req_id,
                    bus.now_ms,
                    node.auto_sbo_cmd_id,
                    ODX_NACK_PAYLOAD_SIZE};
    uint8_t wire[128];
    uint16_t wl = 0U;
    TEST_ASSERT_EQUAL_INT(ODX_OK,
                          odx_frame_encode(ODX_CHANNEL_PIPE, 256U, &nh, nack_pl, wire, sizeof(wire), &wl, NULL));
    bus.pipe_a_to_b.force_error = ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_feed_bytes(&node, wire, wl));
    TEST_ASSERT_TRUE(app.done);

    /* Unlinked link without pipe returns ODX_ERR_INVALID_ARG on QoS logs / streams / auto_sbo */
    odx_link_t nopipe;
    odx_link_cfg_t np_cfg = {0};
    np_cfg.entries = n_entries;
    np_cfg.entries_cap = 16U;
    np_cfg.node_id = 3U;
    np_cfg.boot_id = 1U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_init(&nopipe, &np_cfg));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_log_at(&nopipe, ODX_LOG_INFO, 1U, "np"));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_log_n_qos(&nopipe, ODX_LOG_INFO, "np", 2U, ODX_QOS_RELIABLE));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG,
                          odx_link_param_set_name_sbo(&nopipe, "norm_p", &nv, -1, 10U, NULL, NULL));

    /* Pending event ACK with 4-byte non-zero status does not commit reliable stream */
    static odx_link_t ev_lnk;
    static odx_link_entry_t ev_ent[4];
    static uint8_t ev_rx[1024], ev_tx[1024];
    static odx_mock_bus_t ev_bus;
    odx_mock_bus_init(&ev_bus, false);
    odx_link_cfg_t ec = ncfg;
    ec.pipe_io = &ev_bus.pipe_io_a;
    ec.pipe_io_ctx = &ev_bus.ctx_a;
    ec.pipe_rx_buf = ev_rx;
    ec.pipe_rx_buf_cap = sizeof(ev_rx);
    ec.pipe_tx_buf = ev_tx;
    ec.pipe_tx_buf_cap = sizeof(ev_tx);
    ec.entries = ev_ent;
    ec.entries_cap = 4U;
    ec.pipe_req_timeout_ms = 0U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_init(&ev_lnk, &ec));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_stream(&ev_lnk, &p32, "ev_s", 0U, ODX_MODE_RELIABLE));
    odx_link_val_t evv = {.type = ODX_VAL_I32, .v.i32 = 55};
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_push_name(&ev_lnk, "ev_s", &evv, 1U, ODX_QOS_RELIABLE));
    uint8_t ack4[4];
    odx_le_write_i32(ack4, -9);
    odx_hdr_t ah = {ODX_FRAME_MAGIC,
                    ODX_PROTO_VERSION,
                    ODX_MSG_ACK,
                    2U,
                    ODX_FLAG_IS_RESPONSE,
                    1U,
                    ev_lnk.pending_events[0].req_id,
                    10U,
                    ODX_LINK_SYS_EVENT_PUSH,
                    4U};
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 256U, &ah, ack4, wire, sizeof(wire), &wl, NULL));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_feed_bytes(&ev_lnk, wire, wl));
    TEST_ASSERT_FALSE(ev_ent[0].has_last_tx);

    /* NULL / long name guards + exec_sbo escalation failure with done_cb != NULL and NULL */
    char too_long[ODX_LINK_REMOTE_NAME_MAX + 4U];
    memset(too_long, 'L', sizeof(too_long));
    too_long[sizeof(too_long) - 1U] = '\0';
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_param_add(&ev_lnk, NULL, ODX_VAL_I32, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_param_add(&ev_lnk, too_long, ODX_VAL_I32, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_stream_add(&ev_lnk, NULL, ODX_VAL_I32, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_cmd_add(&ev_lnk, NULL, on_start_drive, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_stream_rx_add_sized(&ev_lnk, NULL, ODX_VAL_I32, NULL, 0U, 0U));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG,
                          odx_link_stream_rx_add_sized(&ev_lnk, too_long, ODX_VAL_I32, NULL, 0U, 0U));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_param_set_name(&ev_lnk, "", &evv, false, 50U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_param_set_name(&ev_lnk, NULL, &evv, false, 50U, NULL, NULL));

    for (int with_cb = 0; with_cb < 2; ++with_cb) {
        static odx_mock_bus_t sb;
        odx_mock_bus_init(&sb, false);
        odx_pipe_io_t npio = sb.pipe_io_a;
        if (with_cb == 1) { npio.get_tick_ms = NULL; }
        static odx_link_t sn;
        static odx_link_entry_t sent[2];
        static uint8_t srx[1024], stx[1024];
        odx_link_cfg_t sc = ncfg;
        sc.pipe_io = &npio;
        sc.pipe_io_ctx = &sb.ctx_a;
        sc.pipe_rx_buf = srx;
        sc.pipe_rx_buf_cap = sizeof(srx);
        sc.pipe_tx_buf = stx;
        sc.pipe_tx_buf_cap = sizeof(stx);
        sc.entries = sent;
        sc.entries_cap = 2U;
        TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_init(&sn, &sc));
        app.done = false;
        TEST_ASSERT_EQUAL_INT(
            ODX_OK, odx_link_cmd_send_name_sbo(&sn, "esc_fail", 1, -1, 50U, with_cb ? on_flat_cmd_done : NULL, &app));
        sn.session.tx_count = sizeof(stx);
        sb.pipe_a_to_b.force_error = ODX_ERR_IO;
        nh.seq_or_req_id = sn.session.client_txn.active_req_id;
        nh.schema_or_cmd = sn.auto_sbo_cmd_id;
        TEST_ASSERT_EQUAL_INT(ODX_OK,
                              odx_frame_encode(ODX_CHANNEL_PIPE, 256U, &nh, nack_pl, wire, sizeof(wire), &wl, NULL));
        TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_feed_bytes(&sn, wire, wl));
        TEST_ASSERT_TRUE(with_cb ? app.done : !app.done);
    }

    uint8_t ro_rx[8] = {0};
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_buf(NULL, "b", ro_rx, 8U, ODX_MODE_READ_WRITE, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_blob(NULL, "bl", ODX_MODE_READ_WRITE, NULL, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_buf(&ev_lnk, "ro_b", NULL, 0U, ODX_MODE_READ_ONLY, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_send(NULL, "ro_b", ro_rx, 1U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_send_reader(NULL, "ro_b", 1U, NULL, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_send(&ev_lnk, "ro_b", ro_rx, 4U, NULL, NULL));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_flat_c11_readme_snippet_and_wire_enforcement);
    RUN_TEST(test_flat_c11_conflicting_flags_and_unit_lookup);
    RUN_TEST(test_flat_api_guards_periodic_reliable_streams_and_sbo);
    return UNITY_END();
}
