/* SPDX-License-Identifier: Apache-2.0 */
#include "mock_io.h"

#include <string.h>
#include <unity.h>

typedef struct {
    int32_t limit_p;
    float stream_src;
    float stream_rx_v;
    int64_t last_cmd_arg;
    uint32_t stream_cb_count;
    uint16_t last_stream_id;
    odx_link_val_t last_stream_val;
    uint32_t last_stream_tick;
    uint32_t log_cb_count;
    char last_log[64];
} qos_test_app_t;

static odx_status_t qos_cmd_handler(void *ctx, int64_t arg) {
    qos_test_app_t *app = (qos_test_app_t *)ctx;
    app->last_cmd_arg = arg;
    return ODX_OK;
}

static void qos_on_stream(void *ctx, uint16_t id, uint32_t tick_ms, const odx_link_val_t *val) {
    qos_test_app_t *app = (qos_test_app_t *)ctx;
    app->stream_cb_count++;
    app->last_stream_id = id;
    app->last_stream_tick = tick_ms;
    if (val != NULL) { app->last_stream_val = *val; }
}

static void qos_on_log(void *ctx, odx_log_level_t lvl, uint32_t tick_ms, const char *text) {
    (void)lvl;
    (void)tick_ms;
    qos_test_app_t *app = (qos_test_app_t *)ctx;
    app->log_cb_count++;
    if (text != NULL) {
        size_t n = strlen(text);
        if (n >= sizeof(app->last_log)) { n = sizeof(app->last_log) - 1U; }
        memcpy(app->last_log, text, n);
        app->last_log[n] = '\0';
    }
}

typedef struct {
    odx_mock_bus_t bus;
    odx_link_t a;
    odx_link_t b;
    qos_test_app_t app_a;
    qos_test_app_t app_b;
    uint8_t dgram_tx_a[ODX_MAX_FRAME_SIZE];
    uint8_t dgram_tx_b[ODX_MAX_FRAME_SIZE];
    uint8_t pipe_rx_a[2U * ODX_MAX_FRAME_SIZE];
    uint8_t pipe_tx_a[2U * ODX_MAX_FRAME_SIZE];
    uint8_t pipe_rx_b[2U * ODX_MAX_FRAME_SIZE];
    uint8_t pipe_tx_b[2U * ODX_MAX_FRAME_SIZE];
    odx_link_entry_t entries_a[32];
    odx_link_entry_t entries_b[32];
    odx_link_rx_sample_t rx_a[32];
    odx_link_rx_sample_t rx_b[32];
    odx_link_callbacks_t cbs;
} qos_pair_t;

static void qos_pair_init(qos_pair_t *p, uint32_t caps, uint32_t req_tmo_ms) {
    memset(p, 0, sizeof(*p));
    odx_mock_bus_init(&p->bus, false);
    p->bus.transport_a.caps = caps;
    p->bus.transport_b.caps = caps;
    p->cbs.on_stream = qos_on_stream;
    p->cbs.on_log = qos_on_log;

    odx_link_cfg_t ca;
    odx_link_cfg_init(&ca, 1U, 100U);
    ca.transport = &p->bus.transport_a;
    ca.transport_ctx = &p->bus.ctx_a;
    ca.dgram_tx_buf = p->dgram_tx_a;
    ca.dgram_tx_buf_cap = (uint16_t)sizeof(p->dgram_tx_a);
    ca.pipe_rx_buf = p->pipe_rx_a;
    ca.pipe_rx_buf_cap = sizeof(p->pipe_rx_a);
    ca.pipe_tx_buf = p->pipe_tx_a;
    ca.pipe_tx_buf_cap = sizeof(p->pipe_tx_a);
    ca.entries = p->entries_a;
    ca.entries_cap = 32U;
    ca.rx_cache = p->rx_a;
    ca.rx_cache_cap = 32U;
    ca.callbacks = &p->cbs;
    ca.app_ctx = &p->app_a;
    ca.pipe_req_timeout_ms = req_tmo_ms;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_init(&p->a, &ca));

    odx_link_cfg_t cb = ca;
    cb.node_id = 2U;
    cb.boot_id = 200U;
    cb.transport = &p->bus.transport_b;
    cb.transport_ctx = &p->bus.ctx_b;
    cb.dgram_tx_buf = p->dgram_tx_b;
    cb.pipe_rx_buf = p->pipe_rx_b;
    cb.pipe_tx_buf = p->pipe_tx_b;
    cb.entries = p->entries_b;
    cb.rx_cache = p->rx_b;
    cb.app_ctx = &p->app_b;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_init(&p->b, &cb));
}

static void qos_pair_pump(qos_pair_t *p, uint32_t dt_ms, bool drop_a_to_b_once, bool drop_b_to_a_ack_once) {
    uint8_t buf[ODX_MAX_FRAME_SIZE + 16U];
    uint16_t dlen = 0U;
    odx_mock_bus_advance_ms(&p->bus, dt_ms);

    if (drop_a_to_b_once) { (void)odx_mock_pipe_pop(&p->bus.pipe_a_to_b, buf, sizeof(buf)); }
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_poll(&p->a, p->bus.now_ms));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_poll(&p->b, p->bus.now_ms));

    while (odx_mock_dgram_pop(&p->bus.dgram_a_to_b, buf, &dlen)) {
        TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_feed_dgram(&p->b, buf, dlen, p->bus.now_ms));
    }
    while (odx_mock_dgram_pop(&p->bus.dgram_b_to_a, buf, &dlen)) {
        TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_feed_dgram(&p->a, buf, dlen, p->bus.now_ms));
    }
    for (;;) {
        size_t got = odx_mock_pipe_pop(&p->bus.pipe_a_to_b, buf, sizeof(buf));
        if (got == 0U) { break; }
        TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_feed_bytes(&p->b, buf, got));
    }
    for (;;) {
        size_t got = odx_mock_pipe_pop(&p->bus.pipe_b_to_a, buf, sizeof(buf));
        if (got == 0U) { break; }
        if (drop_b_to_a_ack_once) {
            drop_b_to_a_ack_once = false;
            continue;
        }
        TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_feed_bytes(&p->a, buf, got));
    }
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_poll(&p->a, p->bus.now_ms));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_poll(&p->b, p->bus.now_ms));
}

void setUp(void) {}
void tearDown(void) {}

void test_name_id_deterministic_and_collision_probing(void) {
    TEST_ASSERT_EQUAL_UINT16(0U, odx_link_name_id(NULL));
    TEST_ASSERT_EQUAL_UINT16(0U, odx_link_name_id(""));

    char too_long[ODX_LINK_REMOTE_NAME_MAX + 2U];
    memset(too_long, 'x', sizeof(too_long));
    too_long[sizeof(too_long) - 1U] = '\0';
    TEST_ASSERT_EQUAL_UINT16(0U, odx_link_name_id(too_long));

    uint16_t id1 = odx_link_name_id("motor_kp");
    uint16_t id2 = odx_link_name_id("motor_kp");
    TEST_ASSERT_TRUE((id1 >= ODX_LINK_MIN_USER_ID) && (id1 <= ODX_LINK_MAX_USER_ID));
    TEST_ASSERT_EQUAL_UINT16(id1, id2);

    qos_pair_t p;
    qos_pair_init(&p, ODX_TRANSPORT_CAP_RELIABLE_PIPE, 200U);

    uint16_t target_clash = odx_link_name_id("clash_target");
    odx_param_opts_t po = {0};
    po.id = target_clash;
    po.has_limits = true;
    po.min_val = (odx_link_val_t){.type = ODX_VAL_I32, .v.i32 = -10};
    po.max_val = (odx_link_val_t){.type = ODX_VAL_I32, .v.i32 = 100};
    po.sbo = true;
    po.unit_code = (uint16_t)ODX_UNIT_AMPERE;
    po.si_prefix = (int8_t)ODX_SI_MILLI;
    p.app_a.limit_p = 25;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_add(&p.a, "first_holder", ODX_VAL_I32, &p.app_a.limit_p, &po));

    odx_param_opts_t po2 = {0};
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_add(&p.a, "clash_target", ODX_VAL_I32, NULL, &po2));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_param_add(&p.a, "clash_target", ODX_VAL_I32, NULL, &po2));

    const odx_link_entry_t *e_first = odx_link_find_entry(&p.a, target_clash, ODX_LINK_KIND_PARAM);
    TEST_ASSERT_NOT_NULL(e_first);
    TEST_ASSERT_TRUE((e_first->flags & (ODX_LINK_SBO | ODX_LINK_LIMITS)) == (ODX_LINK_SBO | ODX_LINK_LIMITS));
    TEST_ASSERT_EQUAL_UINT16((uint16_t)ODX_UNIT_AMPERE, e_first->unit_code);
    TEST_ASSERT_EQUAL_INT8((int8_t)ODX_SI_MILLI, e_first->si_prefix);

    uint16_t probed_id = (uint16_t)((target_clash == ODX_LINK_MAX_USER_ID) ? 1U : (target_clash + 1U));
    const odx_link_entry_t *e_probed = odx_link_find_entry(&p.a, probed_id, ODX_LINK_KIND_PARAM);
    TEST_ASSERT_NOT_NULL(e_probed);
    TEST_ASSERT_EQUAL_STRING("clash_target", e_probed->name);

    odx_stream_opts_t so = {0};
    so.qos = ODX_QOS_RELIABLE;
    so.deadband = 0.5;
    so.heartbeat_ms = 250U;
    so.flags = ODX_LINK_CRITICAL;
    so.unit_code = (uint16_t)ODX_UNIT_VOLT;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_add(&p.a, "bus_v", ODX_VAL_F32, &p.app_a.stream_src, &so));
    const odx_link_entry_t *e_str = odx_link_find_entry(&p.a, odx_link_name_id("bus_v"), ODX_LINK_KIND_STREAM);
    TEST_ASSERT_NOT_NULL(e_str);
    TEST_ASSERT_TRUE((e_str->flags & (ODX_LINK_RELIABLE | ODX_LINK_CRITICAL)) ==
                     (ODX_LINK_RELIABLE | ODX_LINK_CRITICAL));
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 0.5, e_str->deadband_delta);

    odx_cmd_opts_t co = {0};
    co.sbo = true;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_cmd_add(&p.a, "zero", qos_cmd_handler, &p.app_a, &co));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_rx_add(&p.b, "bus_v", ODX_VAL_F32, &p.app_b.stream_rx_v, 0U));
}

void test_reliable_qos_pipe_and_replay_window_isolation(void) {
    qos_pair_t p;
    qos_pair_init(&p, ODX_TRANSPORT_CAP_RELIABLE_PIPE, 500U);

    odx_stream_opts_t fast_o = {0};
    fast_o.qos = ODX_QOS_BEST_EFFORT;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_add(&p.a, "fast", ODX_VAL_F32, &p.app_a.stream_src, &fast_o));

    odx_stream_opts_t rel_o = {0};
    rel_o.qos = ODX_QOS_RELIABLE;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_add(&p.a, "crit", ODX_VAL_F32, &p.app_a.stream_src, &rel_o));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_rx_add(&p.b, "crit", ODX_VAL_F32, &p.app_b.stream_rx_v, 0U));

    for (uint32_t i = 1U; i <= 120U; ++i) {
        odx_link_val_t v = {.type = ODX_VAL_F32, .v.f32 = (float)i};
        TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_push_name(&p.a, "fast", &v, 5000U + i, ODX_QOS_BEST_EFFORT));
        TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_flush(&p.a));
        qos_pair_pump(&p, 1U, false, false);
    }

    /* Older tick on reliable channel after >100 dgrams must NOT be dropped as stale */
    odx_link_val_t rel_v = {.type = ODX_VAL_F32, .v.f32 = 88.25F};
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_push_name(&p.a, "crit", &rel_v, 10U, ODX_QOS_RELIABLE));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_log_n_qos(&p.a, ODX_LOG_WARN, "pipe_evt", 8U, ODX_QOS_RELIABLE));
    for (int step = 0; step < 6; ++step) {
        qos_pair_pump(&p, 2U, false, false);
    }

    TEST_ASSERT_FLOAT_WITHIN(0.001F, 88.25F, p.app_b.stream_rx_v);
    TEST_ASSERT_EQUAL_UINT32(1U, p.app_b.log_cb_count);
    TEST_ASSERT_EQUAL_STRING("pipe_evt", p.app_b.last_log);

    odx_link_val_t got;
    uint32_t got_tick = 0U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_last_name(&p.b, "crit", &got, &got_tick));
    TEST_ASSERT_FLOAT_WITHIN(0.001F, 88.25F, got.v.f32);
    TEST_ASSERT_EQUAL_UINT32(10U, got_tick);
}

void test_event_push_unconfirmed_link_retry_ack_and_dedup(void) {
    qos_pair_t p;
    qos_pair_init(&p, ODX_TRANSPORT_CAP_NONE, 40U);

    odx_stream_opts_t so = {0};
    so.qos = ODX_QOS_RELIABLE;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_add(&p.a, "alarm", ODX_VAL_I32, NULL, &so));

    odx_link_val_t ev = {.type = ODX_VAL_I32, .v.i32 = 777};
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_push_name(&p.a, "alarm", &ev, 100U, ODX_QOS_RELIABLE));

    /* First deliver reaches B and emits ACK back, which we drop once */
    qos_pair_pump(&p, 5U, false, true);
    TEST_ASSERT_EQUAL_UINT32(1U, p.app_b.stream_cb_count);
    TEST_ASSERT_EQUAL_INT32(777, p.app_b.last_stream_val.v.i32);

    /* Advance beyond req_timeout_ms=40 so A retries retained EVENT_PUSH; B must dedup callback */
    for (int step = 0; step < 5; ++step) {
        qos_pair_pump(&p, 15U, false, false);
    }
    TEST_ASSERT_EQUAL_UINT32(1U, p.app_b.stream_cb_count);
    TEST_ASSERT_TRUE(p.b.session.stats.idempotent_hits >= 1U);

    /* Drop outbound CMD_EXEC(0xFF03) on wire: A must retry with same req_id & orig_tick_ms=250U */
    odx_link_val_t ev2 = {.type = ODX_VAL_I32, .v.i32 = 888};
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_push_name(&p.a, "alarm", &ev2, 250U, ODX_QOS_RELIABLE));
    qos_pair_pump(&p, 5U, true, false);
    TEST_ASSERT_EQUAL_UINT32(1U, p.app_b.stream_cb_count);
    for (int step = 0; step < 6; ++step) {
        qos_pair_pump(&p, 15U, false, false);
    }
    TEST_ASSERT_EQUAL_UINT32(2U, p.app_b.stream_cb_count);
    TEST_ASSERT_EQUAL_INT32(888, p.app_b.last_stream_val.v.i32);
    TEST_ASSERT_EQUAL_UINT32(250U, p.app_b.last_stream_tick);

    /* Verify log EVENT_PUSH and >16-slot seen-ring wrap */
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_log_n_qos(&p.a, ODX_LOG_ERROR, "trip_0", 6U, ODX_QOS_RELIABLE));
    for (int step = 0; step < 4; ++step) {
        qos_pair_pump(&p, 5U, false, false);
    }
    TEST_ASSERT_EQUAL_UINT32(1U, p.app_b.log_cb_count);
    TEST_ASSERT_EQUAL_STRING("trip_0", p.app_b.last_log);

    for (uint32_t k = 1U; k <= 20U; ++k) {
        odx_link_val_t kv = {.type = ODX_VAL_I32, .v.i32 = (int32_t)k};
        TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_push_name(&p.a, "alarm", &kv, 500U + k, ODX_QOS_RELIABLE));
        qos_pair_pump(&p, 5U, false, false);
        qos_pair_pump(&p, 5U, false, false);
    }
    TEST_ASSERT_EQUAL_UINT32(22U, p.app_b.stream_cb_count);
}

static void on_nack_mismatch_cb(void *ctx, const odx_cmd_result_t *res) {
    qos_test_app_t *app = (qos_test_app_t *)ctx;
    app->stream_cb_count++;
    app->last_cmd_arg = (int64_t)res->status;
    app->last_stream_id = (uint16_t)res->nack_reason;
}

void test_critical_flags_enum_mtu_and_strict_sbo_nack(void) {
    qos_pair_t p;
    qos_pair_init(&p, ODX_TRANSPORT_CAP_NONE, 100U);

    int32_t crit_val = 0;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_bind_i32(&p.a, 50U, "crit_p", &crit_val, -10, 10,
                                                          (uint8_t)(ODX_ACCESS_RW_SBO | ODX_LINK_CRITICAL)));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_cmd_bind(&p.a, 51U, "crit_c", qos_cmd_handler, &p.app_a,
                                                    (uint8_t)(ODX_ACCESS_RW | ODX_LINK_CRITICAL)));
    const odx_link_entry_t *pe = NULL;
    const odx_link_entry_t *ce = NULL;
    for (uint16_t i = 0U; i < p.a.entry_count; ++i) {
        if (p.a.cfg.entries[i].id == 50U) { pe = &p.a.cfg.entries[i]; }
        if (p.a.cfg.entries[i].id == 51U) { ce = &p.a.cfg.entries[i]; }
    }
    TEST_ASSERT_NOT_NULL(pe);
    TEST_ASSERT_NOT_NULL(ce);
    TEST_ASSERT_TRUE((pe->flags & ODX_LINK_CRITICAL) != 0U);
    TEST_ASSERT_TRUE((ce->flags & ODX_LINK_CRITICAL) != 0U);

    /* Oversized ODX_ENUM descriptor exceeding negotiated/MTU CBOR payload fails with ODX_ERR_MTU_EXCEEDED. */
    static const odx_enum_item_t big_items[32] = {
        {0, "long_enum_entry_00"},  {1, "long_enum_entry_01"},  {2, "long_enum_entry_02"},  {3, "long_enum_entry_03"},
        {4, "long_enum_entry_04"},  {5, "long_enum_entry_05"},  {6, "long_enum_entry_06"},  {7, "long_enum_entry_07"},
        {8, "long_enum_entry_08"},  {9, "long_enum_entry_09"},  {10, "long_enum_entry_10"}, {11, "long_enum_entry_11"},
        {12, "long_enum_entry_12"}, {13, "long_enum_entry_13"}, {14, "long_enum_entry_14"}, {15, "long_enum_entry_15"},
        {16, "long_enum_entry_16"}, {17, "long_enum_entry_17"}, {18, "long_enum_entry_18"}, {19, "long_enum_entry_19"},
        {20, "long_enum_entry_20"}, {21, "long_enum_entry_21"}, {22, "long_enum_entry_22"}, {23, "long_enum_entry_23"},
        {24, "long_enum_entry_24"}, {25, "long_enum_entry_25"}, {26, "long_enum_entry_26"}, {27, "long_enum_entry_27"},
        {28, "long_enum_entry_28"}, {29, "long_enum_entry_29"}, {30, "long_enum_entry_30"}, {31, "long_enum_entry_31"},
    };
    const odx_enum_desc_t big_desc = {"OversizedEnumName", big_items, 32U};
    uint8_t ev = 0U;
    odx_param_opts_t eo = {0};
    eo.enum_def = &big_desc;
    eo.bound_size = 1U;
    TEST_ASSERT_EQUAL_INT(ODX_ERR_MTU_EXCEEDED, odx_link_param_add(&p.a, "big_e", ODX_VAL_U32, &ev, &eo));

    /* Auto-SBO only retries when NACK carries BOTH status=ODX_ERR_SBO_NOT_ARMED and reason=ODX_NACK_SBO_NOT_ARMED. */
    p.a.has_pipe = true;
    TEST_ASSERT_EQUAL_INT(ODX_OK,
                          odx_link_cmd_send_name_sbo(&p.a, "crit_c", 7, -1, 100U, on_nack_mismatch_cb, &p.app_a));
    uint8_t nack_pl[ODX_NACK_PAYLOAD_SIZE];
    odx_le_write_u16(&nack_pl[0], ODX_NACK_REJECTED);
    odx_le_write_u16(&nack_pl[2], 0U);
    odx_le_write_i32(&nack_pl[4], (int32_t)ODX_ERR_SBO_NOT_ARMED);
    odx_hdr_t nh = {ODX_FRAME_MAGIC,
                    ODX_PROTO_VERSION,
                    ODX_MSG_NACK,
                    p.b.cfg.node_id,
                    ODX_FLAG_IS_RESPONSE,
                    1U,
                    p.a.session.client_txn.active_req_id,
                    p.bus.now_ms,
                    p.a.auto_sbo_cmd_id,
                    ODX_NACK_PAYLOAD_SIZE};
    uint8_t wire[128];
    uint16_t wl = 0U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, p.a.session.effective_max_frame, &nh, nack_pl,
                                                   wire, sizeof(wire), &wl, NULL));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_feed_bytes(&p.a, wire, wl));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_poll(&p.a, p.bus.now_ms));
    TEST_ASSERT_EQUAL_UINT32(1U, p.app_a.stream_cb_count);
    TEST_ASSERT_EQUAL_INT64((int64_t)ODX_ERR_SBO_NOT_ARMED, p.app_a.last_cmd_arg);
    TEST_ASSERT_FALSE(p.a.auto_sbo_active);
}

void test_opts_rollback_sbo_name_and_pending_events_edges(void) {
    qos_pair_t p;
    qos_pair_init(&p, ODX_TRANSPORT_CAP_NONE, 200U);

    /* Param & stream opts rollback on invalid unit/enum/deadband */
    odx_param_opts_t bad_u = {0};
    bad_u.unit_code = (uint16_t)ODX_UNIT_VOLT;
    bad_u.si_prefix = 30;
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_param_add(&p.a, "bu", ODX_VAL_F32, NULL, &bad_u));
    odx_param_opts_t bad_e = {0};
    bad_e.bound_size = 3U;
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_param_add(&p.a, "be", ODX_VAL_I32, NULL, &bad_e));
    odx_stream_opts_t bad_db = {0};
    bad_db.deadband = -1.0;
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_stream_add(&p.a, "sdb", ODX_VAL_F32, NULL, &bad_db));
    odx_stream_opts_t bad_su = {0};
    bad_su.si_prefix = 30;
    bad_su.unit_code = (uint16_t)ODX_UNIT_AMPERE;
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_stream_add(&p.a, "ssu", ODX_VAL_F32, NULL, &bad_su));
    odx_stream_opts_t bad_se = {0};
    bad_se.bound_size = 3U;
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_stream_add(&p.a, "sse", ODX_VAL_I32, NULL, &bad_se));
    TEST_ASSERT_EQUAL_UINT16(0U, p.a.entry_count);

    /* sbo_mode < 0 on SBO param/cmd, non-finite val, stream_push_name cross-type conversion */
    odx_param_opts_t sp = {0};
    sp.sbo = true;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_add(&p.a, "sp_sbo", ODX_VAL_F32, NULL, &sp));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_add(&p.b, "sp_sbo", ODX_VAL_F32, NULL, &sp));
    odx_link_val_t nanv = {.type = ODX_VAL_F32, .v.f32 = NAN};
    TEST_ASSERT_EQUAL_INT(ODX_ERR_NOT_FINITE, odx_link_param_set_name_sbo(&p.a, "sp_sbo", &nanv, -1, 100U, NULL, NULL));
    odx_link_val_t okv = {.type = ODX_VAL_F32, .v.f32 = 2.5F};
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_set_name_sbo(&p.a, "sp_sbo", &okv, -1, 100U, NULL, NULL));
    for (int step = 0; step < 6; ++step) {
        qos_pair_pump(&p, 2U, false, false);
    }

    odx_cmd_opts_t sc = {0};
    sc.sbo = true;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_cmd_add(&p.a, "sc_sbo", qos_cmd_handler, &p.app_a, &sc));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_cmd_add(&p.b, "sc_sbo", qos_cmd_handler, &p.app_b, &sc));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_cmd_send_name_sbo(&p.a, "sc_sbo", 7, -1, 100U, NULL, NULL));
    for (int step = 0; step < 6; ++step) {
        qos_pair_pump(&p, 2U, false, false);
    }

    odx_stream_opts_t rs = {0};
    rs.qos = ODX_QOS_RELIABLE;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_add(&p.a, "s64", ODX_VAL_I64, NULL, &rs));
    odx_link_val_t bv = {.type = ODX_VAL_BOOL, .v.b = true};
    TEST_ASSERT_EQUAL_INT(ODX_ERR_CBOR_TYPE, odx_link_stream_push_name(&p.a, "s64", &bv, 10U, ODX_QOS_RELIABLE));
    odx_link_val_t iv = {.type = ODX_VAL_I32, .v.i32 = 42};
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_push_name(&p.a, "s64", &iv, 10U, ODX_QOS_RELIABLE));

    /* Pending event stall wait clamping & TX_BUSY / NACK / max-retries exhaustion */
    TEST_ASSERT_TRUE(p.a.pending_events[0].active);
    p.a.session.tx_flush_stalled = true;
    p.a.session.tx_flush_stalled_ms = p.bus.now_ms;
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(1U, odx_link_next_wait(&p.a, p.bus.now_ms));
    p.a.session.tx_flush_stalled = false;

    for (uint8_t r = 0U; r <= ODX_LINK_EVENT_MAX_RETRIES + 1U; ++r) {
        odx_mock_bus_advance_ms(&p.bus, 250U);
        (void)odx_link_poll(&p.a, p.bus.now_ms);
    }
    TEST_ASSERT_FALSE(p.a.pending_events[0].active);

    /* Reliable log event exhausted or NACKed clears pending_log_len */
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_log_n_qos(&p.a, ODX_LOG_ERROR, "fail_log", 8U, ODX_QOS_RELIABLE));
    for (size_t i = 0U; i < ODX_LINK_MAX_PENDING_EVENTS; ++i) {
        if (p.a.pending_events[i].active && (p.a.pending_events[i].kind == 2U)) {
            uint8_t nack[ODX_NACK_PAYLOAD_SIZE] = {0};
            odx_hdr_t rh = {ODX_FRAME_MAGIC,
                            ODX_PROTO_VERSION,
                            ODX_MSG_NACK,
                            p.b.cfg.node_id,
                            ODX_FLAG_IS_RESPONSE,
                            1U,
                            p.a.pending_events[i].req_id,
                            p.bus.now_ms,
                            ODX_LINK_SYS_EVENT_PUSH,
                            ODX_NACK_PAYLOAD_SIZE};
            uint8_t wire[128];
            uint16_t wl = 0U;
            TEST_ASSERT_EQUAL_INT(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, p.a.session.effective_max_frame, &rh, nack,
                                                           wire, sizeof(wire), &wl, NULL));
            TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_feed_bytes(&p.a, wire, wl));
            break;
        }
    }
    TEST_ASSERT_EQUAL_UINT16(0U, p.a.pending_log_len);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_name_id_deterministic_and_collision_probing);
    RUN_TEST(test_reliable_qos_pipe_and_replay_window_isolation);
    RUN_TEST(test_event_push_unconfirmed_link_retry_ack_and_dedup);
    RUN_TEST(test_critical_flags_enum_mtu_and_strict_sbo_nack);
    RUN_TEST(test_opts_rollback_sbo_name_and_pending_events_edges);
    return UNITY_END();
}
