/* SPDX-License-Identifier: Apache-2.0 */
#include <math.h>
#include <string.h>

#include "mock_io.h"
#include "unity.h"

typedef struct {
    bool hello_done;
    odx_status_t hello_st;
    odx_link_hello_info_t hello;
    bool browse_done;
    odx_status_t browse_st;
    uint16_t items_cnt;
    odx_link_remote_item_t items[8];
} obs_t;

static odx_mock_bus_t g_bus;
static obs_t g_obs;

void setUp(void) { memset(&g_obs, 0, sizeof(g_obs)); }
void tearDown(void) {}

static void on_hello(void *ctx, odx_status_t st, const odx_link_hello_info_t *info) {
    obs_t *o = (obs_t *)ctx;
    o->hello_done = true;
    o->hello_st = st;
    if (info != NULL) { o->hello = *info; }
}

static void on_item(void *ctx, const odx_link_remote_item_t *it) {
    obs_t *o = (obs_t *)ctx;
    if ((o->items_cnt < 8U) && (it != NULL)) { o->items[o->items_cnt++] = *it; }
}

static void on_done(void *ctx, odx_status_t st, uint16_t total, uint16_t next) {
    (void)total;
    (void)next;
    obs_t *o = (obs_t *)ctx;
    o->browse_done = true;
    o->browse_st = st;
}

static void init_pair(odx_link_t *srv, odx_link_t *cli, uint16_t max_frame) {
    static uint8_t s_dt[512], s_prx[1024], s_ptx[512], c_dt[512], c_prx[1024], c_ptx[512];
    static odx_link_entry_t s_ent[8], c_ent[8];
    odx_mock_bus_init(&g_bus, false);
    odx_link_cfg_t sc, cc;
    odx_link_cfg_init(&sc, 1U, 0x11110001U);
    sc.transport = &g_bus.transport_a;
    sc.transport_ctx = &g_bus.ctx_a;
    sc.dgram_tx_buf = s_dt;
    sc.dgram_tx_buf_cap = sizeof(s_dt);
    sc.pipe_rx_buf = s_prx;
    sc.pipe_rx_buf_cap = sizeof(s_prx);
    sc.pipe_tx_buf = s_ptx;
    sc.pipe_tx_buf_cap = sizeof(s_ptx);
    sc.entries = s_ent;
    sc.entries_cap = 8U;
    sc.dgram_max_frame = max_frame;
    sc.pipe_max_frame = max_frame;
    sc.local_dgram_ep = 10U;
    odx_link_cfg_init(&cc, 2U, 0x22220002U);
    cc.transport = &g_bus.transport_b;
    cc.transport_ctx = &g_bus.ctx_b;
    cc.dgram_tx_buf = c_dt;
    cc.dgram_tx_buf_cap = sizeof(c_dt);
    cc.pipe_rx_buf = c_prx;
    cc.pipe_rx_buf_cap = sizeof(c_prx);
    cc.pipe_tx_buf = c_ptx;
    cc.pipe_tx_buf_cap = sizeof(c_ptx);
    cc.entries = c_ent;
    cc.entries_cap = 8U;
    cc.dgram_max_frame = max_frame;
    cc.pipe_max_frame = max_frame;
    cc.local_dgram_ep = 20U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(srv, &sc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(cli, &cc));
}

static void pump_pair(odx_link_t *srv, odx_link_t *cli, uint32_t steps) {
    for (uint32_t i = 0U; i < steps; ++i) {
        odx_mock_bus_advance_ms(&g_bus, 1U);
        (void)odx_link_poll(srv, g_bus.now_ms);
        (void)odx_link_poll(cli, g_bus.now_ms);
    }
}

static void test_units_symbols_and_setter_guards(void) {
    TEST_ASSERT_EQUAL_STRING("V", odx_unit_symbol(ODX_UNIT_VOLT));
    TEST_ASSERT_EQUAL_STRING("A", odx_unit_symbol(ODX_UNIT_AMPERE));
    TEST_ASSERT_EQUAL_STRING("Hz", odx_unit_symbol(ODX_UNIT_HERTZ));
    TEST_ASSERT_EQUAL_STRING("degC", odx_unit_symbol(ODX_UNIT_CELSIUS));
    TEST_ASSERT_EQUAL_STRING("Ohm", odx_unit_symbol(ODX_UNIT_OHM));
    TEST_ASSERT_EQUAL_STRING("N*m", odx_unit_symbol(ODX_UNIT_NEWTON_METER));
    TEST_ASSERT_EQUAL_STRING("bit/s", odx_unit_symbol(ODX_UNIT_BIT_PER_SEC));
    TEST_ASSERT_EQUAL_STRING("", odx_unit_symbol(ODX_UNIT_NONE));
    TEST_ASSERT_EQUAL_STRING("", odx_unit_symbol(ODX_UNIT_USER_MIN));

    TEST_ASSERT_EQUAL_STRING("y", odx_si_prefix_symbol(ODX_SI_YOCTO));
    TEST_ASSERT_EQUAL_STRING("u", odx_si_prefix_symbol(ODX_SI_MICRO));
    TEST_ASSERT_EQUAL_STRING("m", odx_si_prefix_symbol(ODX_SI_MILLI));
    TEST_ASSERT_EQUAL_STRING("", odx_si_prefix_symbol(ODX_SI_NONE));
    TEST_ASSERT_EQUAL_STRING("k", odx_si_prefix_symbol(ODX_SI_KILO));
    TEST_ASSERT_EQUAL_STRING("M", odx_si_prefix_symbol(ODX_SI_MEGA));
    TEST_ASSERT_EQUAL_STRING("Y", odx_si_prefix_symbol(ODX_SI_YOTTA));
    TEST_ASSERT_EQUAL_STRING("", odx_si_prefix_symbol((int8_t)-4));
    TEST_ASSERT_TRUE(odx_si_prefix_valid(-24) && odx_si_prefix_valid(24));
    TEST_ASSERT_FALSE(odx_si_prefix_valid(-25) || odx_si_prefix_valid(25));

    odx_link_t srv, cli;
    init_pair(&srv, &cli, 512U);
    float v = 3.3F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_f32(&srv, 1U, "v", &v, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_set_unit(NULL, 1U, ODX_UNIT_VOLT, ODX_SI_NONE));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_set_unit(&srv, 1U, ODX_UNIT_NONE, ODX_SI_MILLI));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_set_unit(&srv, 1U, ODX_UNIT_VOLT, 25));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_set_unit(&srv, 1U, ODX_UNIT_VOLT, -25));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, odx_link_set_unit(&srv, 99U, ODX_UNIT_VOLT, ODX_SI_NONE));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN,
                            odx_link_set_kind_unit(&srv, 1U, ODX_LINK_KIND_STREAM, ODX_UNIT_VOLT, ODX_SI_NONE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_set_kind_unit(&srv, 1U, ODX_LINK_KIND_PARAM, ODX_UNIT_VOLT, ODX_SI_MILLI));
}

static size_t capture_browse_raw(odx_link_t *srv, uint8_t *out, size_t cap) {
    uint8_t req[64];
    uint16_t rlen = 0U;
    odx_hdr_t rh = {ODX_FRAME_MAGIC,
                    ODX_PROTO_VERSION,
                    ODX_MSG_SCHEMA_REQ,
                    2U,
                    ODX_FLAG_NONE,
                    0x22220002U,
                    1U,
                    1U,
                    (uint16_t)(ODX_LINK_SYS_BROWSE_MASK | 0U),
                    0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 512U, &rh, NULL, req, sizeof(req), &rlen, NULL));
    while (odx_mock_pipe_pop(&g_bus.pipe_a_to_b, out, cap) > 0U) {}
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(srv, req, rlen));
    (void)odx_link_poll(srv, 5U);
    return odx_mock_pipe_pop(&g_bus.pipe_a_to_b, out, cap);
}

static void feed_forged_browse_item(odx_link_t *cli, uint16_t req_id, const uint8_t *item_cbor, size_t item_len) {
    uint8_t body[128], frm[192];
    uint16_t flen = 0U;
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, body, sizeof(body));
    (void)odx_cbor_enc_map(&enc, 3U);
    (void)odx_cbor_enc_cstr(&enc, "total");
    (void)odx_cbor_enc_uint(&enc, 1U);
    (void)odx_cbor_enc_cstr(&enc, "next");
    (void)odx_cbor_enc_uint(&enc, 1U);
    (void)odx_cbor_enc_cstr(&enc, "items");
    (void)odx_cbor_enc_array(&enc, 1U);
    size_t hdr_len = odx_cbor_enc_size(&enc);
    memcpy(body + hdr_len, item_cbor, item_len);
    size_t blen = hdr_len + item_len;

    odx_hdr_t sh = {ODX_FRAME_MAGIC,
                    ODX_PROTO_VERSION,
                    ODX_MSG_SCHEMA_RESP,
                    1U,
                    ODX_FLAG_IS_RESPONSE,
                    0x11110001U,
                    req_id,
                    10U,
                    (uint16_t)(ODX_LINK_SYS_BROWSE_MASK | 0U),
                    (uint16_t)blen};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 512U, &sh, body, frm, sizeof(frm), &flen, NULL));
    g_obs.browse_done = false;
    g_obs.browse_st = ODX_OK;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(cli, 0U, 500U, on_item, on_done, &g_obs));
    (void)odx_mock_pipe_pop(&g_bus.pipe_b_to_a, body, sizeof(body));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(cli, frm, flen));
    TEST_ASSERT_TRUE(g_obs.browse_done);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_SYNTAX, g_obs.browse_st);
}

static void test_browse_units_wire_size_roundtrip_and_guards(void) {
    odx_link_t srv, cli;
    init_pair(&srv, &cli, 512U);
    float v = 1.5F, f = 5000.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_f32(&srv, 1U, "v", &v, ODX_RW));
    uint8_t raw0[512], raw1[512];
    size_t len0 = capture_browse_raw(&srv, raw0, sizeof(raw0));
    /* No unit -> zero extra keys; setting 0/0 gives identical frame length and bytes */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_set_unit(&srv, 1U, ODX_UNIT_NONE, ODX_SI_NONE));
    size_t len1 = capture_browse_raw(&srv, raw1, sizeof(raw1));
    TEST_ASSERT_EQUAL_UINT64(len0, len1);
    TEST_ASSERT_EQUAL_MEMORY(raw0, raw1, len0);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_set_unit(&srv, 1U, ODX_UNIT_VOLT, ODX_SI_MILLI));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_f32(&srv, 2U, "f", &f, 10U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_set_unit(&srv, 2U, ODX_UNIT_HERTZ, ODX_SI_KILO));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&cli, 500U, on_hello, &g_obs));
    pump_pair(&srv, &cli, 10U);
    TEST_ASSERT_TRUE(g_obs.hello_done && (g_obs.hello_st == ODX_OK));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&cli, 0U, 500U, on_item, on_done, &g_obs));
    pump_pair(&srv, &cli, 10U);
    TEST_ASSERT_TRUE(g_obs.browse_done && (g_obs.browse_st == ODX_OK));
    TEST_ASSERT_EQUAL_UINT16(2U, g_obs.items_cnt);
    TEST_ASSERT_EQUAL_UINT16(ODX_UNIT_VOLT, g_obs.items[0].unit_code);
    TEST_ASSERT_EQUAL_INT8(ODX_SI_MILLI, g_obs.items[0].si_prefix);
    TEST_ASSERT_EQUAL_UINT16(ODX_UNIT_HERTZ, g_obs.items[1].unit_code);
    TEST_ASSERT_EQUAL_INT8(ODX_SI_KILO, g_obs.items[1].si_prefix);

    /* Reject duplicate "u", out-of-range "p", and "p" without "u" */
    uint8_t item_buf[96];
    for (int mode = 0; mode < 3; ++mode) {
        odx_cbor_enc_t e;
        odx_cbor_enc_init(&e, item_buf, sizeof(item_buf));
        (void)odx_cbor_enc_map(&e, (mode == 2) ? 7U : 8U);
        (void)odx_cbor_enc_cstr(&e, "id");
        (void)odx_cbor_enc_uint(&e, 1U);
        (void)odx_cbor_enc_cstr(&e, "kind");
        (void)odx_cbor_enc_uint(&e, ODX_LINK_KIND_PARAM);
        (void)odx_cbor_enc_cstr(&e, "type");
        (void)odx_cbor_enc_uint(&e, ODX_VAL_F32);
        (void)odx_cbor_enc_cstr(&e, "flags");
        (void)odx_cbor_enc_uint(&e, ODX_RW);
        (void)odx_cbor_enc_cstr(&e, "period");
        (void)odx_cbor_enc_uint(&e, 0U);
        (void)odx_cbor_enc_cstr(&e, "name");
        (void)odx_cbor_enc_cstr(&e, "x");
        if (mode == 0) {
            (void)odx_cbor_enc_cstr(&e, "u");
            (void)odx_cbor_enc_uint(&e, ODX_UNIT_VOLT);
            (void)odx_cbor_enc_cstr(&e, "u");
            (void)odx_cbor_enc_uint(&e, ODX_UNIT_AMPERE);
        } else if (mode == 1) {
            (void)odx_cbor_enc_cstr(&e, "u");
            (void)odx_cbor_enc_uint(&e, ODX_UNIT_VOLT);
            (void)odx_cbor_enc_cstr(&e, "p");
            (void)odx_cbor_enc_int(&e, 25);
        } else {
            (void)odx_cbor_enc_cstr(&e, "p");
            (void)odx_cbor_enc_int(&e, ODX_SI_MILLI);
        }
        feed_forged_browse_item(&cli, (uint16_t)cli.session.next_req_id, item_buf, odx_cbor_enc_size(&e));
    }
}

static void test_catalog_hash_determinism_sensitivity_and_hello(void) {
    TEST_ASSERT_EQUAL_UINT64(0ULL, odx_link_catalog_hash(NULL));

    odx_link_t a, b;
    init_pair(&a, &b, 512U);
    float va = 1.0F, vb = 99.0F, sa = 2.0F, sb = 3.0F;
    float neg_zero = -0.0F, pos_zero = 0.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f32(&a, 1U, "v", &va, neg_zero, 10.0F, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f32(&b, 1U, "v", &vb, pos_zero, 10.0F, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_f32(&a, 2U, "s", &sa, 20U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_f32(&b, 2U, "s", &sb, 20U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_set_unit(&a, 1U, ODX_UNIT_VOLT, ODX_SI_MILLI));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_set_unit(&b, 1U, ODX_UNIT_VOLT, ODX_SI_MILLI));

    uint64_t ha = odx_link_catalog_hash(&a);
    uint64_t hb = odx_link_catalog_hash(&b);
    TEST_ASSERT_TRUE(ha != 0ULL);
    TEST_ASSERT_EQUAL_UINT64(ha, hb);

    /* Changing runtime param value or runtime stream period_ms leaves catalog_hash intact */
    va = 4.25F;
    a.cfg.entries[1].period_ms = 250U;
    TEST_ASSERT_EQUAL_UINT64(ha, odx_link_catalog_hash(&a));

    /* Changing any schema metadata changes catalog_hash */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_set_unit(&a, 1U, ODX_UNIT_VOLT, ODX_SI_KILO));
    uint64_t hc = odx_link_catalog_hash(&a);
    TEST_ASSERT_TRUE(hc != ha);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i32(&a, 3U, "n", NULL, ODX_RO));
    TEST_ASSERT_TRUE(odx_link_catalog_hash(&a) != hc);

    /* Full HELLO carries hash and validates odx_link_hello_matches_hash */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&b, 500U, on_hello, &g_obs));
    pump_pair(&a, &b, 10U);
    TEST_ASSERT_TRUE(g_obs.hello_done && (g_obs.hello_st == ODX_OK));
    TEST_ASSERT_EQUAL_UINT64(odx_link_catalog_hash(&a), g_obs.hello.catalog_hash);
    TEST_ASSERT_TRUE(odx_link_hello_matches_hash(&g_obs.hello, a.cfg.node_id, a.pub_count, g_obs.hello.catalog_hash));
    TEST_ASSERT_FALSE(odx_link_hello_matches_hash(&g_obs.hello, 99U, a.pub_count, g_obs.hello.catalog_hash));
    TEST_ASSERT_FALSE(odx_link_hello_matches_hash(&g_obs.hello, a.cfg.node_id, 99U, g_obs.hello.catalog_hash));
    TEST_ASSERT_FALSE(odx_link_hello_matches_hash(&g_obs.hello, a.cfg.node_id, a.pub_count, ha));

    /* Compact HELLO (pipe_max_frame = 80U) omits hash -> 0ULL and matches_hash == false */
    init_pair(&a, &b, 80U);
    memset(&g_obs, 0, sizeof(g_obs));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&b, 500U, on_hello, &g_obs));
    pump_pair(&a, &b, 10U);
    TEST_ASSERT_TRUE(g_obs.hello_done && (g_obs.hello_st == ODX_OK));
    TEST_ASSERT_EQUAL_UINT64(0ULL, g_obs.hello.catalog_hash);
    TEST_ASSERT_FALSE(odx_link_hello_matches_hash(&g_obs.hello, a.cfg.node_id, a.pub_count, hb));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_units_symbols_and_setter_guards);
    RUN_TEST(test_browse_units_wire_size_roundtrip_and_guards);
    RUN_TEST(test_catalog_hash_determinism_sensitivity_and_hello);
    return UNITY_END();
}
