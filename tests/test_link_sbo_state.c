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

static void obs_stream(void *ctx, uint16_t id, uint32_t t, const odx_link_val_t *v) {
    (void)id;
    (void)t;
    state_obs_t *o = (state_obs_t *)ctx;
    o->stream_hits++;
    if ((v != NULL) && (v->type == (uint8_t)ODX_VAL_F32)) { o->last_stream = v->v.f32; }
}

static odx_link_callbacks_t g_host_cbs = {NULL, NULL, obs_stream, NULL, NULL, NULL, NULL};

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

static void feed_host_dgram_stream(uint32_t rx_now_ms, uint32_t tick_ms, uint16_t sid, float val) {
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_f32(&g_node, sid, val, tick_ms));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_flush(&g_node));
    uint8_t wire[ODX_DEFAULT_FRAME_SIZE];
    uint16_t wlen = 0U;
    TEST_ASSERT_TRUE(odx_mock_dgram_pop(&g_bus.dgram_a_to_b, wire, &wlen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_dgram(&g_host, wire, wlen, rx_now_ms));
}

static void check_browse_item_cbor(uint32_t expect_hits, const uint8_t *item_cb, size_t item_len) {
    memset(&g_obs, 0, sizeof(g_obs));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&g_host, 0U, 200U, obs_bitem, obs_bdone, &g_obs));
    uint32_t rid = g_host.pending_schema_req_id;
    uint8_t cb[256];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 3U);
    odx_cbor_enc_cstr(&enc, "total");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "next");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "items");
    odx_cbor_enc_array(&enc, 1U);
    size_t hdr_len = odx_cbor_enc_size(&enc);
    TEST_ASSERT_TRUE((hdr_len + item_len) <= sizeof(cb));
    memcpy(&cb[hdr_len], item_cb, item_len);
    feed_host_frame(ODX_MSG_SCHEMA_RESP, ODX_FLAG_IS_RESPONSE, rid, ODX_LINK_SYS_BROWSE_MASK, cb,
                    (uint16_t)(hdr_len + item_len));
    TEST_ASSERT_EQUAL_UINT32(expect_hits, g_obs.bitem_hits);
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

void test_state_dgram_stale_and_eviction(void) {
    float rx_val = 0.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_f32(&g_host, 10U, "temp", &rx_val));
    feed_host_dgram_stream(0xFFFFFFFEU, 0xFFFFFFFEU, 10U, 10.0F);
    feed_host_dgram_stream(0x00000010U, 0x00000010U, 10U, 20.0F);
    TEST_ASSERT_FLOAT_WITHIN(1e-4F, 20.0F, rx_val);
    TEST_ASSERT_EQUAL_UINT32(2U, g_obs.stream_hits);
    /* Stale packet across wrap must be dropped cleanly */
    feed_host_dgram_stream(0x00000010U, 0xFFFFFFFCU, 10U, 99.0F);
    TEST_ASSERT_FLOAT_WITHIN(1e-4F, 20.0F, rx_val);
    TEST_ASSERT_EQUAL_UINT32(2U, g_obs.stream_hits);
    /* Fill 4-entry rx_cache then insert 5th -> oldest timestamp evicted */
    feed_host_dgram_stream(100U, 100U, 11U, 1.0F);
    feed_host_dgram_stream(200U, 200U, 12U, 2.0F);
    feed_host_dgram_stream(300U, 300U, 13U, 3.0F);
    feed_host_dgram_stream(400U, 400U, 14U, 4.0F);
    odx_link_val_t out;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, odx_link_stream_last_val(&g_host, 10U, &out, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_last_val(&g_host, 14U, &out, NULL));
}

void test_state_browse_item_limits_and_dups(void) {
    uint8_t icb[192];
    odx_cbor_enc_t enc;
    /* Valid coercion cases: F64 with int min/max, I32 with U64 max */
    odx_cbor_enc_init(&enc, icb, sizeof(icb));
    odx_cbor_enc_map(&enc, 6U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "kind");
    odx_cbor_enc_uint(&enc, ODX_LINK_KIND_PARAM);
    odx_cbor_enc_cstr(&enc, "type");
    odx_cbor_enc_uint(&enc, ODX_VAL_F64);
    odx_cbor_enc_cstr(&enc, "flags");
    odx_cbor_enc_uint(&enc, ODX_LINK_READ);
    odx_cbor_enc_cstr(&enc, "min");
    odx_cbor_enc_int(&enc, -10);
    odx_cbor_enc_cstr(&enc, "max");
    odx_cbor_enc_uint(&enc, 20U);
    check_browse_item_cbor(1U, icb, odx_cbor_enc_size(&enc));
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, -10.0, g_obs.items[0].min_val.v.f64);
    odx_cbor_enc_init(&enc, icb, sizeof(icb));
    odx_cbor_enc_map(&enc, 6U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "kind");
    odx_cbor_enc_uint(&enc, ODX_LINK_KIND_PARAM);
    odx_cbor_enc_cstr(&enc, "type");
    odx_cbor_enc_uint(&enc, ODX_VAL_I32);
    odx_cbor_enc_cstr(&enc, "flags");
    odx_cbor_enc_uint(&enc, ODX_LINK_READ);
    odx_cbor_enc_cstr(&enc, "min");
    odx_cbor_enc_int(&enc, -5);
    odx_cbor_enc_cstr(&enc, "max");
    odx_cbor_enc_uint(&enc, 5U);
    check_browse_item_cbor(1U, icb, odx_cbor_enc_size(&enc));
    /* Rejection cases across all coercion & range checks */
    for (int tc = 0; tc < 16; ++tc) {
        odx_cbor_enc_init(&enc, icb, sizeof(icb));
        uint64_t id = (tc == 0) ? 0U : ((tc == 1) ? 0x9000U : 1U);
        uint64_t kind =
            (tc == 2) ? 0U : ((tc == 3) ? 9U : ((tc == 4 || tc == 5) ? ODX_LINK_KIND_CMD : ODX_LINK_KIND_PARAM));
        uint64_t tp =
            (tc == 4)
                ? ODX_VAL_NONE
                : ((tc == 5)
                       ? ODX_VAL_F32
                       : ((tc == 6) ? ODX_VAL_NONE
                                    : ((tc == 7) ? 9U
                                                 : ((tc >= 8 && tc <= 10)
                                                        ? ODX_VAL_I32
                                                        : ((tc >= 11 && tc <= 12) ? ODX_VAL_U32 : ODX_VAL_F64)))));
        uint64_t fl = (tc == 14) ? 300U : ODX_LINK_READ;
        size_t n_pairs = (tc >= 8 && tc <= 13) || (tc == 4) ? 6U : ((tc == 15) ? 5U : 4U);
        odx_cbor_enc_map(&enc, n_pairs);
        odx_cbor_enc_cstr(&enc, "id");
        odx_cbor_enc_uint(&enc, id);
        odx_cbor_enc_cstr(&enc, "kind");
        odx_cbor_enc_uint(&enc, kind);
        odx_cbor_enc_cstr(&enc, "type");
        odx_cbor_enc_uint(&enc, tp);
        odx_cbor_enc_cstr(&enc, "flags");
        odx_cbor_enc_uint(&enc, fl);
        if (tc == 15) {
            odx_cbor_enc_cstr(&enc, "period");
            odx_cbor_enc_uint(&enc, 0x100000000ULL);
        } else if (n_pairs == 6U) {
            odx_cbor_enc_cstr(&enc, "min");
            if (tc == 8) {
                odx_cbor_enc_f64(&enc, 1.5);
            } else if (tc == 9) {
                odx_cbor_enc_int(&enc, (int64_t)-5000000000LL);
            } else if (tc == 10) {
                odx_cbor_enc_uint(&enc, UINT64_MAX);
            } else if (tc == 11) {
                odx_cbor_enc_int(&enc, -1);
            } else if (tc == 13) {
                odx_cbor_enc_cstr(&enc, "bad");
            } else {
                odx_cbor_enc_uint(&enc, 0U);
            }
            odx_cbor_enc_cstr(&enc, "max");
            if (tc == 12) {
                odx_cbor_enc_uint(&enc, 5000000000ULL);
            } else {
                odx_cbor_enc_uint(&enc, 1U);
            }
        }
        check_browse_item_cbor(0U, icb, odx_cbor_enc_size(&enc));
    }
    /* Duplicate keys for every browse item field */
    static const char *const k_dups[9] = {"id", "kind", "type", "flags", "period", "name", "min", "max", "val"};
    for (int d = 0; d < 9; ++d) {
        odx_cbor_enc_init(&enc, icb, sizeof(icb));
        odx_cbor_enc_map(&enc, 2U);
        for (int r = 0; r < 2; ++r) {
            odx_cbor_enc_cstr(&enc, k_dups[d]);
            if (d == 5) {
                odx_cbor_enc_cstr(&enc, "a");
            } else {
                odx_cbor_enc_uint(&enc, 1U);
            }
        }
        check_browse_item_cbor(0U, icb, odx_cbor_enc_size(&enc));
    }
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_state_dgram_stale_and_eviction);
    RUN_TEST(test_state_browse_item_limits_and_dups);
    return UNITY_END();
}
