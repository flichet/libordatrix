/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"

#include <float.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "mock_io.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/ordatrix.h"

static odx_mock_bus_t g_bus;
static odx_link_t g_host;
static odx_link_t g_node;
static uint8_t g_h_utx[ODX_DEFAULT_FRAME_SIZE], g_n_utx[ODX_DEFAULT_FRAME_SIZE];
static uint8_t g_h_trx[4096], g_h_ttx[4096], g_n_trx[4096], g_n_ttx[4096];
static odx_link_entry_t g_h_ent[8], g_n_ent[8];
static odx_link_rx_sample_t g_h_rx[4];

typedef struct {
    bool done;
    odx_status_t st;
    uint32_t items;
} sync_obs_t;

static sync_obs_t g_obs;

static void sy_pget(void *ctx, odx_status_t st, uint16_t id, const odx_link_val_t *v) {
    (void)id;
    (void)v;
    sync_obs_t *o = (sync_obs_t *)ctx;
    o->done = true;
    o->st = st;
}

static void sy_hl(void *ctx, odx_status_t st, const odx_link_hello_info_t *info) {
    (void)info;
    sync_obs_t *o = (sync_obs_t *)ctx;
    o->done = true;
    o->st = st;
}

static void sy_bitem(void *ctx, const odx_link_remote_item_t *it) {
    (void)it;
    ((sync_obs_t *)ctx)->items++;
}

static void sy_bdone(void *ctx, odx_status_t st, uint16_t total, uint16_t next) {
    (void)total;
    (void)next;
    sync_obs_t *o = (sync_obs_t *)ctx;
    o->done = true;
    o->st = st;
}

static odx_status_t sy_cmd(void *ctx, int64_t arg) {
    (void)ctx;
    (void)arg;
    return ODX_OK;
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
    nc.entries_cap = 8U;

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
    hc.entries_cap = 8U;
    hc.rx_cache = g_h_rx;
    hc.rx_cache_cap = 4U;
    hc.expected_node_id = 1U;

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_node, &nc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_host, &hc));
}

void tearDown(void) {}

static void feed_host_resp(uint16_t schema, const uint8_t *pl, uint16_t len) {
    odx_hdr_t hdr = {ODX_FRAME_MAGIC,
                     ODX_PROTO_VERSION,
                     ODX_MSG_SCHEMA_RESP,
                     1U,
                     ODX_FLAG_IS_RESPONSE,
                     0x1111U,
                     g_host.pending_schema_req_id,
                     g_bus.now_ms,
                     schema,
                     len};
    g_host.session.pending_req.active = false;
    g_host.pipe_cbs.on_schema_resp(&g_host, &hdr, pl, len);
}

void test_sync_client_hello_and_browse_resp_edges(void) {
    uint8_t cb[192];
    odx_cbor_enc_t enc;

    /* param_get len == 0 */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&g_host, 1U, 100U, sy_pget, &g_obs));
    feed_host_resp(1U, NULL, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, g_obs.st);

    /* hello: len == 0, node_id == 0, catalog_count == 0x8000 */
    for (int c = 0; c < 3; ++c) {
        memset(&g_obs, 0, sizeof(g_obs));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_hello_req_async(&g_host, 100U, sy_hl, &g_obs));
        if (c == 0) {
            feed_host_resp(ODX_LINK_SYS_HELLO, NULL, 0U);
            TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, g_obs.st);
        } else {
            odx_cbor_enc_init(&enc, cb, sizeof(cb));
            odx_cbor_enc_map(&enc, 3U);
            odx_cbor_enc_cstr(&enc, "node_id");
            odx_cbor_enc_uint(&enc, (c == 1) ? 0U : 1U);
            odx_cbor_enc_cstr(&enc, "dgram_ep");
            odx_cbor_enc_uint(&enc, 5000U);
            odx_cbor_enc_cstr(&enc, "count");
            odx_cbor_enc_uint(&enc, (c == 2) ? 0x8000U : 0U);
            feed_host_resp(ODX_LINK_SYS_HELLO, cb, (uint16_t)odx_cbor_enc_size(&enc));
            TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, g_obs.st);
        }
    }

    /* browse: len==0, trailing byte, total==0x8000, next>total, wrong next!=cur+cnt, cur>=total
     * edges */
    for (int c = 0; c < 7; ++c) {
        memset(&g_obs, 0, sizeof(g_obs));
        uint16_t cur = (c >= 5) ? 1U : 0U;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&g_host, cur, 100U, sy_bitem, sy_bdone, &g_obs));
        if (c == 0) {
            feed_host_resp(ODX_LINK_SYS_BROWSE_MASK, NULL, 0U);
            TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, g_obs.st);
            continue;
        }
        odx_cbor_enc_init(&enc, cb, sizeof(cb));
        odx_cbor_enc_map(&enc, 3U);
        odx_cbor_enc_cstr(&enc, "total");
        odx_cbor_enc_uint(&enc, (c == 2) ? 0x8000U : ((c == 4) ? 5U : 1U));
        odx_cbor_enc_cstr(&enc, "next");
        odx_cbor_enc_uint(&enc, (c == 3) ? 2U : ((c == 4) ? 3U : ((c == 6) ? 0U : 1U)));
        odx_cbor_enc_cstr(&enc, "items");
        uint8_t want_items = (c == 1 || c == 4 || c == 5) ? 1U : 0U;
        odx_cbor_enc_array(&enc, want_items);
        if (want_items != 0U) {
            odx_cbor_enc_map(&enc, 4U);
            odx_cbor_enc_cstr(&enc, "id");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "kind");
            odx_cbor_enc_uint(&enc, ODX_LINK_KIND_PARAM);
            odx_cbor_enc_cstr(&enc, "type");
            odx_cbor_enc_uint(&enc, ODX_VAL_F32);
            odx_cbor_enc_cstr(&enc, "flags");
            odx_cbor_enc_uint(&enc, ODX_LINK_READ);
        }
        size_t sz = odx_cbor_enc_size(&enc);
        if (c == 1) { cb[sz++] = 0x00U; }
        feed_host_resp((uint16_t)(ODX_LINK_SYS_BROWSE_MASK | cur), cb, (uint16_t)sz);
        TEST_ASSERT_NOT_EQUAL_INT32(ODX_OK, g_obs.st);
    }
}

void test_sync_browse_item_and_ops_edges(void) {
    uint8_t cb[192], icb[128];
    odx_cbor_enc_t enc;

    /* Truncated "min" inside item (odx_dec_limit_any peek_type fail) */
    memset(&g_obs, 0, sizeof(g_obs));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&g_host, 0U, 100U, sy_bitem, sy_bdone, &g_obs));
    uint8_t trunc_item[5] = {0xA1U, 0x63U, 'm', 'i', 'n'};
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 3U);
    odx_cbor_enc_cstr(&enc, "total");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "next");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "items");
    odx_cbor_enc_array(&enc, 1U);
    size_t hsz = odx_cbor_enc_size(&enc);
    memcpy(&cb[hsz], trunc_item, sizeof(trunc_item));
    feed_host_resp(ODX_LINK_SYS_BROWSE_MASK, cb, (uint16_t)(hsz + sizeof(trunc_item)));
    TEST_ASSERT_EQUAL_UINT32(0U, g_obs.items);

    /* Right-side bounds (max > INT32_MAX, max > FLT_MAX) & bad CBOR types for
     * id/kind/type/flags/period */
    static const char *const k_bad_keys[5] = {"id", "kind", "type", "flags", "period"};
    for (int tc = 0; tc < 7; ++tc) {
        memset(&g_obs, 0, sizeof(g_obs));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&g_host, 0U, 100U, sy_bitem, sy_bdone, &g_obs));
        odx_cbor_enc_init(&enc, icb, sizeof(icb));
        if (tc < 2) {
            odx_cbor_enc_map(&enc, 6U);
            odx_cbor_enc_cstr(&enc, "id");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "kind");
            odx_cbor_enc_uint(&enc, ODX_LINK_KIND_PARAM);
            odx_cbor_enc_cstr(&enc, "type");
            odx_cbor_enc_uint(&enc, (tc == 0) ? ODX_VAL_I32 : ODX_VAL_F32);
            odx_cbor_enc_cstr(&enc, "flags");
            odx_cbor_enc_uint(&enc, ODX_LINK_READ);
            odx_cbor_enc_cstr(&enc, "min");
            if (tc == 0) {
                odx_cbor_enc_int(&enc, 0);
            } else {
                odx_cbor_enc_f64(&enc, 0.0);
            }
            odx_cbor_enc_cstr(&enc, "max");
            if (tc == 0) {
                odx_cbor_enc_int(&enc, (int64_t)5000000000LL);
            } else {
                odx_cbor_enc_f64(&enc, DBL_MAX);
            }
        } else {
            odx_cbor_enc_map(&enc, 1U);
            odx_cbor_enc_cstr(&enc, k_bad_keys[tc - 2]);
            odx_cbor_enc_cstr(&enc, "bad");
        }
        size_t isz = odx_cbor_enc_size(&enc);
        odx_cbor_enc_init(&enc, cb, sizeof(cb));
        odx_cbor_enc_map(&enc, 3U);
        odx_cbor_enc_cstr(&enc, "total");
        odx_cbor_enc_uint(&enc, 1U);
        odx_cbor_enc_cstr(&enc, "next");
        odx_cbor_enc_uint(&enc, 1U);
        odx_cbor_enc_cstr(&enc, "items");
        odx_cbor_enc_array(&enc, 1U);
        hsz = odx_cbor_enc_size(&enc);
        memcpy(&cb[hsz], icb, isz);
        feed_host_resp(ODX_LINK_SYS_BROWSE_MASK, cb, (uint16_t)(hsz + isz));
        TEST_ASSERT_EQUAL_UINT32(0U, g_obs.items);
    }

    /* ops: len == 0 non-NULL on PARAM_WRITE / cmd / HELLO, rx_cache cleared on reboot, DGRAM-only
     * reboot */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&g_node, 20U, "go", sy_cmd, NULL, ODX_ACCESS_RW));
    uint8_t dummy = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            g_node.pipe_cbs.on_cmd_exec(&g_node, ODX_LINK_SYS_PARAM_WRITE, &dummy, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_node.pipe_cbs.on_cmd_exec(&g_node, 20U, &dummy, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, g_node.pipe_cbs.on_cmd_exec(&g_node, 20U, NULL, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, g_node.pipe_cbs.on_cmd_exec(&g_node, ODX_LINK_SYS_HELLO, &dummy, 0U));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_f32(&g_node, 10U, 1.0F, 10U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_flush(&g_node));
    uint8_t uw[ODX_DEFAULT_FRAME_SIZE];
    uint16_t ulen = 0U;
    TEST_ASSERT_TRUE(odx_mock_dgram_pop(&g_bus.dgram_a_to_b, uw, &ulen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_dgram(&g_host, uw, ulen, 10U));
    TEST_ASSERT_EQUAL_UINT16(1U, g_host.rx_cache_count);
    g_host.pipe_cbs.on_peer_reboot(&g_host, 1U, 0x1111U, 0x3333U);
    TEST_ASSERT_EQUAL_UINT16(0U, g_host.rx_cache_count);

    odx_link_t ulink;
    odx_link_cfg_t ucfg;
    odx_link_cfg_init(&ucfg, 3U, 0x3333U);
    ucfg.dgram_io = &g_bus.dgram_io_a;
    ucfg.dgram_io_ctx = &g_bus.ctx_a;
    ucfg.dgram_tx_buf = g_n_utx;
    ucfg.dgram_tx_buf_cap = (uint16_t)sizeof(g_n_utx);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&ulink, &ucfg));
    TEST_ASSERT_FALSE(ulink.has_pipe);
    ulink.dgram_cbs.on_peer_reboot(&ulink, 1U, 1U, 2U);
}

static int32_t s2_fail_rel(void *c, const uint8_t *d, uint16_t l) {
    (void)c;
    (void)d;
    (void)l;
    return (int32_t)ODX_ERR_IO;
}
static bool s2_ready_true(void *c) {
    (void)c;
    return true;
}

static void test_browse_proto_client_and_stream_wrap_edges(void) {
    setUp();

    /* Proto: small output buffer during schema_read hitting "u"/"p" bounds + schema_id=0 + BOOL val
     */
    int32_t p32 = 5;
    bool pb = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i32(&g_node, 30U, "u32p", &p32, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_set_unit(&g_node, 30U, ODX_UNIT_VOLT, -3));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_bool(&g_node, 31U, "pb", &pb, ODX_RW));
    for (uint16_t cap = 4U; cap <= 36U; cap += 2U) {
        uint8_t sb[40];
        uint16_t sl = cap;
        (void)g_node.pipe_cbs.on_schema_read(&g_node, 30U, sb, &sl);
    }
    uint8_t s0[64];
    uint16_t s0l = sizeof(s0);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, g_node.pipe_cbs.on_schema_read(&g_node, 0U, s0, &s0l));

    /* Browse: I64->F64 min/max, NaN, id > UINT32_MAX, unit > 0xFFFF, si_prefix > 24, val without
     * type, non-advancing next */
    uint8_t icb[128], cb[256];
    odx_cbor_enc_t enc;
    for (int tc = 0; tc < 6; ++tc) {
        memset(&g_obs, 0, sizeof(g_obs));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&g_host, 5U, 100U, sy_bitem, sy_bdone, &g_obs));
        odx_cbor_enc_init(&enc, icb, sizeof(icb));
        if (tc == 0) {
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
            odx_cbor_enc_int(&enc, -5);
            odx_cbor_enc_cstr(&enc, "val");
            odx_cbor_enc_f64(&enc, NAN);
        } else if (tc == 1) {
            odx_cbor_enc_map(&enc, 2U);
            odx_cbor_enc_cstr(&enc, "id");
            odx_cbor_enc_uint(&enc, 0x100000000ULL);
            odx_cbor_enc_cstr(&enc, "kind");
            odx_cbor_enc_uint(&enc, ODX_LINK_KIND_PARAM);
        } else if (tc == 2) {
            odx_cbor_enc_map(&enc, 2U);
            odx_cbor_enc_cstr(&enc, "id");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "u");
            odx_cbor_enc_uint(&enc, 0x10000ULL);
        } else if (tc == 3) {
            odx_cbor_enc_map(&enc, 2U);
            odx_cbor_enc_cstr(&enc, "id");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "p");
            odx_cbor_enc_int(&enc, 30);
        } else {
            odx_cbor_enc_map(&enc, 3U);
            odx_cbor_enc_cstr(&enc, "id");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "kind");
            odx_cbor_enc_uint(&enc, ODX_LINK_KIND_PARAM);
            odx_cbor_enc_cstr(&enc, "val");
            odx_cbor_enc_int(&enc, 3);
        }
        size_t isz = odx_cbor_enc_size(&enc);
        odx_cbor_enc_init(&enc, cb, sizeof(cb));
        odx_cbor_enc_map(&enc, 3U);
        odx_cbor_enc_cstr(&enc, "total");
        odx_cbor_enc_uint(&enc, 10U);
        odx_cbor_enc_cstr(&enc, "next");
        odx_cbor_enc_uint(&enc, (tc == 5) ? 5U : 6U);
        odx_cbor_enc_cstr(&enc, "items");
        odx_cbor_enc_array(&enc, (tc == 5) ? 0U : 1U);
        size_t hsz = odx_cbor_enc_size(&enc);
        if (tc != 5) memcpy(&cb[hsz], icb, isz);
        feed_host_resp(ODX_LINK_SYS_BROWSE_MASK, cb, (uint16_t)(hsz + ((tc == 5) ? 0U : isz)));
    }

    /* Stream wraparound timestamps & lookup miss & ODX_VAL_NONE */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_i32(&g_node, 10U, 111, 0xFFFFFFF0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_flush(&g_node));
    uint8_t uw[ODX_DEFAULT_FRAME_SIZE];
    uint16_t ulen = 0U;
    TEST_ASSERT_TRUE(odx_mock_dgram_pop(&g_bus.dgram_a_to_b, uw, &ulen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_dgram(&g_host, uw, ulen, 10U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_i32(&g_node, 10U, 222, 0x00000010U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_flush(&g_node));
    TEST_ASSERT_TRUE(odx_mock_dgram_pop(&g_bus.dgram_a_to_b, uw, &ulen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_dgram(&g_host, uw, ulen, 15U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_i32(&g_node, 10U, 333, 0xFFFFFF00U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_flush(&g_node));
    TEST_ASSERT_TRUE(odx_mock_dgram_pop(&g_bus.dgram_a_to_b, uw, &ulen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_dgram(&g_host, uw, ulen, 20U));
    odx_link_val_t sv = {0};
    sv.type = ODX_VAL_NONE;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_val(&g_node, 10U, &sv, 1U));
    TEST_ASSERT_NOT_EQUAL_INT32(ODX_OK, odx_link_stream_last_val(&g_host, 999U, &sv, NULL));

    /* Client send_reliable failure canceling active pending_schema */
    odx_transport_t ftr;
    memset(&ftr, 0, sizeof(ftr));
    ftr.send_reliable = s2_fail_rel;
    ftr.is_ready = s2_ready_true;
    odx_link_cfg_t fc;
    odx_link_cfg_init(&fc, 1U, 1U);
    fc.transport = &ftr;
    fc.pipe_rx_buf = g_n_trx;
    fc.pipe_rx_buf_cap = sizeof(g_n_trx);
    fc.pipe_tx_buf = g_n_ttx;
    fc.pipe_tx_buf_cap = sizeof(g_n_ttx);
    fc.entries = g_n_ent;
    fc.entries_cap = 8U;
    fc.pipe_req_timeout_ms = 0U;
    odx_link_t fl;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&fl, &fc));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_link_param_get_async(&fl, 1U, 0U, sy_pget, &g_obs));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_link_browse_async(&fl, 0U, 10U, sy_bitem, sy_bdone, &g_obs));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_sync_client_hello_and_browse_resp_edges);
    RUN_TEST(test_sync_browse_item_and_ops_edges);
    RUN_TEST(test_browse_proto_client_and_stream_wrap_edges);
    return UNITY_END();
}
