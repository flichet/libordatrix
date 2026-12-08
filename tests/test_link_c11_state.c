/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include <float.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "mock_io.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/ordatrix.h"

static odx_mock_bus_t g_bus;

static odx_link_t g_node;

static odx_link_t g_host;

static uint8_t g_n_utx[ODX_DEFAULT_FRAME_SIZE], g_h_utx[ODX_DEFAULT_FRAME_SIZE];

static uint8_t g_n_trx[4096], g_n_ttx[4096], g_h_trx[4096], g_h_ttx[4096];

static odx_link_entry_t g_n_ent[16], g_h_ent[16];

static odx_link_rx_sample_t g_n_rx[4], g_h_rx[4];

typedef struct {
    bool done;
    odx_status_t st;
    odx_link_val_t val;
    uint32_t stream_hits;
    float last_stream;
    uint32_t bitem_hits;
    odx_link_remote_item_t items[8];
    uint16_t b_total;
    uint16_t b_next;
    uint32_t cmd_hits;
    odx_status_t cmd_st;
} state_obs_t;

static state_obs_t g_obs;

static void obs_pget(void *ctx, odx_status_t st, uint16_t id, const odx_link_val_t *v) {
    (void)id;
    state_obs_t *o = (state_obs_t *)ctx;
    o->done = true;
    o->st = st;
    if (v != NULL) { o->val = *v; }
}

static void obs_hl(void *ctx, odx_status_t st, const odx_link_hello_info_t *info) {
    (void)info;
    state_obs_t *o = (state_obs_t *)ctx;
    o->done = true;
    o->st = st;
}

static void obs_bitem(void *ctx, const odx_link_remote_item_t *it) {
    state_obs_t *o = (state_obs_t *)ctx;
    if ((it != NULL) && (o->bitem_hits < 8U)) { o->items[o->bitem_hits] = *it; }
    o->bitem_hits++;
}

static void obs_bdone(void *ctx, odx_status_t st, uint16_t total, uint16_t next) {
    state_obs_t *o = (state_obs_t *)ctx;
    o->done = true;
    o->st = st;
    o->b_total = total;
    o->b_next = next;
}

static void obs_cmd(void *ctx, const odx_cmd_result_t *res) {
    state_obs_t *o = (state_obs_t *)ctx;
    o->cmd_hits++;
    o->cmd_st = res->status;
}

static void obs_stream(void *ctx, uint16_t id, uint32_t t, const odx_link_val_t *v) {
    (void)id;
    (void)t;
    state_obs_t *o = (state_obs_t *)ctx;
    o->stream_hits++;
    if ((v != NULL) && (v->type == (uint8_t)ODX_VAL_F32)) { o->last_stream = v->v.f32; }
}

static odx_status_t dummy_cmd(void *ctx, int64_t arg) {
    (void)ctx;
    (void)arg;
    return ODX_OK;
}

static odx_link_callbacks_t g_host_cbs = {NULL, NULL, obs_stream, NULL, NULL, NULL, NULL};

static void pump_state(int steps) {
    uint8_t ubuf[ODX_DEFAULT_FRAME_SIZE];
    uint8_t tbuf[1500];
    for (int i = 0; i < steps; ++i) {
        uint16_t ulen = 0U;
        while (odx_mock_dgram_pop(&g_bus.dgram_a_to_b, ubuf, &ulen)) {
            (void)odx_link_feed_dgram(&g_host, ubuf, ulen, g_bus.now_ms);
        }
        while (odx_mock_dgram_pop(&g_bus.dgram_b_to_a, ubuf, &ulen)) {
            (void)odx_link_feed_dgram(&g_node, ubuf, ulen, g_bus.now_ms);
        }
        size_t tn = 0U;
        while ((tn = odx_mock_pipe_pop(&g_bus.pipe_a_to_b, tbuf, sizeof(tbuf))) > 0U) {
            (void)odx_link_feed_bytes(&g_host, tbuf, tn);
        }
        while ((tn = odx_mock_pipe_pop(&g_bus.pipe_b_to_a, tbuf, sizeof(tbuf))) > 0U) {
            (void)odx_link_feed_bytes(&g_node, tbuf, tn);
        }
        (void)odx_link_poll(&g_node, g_bus.now_ms);
        (void)odx_link_poll(&g_host, g_bus.now_ms);
        g_bus.now_ms += 1U;
    }
}

static void feed_host_frame(uint8_t msg_type, uint16_t flags, uint32_t req_id, uint16_t schema_or_cmd,
                            const uint8_t *payload, uint16_t len) {
    odx_hdr_t hdr = {ODX_FRAME_MAGIC, ODX_PROTO_VERSION, msg_type,      1U, flags, 0x1111U,
                     req_id,          g_bus.now_ms,      schema_or_cmd, len};
    uint8_t wire[ODX_DEFAULT_FRAME_SIZE];
    uint16_t wlen = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &hdr, payload, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_host, wire, wlen));
}

void setUp(void) {
    odx_mock_bus_init(&g_bus, false);
    memset(&g_obs, 0, sizeof(g_obs));
    odx_link_cfg_t nc;
    odx_link_cfg_init(&nc, 1U, 0x1111U);
    nc.dgram_io = &g_bus.dgram_io_a;
    nc.dgram_io_ctx = &g_bus.ctx_a;
    nc.pipe_io = &g_bus.pipe_io_a;
    nc.pipe_io_ctx = &g_bus.ctx_a;
    nc.dgram_tx_buf = g_n_utx;
    nc.dgram_tx_buf_cap = (uint16_t)sizeof(g_n_utx);
    nc.pipe_rx_buf = g_n_trx;
    nc.pipe_rx_buf_cap = sizeof(g_n_trx);
    nc.pipe_tx_buf = g_n_ttx;
    nc.pipe_tx_buf_cap = sizeof(g_n_ttx);
    nc.entries = g_n_ent;
    nc.entries_cap = 16U;
    nc.rx_cache = g_n_rx;
    nc.rx_cache_cap = 4U;
    nc.pipe_sbo_ttl_ms = 50U;
    nc.pipe_req_timeout_ms = 80U;
    odx_link_cfg_t hc;
    odx_link_cfg_init(&hc, 2U, 0x2222U);
    hc.dgram_io = &g_bus.dgram_io_b;
    hc.dgram_io_ctx = &g_bus.ctx_b;
    hc.pipe_io = &g_bus.pipe_io_b;
    hc.pipe_io_ctx = &g_bus.ctx_b;
    hc.dgram_tx_buf = g_h_utx;
    hc.dgram_tx_buf_cap = (uint16_t)sizeof(g_h_utx);
    hc.pipe_rx_buf = g_h_trx;
    hc.pipe_rx_buf_cap = sizeof(g_h_trx);
    hc.pipe_tx_buf = g_h_ttx;
    hc.pipe_tx_buf_cap = sizeof(g_h_ttx);
    hc.entries = g_h_ent;
    hc.entries_cap = 16U;
    hc.rx_cache = g_h_rx;
    hc.rx_cache_cap = 4U;
    hc.callbacks = &g_host_cbs;
    hc.app_ctx = &g_obs;
    hc.expected_node_id = 1U;
    hc.pipe_sbo_ttl_ms = 50U;
    hc.pipe_req_timeout_ms = 80U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_node, &nc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_host, &hc));
}

void tearDown(void) {}

void test_state_f32_overflow_no_ub_and_param_guards(void) {
    odx_link_val_t src = {ODX_VAL_F64, {.f64 = DBL_MAX}};
    odx_link_val_t dst;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_link_val_convert(&src, (uint8_t)ODX_VAL_F32, &dst));
    src.v.f64 = -DBL_MAX;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_link_val_convert(&src, (uint8_t)ODX_VAL_F32, &dst));
    uint64_t nan64 = 0x7FF8000000000000ULL;
    memcpy(&src.v.f64, &nan64, sizeof(nan64));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_link_val_convert(&src, (uint8_t)ODX_VAL_F64, &dst));
    src.type = 99U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_val_convert(&src, (uint8_t)ODX_VAL_F64, &dst));
    float kp = 1.0F;
    int32_t pi = 0;
    uint32_t pu = 0U;
    odx_link_val_t lo = {ODX_VAL_I32, {.i32 = 0}};
    odx_link_val_t hi = {ODX_VAL_F32, {.f32 = 10.0F}};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_bind_val(&g_node, 1U, "kp", ODX_VAL_F32, &kp, true, &lo,
                                                                         &hi, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_f32(&g_node, 1U, "kp", &kp, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i32(&g_node, 2U, "pi", &pi, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_u32(&g_node, 3U, "pu", &pu, ODX_ACCESS_RW));
    /* PARAM_WRITE error paths in odx_link_dec_cbor_val */
    uint8_t cb[256];
    odx_cbor_enc_t enc;
    for (int c = 0; c < 5; ++c) {
        odx_cbor_enc_init(&enc, cb, sizeof(cb));
        odx_cbor_enc_map(&enc, 2U);
        odx_cbor_enc_cstr(&enc, "id");
        odx_cbor_enc_uint(&enc, (c < 2) ? 1U : ((c < 4) ? 2U : 3U));
        odx_cbor_enc_cstr(&enc, "val");
        if (c == 0) {
            odx_cbor_enc_f64(&enc, DBL_MAX);
        } else if (c == 1) {
            odx_cbor_enc_f64(&enc, -DBL_MAX);
        } else if (c == 2) {
            odx_cbor_enc_cstr(&enc, "x");
        } else if (c == 3) {
            odx_cbor_enc_int(&enc, (int64_t)-5000000000LL);
        } else {
            odx_cbor_enc_int(&enc, -1);
        }
        TEST_ASSERT_NOT_EQUAL_INT32(ODX_OK, g_node.pipe_cbs.on_cmd_exec(&g_node, ODX_LINK_SYS_PARAM_WRITE, cb,
                                                                        (uint16_t)odx_cbor_enc_size(&enc)));
    }
    /* Truncated param_get SCHEMA_RESP -> peek_type fails inside dec_cbor_val(NONE) */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&g_host, 1U, 200U, obs_pget, &g_obs));
    uint8_t trunc_pg[9] = {0xA2U, 0x62U, 'i', 'd', 0x01U, 0x63U, 'v', 'a', 'l'};
    feed_host_frame(ODX_MSG_SCHEMA_RESP, ODX_FLAG_IS_RESPONSE, g_host.pending_schema_req_id, 1U, trunc_pg,
                    sizeof(trunc_pg));
    TEST_ASSERT_TRUE(g_obs.done);
    TEST_ASSERT_NOT_EQUAL_INT32(ODX_OK, g_obs.st);
    /* Decode browse item with F32 + DBL_MAX min/max -> must fail coercion without UB */
    memset(&g_obs, 0, sizeof(g_obs));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&g_host, 0U, 200U, obs_bitem, obs_bdone, &g_obs));
    uint32_t rid = g_host.pending_schema_req_id;
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 3U);
    odx_cbor_enc_cstr(&enc, "total");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "next");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "items");
    odx_cbor_enc_array(&enc, 1U);
    odx_cbor_enc_map(&enc, 7U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "kind");
    odx_cbor_enc_uint(&enc, ODX_LINK_KIND_PARAM);
    odx_cbor_enc_cstr(&enc, "type");
    odx_cbor_enc_uint(&enc, ODX_VAL_F32);
    odx_cbor_enc_cstr(&enc, "flags");
    odx_cbor_enc_uint(&enc, ODX_LINK_READ);
    odx_cbor_enc_cstr(&enc, "name");
    odx_cbor_enc_cstr(&enc, "f");
    odx_cbor_enc_cstr(&enc, "min");
    odx_cbor_enc_f64(&enc, -DBL_MAX);
    odx_cbor_enc_cstr(&enc, "max");
    odx_cbor_enc_f64(&enc, DBL_MAX);
    feed_host_frame(ODX_MSG_SCHEMA_RESP, ODX_FLAG_IS_RESPONSE, rid, ODX_LINK_SYS_BROWSE_MASK, cb,
                    (uint16_t)odx_cbor_enc_size(&enc));
    TEST_ASSERT_EQUAL_UINT32(0U, g_obs.bitem_hits);
}

void test_state_browse_64bit_limits_dup_keys_and_hello_checks(void) {
    int64_t iv = 0;
    uint64_t uv = 0ULL;
    const int64_t big_lo = INT64_MIN + 7;
    const int64_t big_hi = INT64_MAX - 9;
    const uint64_t u_lo = (1ULL << 53U) + 123ULL;
    const uint64_t u_hi = UINT64_MAX - 5ULL;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_i64(&g_node, 1U, "i64", &iv, big_lo, big_hi, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_u64(&g_node, 2U, "u64", &uv, u_lo, u_hi, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&g_host, 0U, 200U, obs_bitem, obs_bdone, &g_obs));
    pump_state(6);
    TEST_ASSERT_TRUE(g_obs.done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_obs.st);
    TEST_ASSERT_EQUAL_UINT32(2U, g_obs.bitem_hits);
    TEST_ASSERT_TRUE(g_obs.items[0].has_limits);
    TEST_ASSERT_EQUAL_INT64(big_lo, g_obs.items[0].min_val.v.i64);
    TEST_ASSERT_EQUAL_INT64(big_hi, g_obs.items[0].max_val.v.i64);
    TEST_ASSERT_EQUAL_UINT64(u_lo, g_obs.items[1].min_val.v.u64);
    TEST_ASSERT_EQUAL_UINT64(u_hi, g_obs.items[1].max_val.v.u64);
    /* Duplicate keys inside browse item + bad pagination */
    memset(&g_obs, 0, sizeof(g_obs));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&g_host, 1U, 200U, obs_bitem, obs_bdone, &g_obs));
    uint32_t rid = g_host.pending_schema_req_id;
    uint8_t cb[256];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 4U);
    odx_cbor_enc_cstr(&enc, "total");
    odx_cbor_enc_uint(&enc, 5U);
    odx_cbor_enc_cstr(&enc, "next");
    odx_cbor_enc_uint(&enc, 1U); /* next <= req_cursor */
    odx_cbor_enc_cstr(&enc, "cursor");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "items");
    odx_cbor_enc_array(&enc, 0U);
    feed_host_frame(ODX_MSG_SCHEMA_RESP, ODX_FLAG_IS_RESPONSE, rid, (uint16_t)(ODX_LINK_SYS_BROWSE_MASK | 1U), cb,
                    (uint16_t)odx_cbor_enc_size(&enc));
    TEST_ASSERT_TRUE(g_obs.done);
    TEST_ASSERT_NOT_EQUAL_INT32(ODX_OK, g_obs.st);
    TEST_ASSERT_FALSE(g_host.session.pending_req.active);
    /* Hello node_id mismatch */
    memset(&g_obs, 0, sizeof(g_obs));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_hello_req_async(&g_host, 200U, obs_hl, &g_obs));
    rid = g_host.pending_schema_req_id;
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 3U);
    odx_cbor_enc_cstr(&enc, "node_id");
    odx_cbor_enc_uint(&enc, 99U);
    odx_cbor_enc_cstr(&enc, "dgram_ep");
    odx_cbor_enc_uint(&enc, 5000U);
    odx_cbor_enc_cstr(&enc, "count");
    odx_cbor_enc_uint(&enc, 0U);
    feed_host_frame(ODX_MSG_SCHEMA_RESP, ODX_FLAG_IS_RESPONSE, rid, ODX_LINK_SYS_HELLO, cb,
                    (uint16_t)odx_cbor_enc_size(&enc));
    TEST_ASSERT_TRUE(g_obs.done);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, g_obs.st);
    TEST_ASSERT_FALSE(g_host.session.pending_req.active);
}

void test_state_pending_req_recovery_and_sbo_staging(void) {
    float kp = 1.5F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f32(&g_node, 1U, "kp", &kp, 0.0F, 10.0F, ODX_ACCESS_RW_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&g_node, 20U, "go", dummy_cmd, NULL, ODX_ACCESS_RW_SBO));
    /* 1. cancel_pending_schema clears pipe.pending_req.active */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&g_host, 1U, 200U, obs_pget, &g_obs));
    TEST_ASSERT_TRUE(g_host.session.pending_req.active);
    odx_link_cancel_pending_schema(&g_host, ODX_ERR_IO);
    TEST_ASSERT_FALSE(g_host.session.pending_req.active);
    TEST_ASSERT_TRUE(g_obs.done);
    /* 2. Bad CBOR inside SCHEMA_RESP clears pending_req.active */
    memset(&g_obs, 0, sizeof(g_obs));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&g_host, 1U, 200U, obs_pget, &g_obs));
    uint8_t bad_cbor[2] = {0xFFU, 0xFFU};
    feed_host_frame(ODX_MSG_SCHEMA_RESP, ODX_FLAG_IS_RESPONSE, g_host.pending_schema_req_id, 1U, bad_cbor,
                    sizeof(bad_cbor));
    TEST_ASSERT_TRUE(g_obs.done);
    TEST_ASSERT_FALSE(g_host.session.pending_req.active);
    /* 3. Non-NACK on_response for pending schema does not wedge pending_req */
    memset(&g_obs, 0, sizeof(g_obs));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&g_host, 1U, 200U, obs_pget, &g_obs));
    feed_host_frame(ODX_MSG_ACK, ODX_FLAG_IS_RESPONSE, g_host.pending_schema_req_id, 1U, NULL, 0U);
    TEST_ASSERT_TRUE(g_obs.done);
    TEST_ASSERT_FALSE(g_host.session.pending_req.active);
    /* 4. Host command succeeds immediately after prior recovery */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_send(&g_host, 20U, 5, true, 200U, obs_cmd, &g_obs));
    pump_state(6);
    TEST_ASSERT_EQUAL_UINT32(1U, g_obs.cmd_hits);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_obs.cmd_st);
    /* 5. SBO staging flags clear when SBO TTL expires in poll */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_node.pipe_cbs.on_cmd_prepare(&g_node, 20U, NULL, 0U));
    g_node.session.sbo_armed = true;
    g_node.session.sbo_armed_ms = g_bus.now_ms;
    TEST_ASSERT_TRUE(g_node.staged_cmd_valid);
    g_bus.now_ms += 100U;
    (void)odx_link_poll(&g_node, g_bus.now_ms);
    TEST_ASSERT_FALSE(g_node.staged_cmd_valid);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_state_f32_overflow_no_ub_and_param_guards);
    RUN_TEST(test_state_browse_64bit_limits_dup_keys_and_hello_checks);
    RUN_TEST(test_state_pending_req_recovery_and_sbo_staging);
    return UNITY_END();
}
