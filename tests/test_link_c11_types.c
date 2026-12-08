/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include <limits.h>
#include <stdint.h>
#include <string.h>
#include "mock_io.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/ordatrix.h"

static odx_mock_bus_t g_bus;

static odx_link_t g_node;

static odx_link_t g_host;

static uint8_t g_n_utx[ODX_DEFAULT_FRAME_SIZE];

static uint8_t g_n_trx[4096], g_n_ttx[4096];

static odx_link_entry_t g_n_ent[32];

static odx_link_rx_sample_t g_n_rx[16];

static uint8_t g_h_utx[ODX_DEFAULT_FRAME_SIZE];

static uint8_t g_h_trx[4096], g_h_ttx[4096];

static odx_link_entry_t g_h_ent[16];

static odx_link_rx_sample_t g_h_rx[16];

static uint32_t g_now_ms;

static int32_t g_dgram_rc;

static int32_t g_pipe_rc;

static uint32_t custom_tick(void *c) {
    (void)c;
    return g_now_ms;
}

static int32_t custom_send_dgram(void *c, const uint8_t *f, uint16_t l) {
    (void)c;
    (void)f;
    return (g_dgram_rc < 0) ? g_dgram_rc : (int32_t)l;
}

static int32_t custom_send_pipe(void *c, const uint8_t *d, uint16_t l) {
    (void)c;
    (void)d;
    return (g_pipe_rc < 0) ? g_pipe_rc : (int32_t)l;
}

static odx_status_t ok_cmd3(void *c, int64_t a) {
    (void)c;
    (void)a;
    return ODX_OK;
}

static void noop_cd(void *c, const odx_cmd_result_t *r) {
    (void)c;
    (void)r;
}

static void noop_pg(void *c, odx_status_t s, uint16_t id, const odx_link_val_t *v) {
    (void)c;
    (void)s;
    (void)id;
    (void)v;
}

static void noop_hl(void *c, odx_status_t s, const odx_link_hello_info_t *i) {
    (void)c;
    (void)s;
    (void)i;
}

static void noop_bi(void *c, const odx_link_remote_item_t *i) {
    (void)c;
    (void)i;
}

static void noop_bd(void *c, odx_status_t s, uint16_t t, uint16_t n) {
    (void)c;
    (void)s;
    (void)t;
    (void)n;
}

static void pump3(void) {
    uint8_t ub[ODX_DEFAULT_FRAME_SIZE + 16U];
    uint16_t ul = 0U;
    uint8_t tb[4096];
    for (int i = 0; i < 16; ++i) {
        (void)odx_link_poll(&g_node, g_bus.now_ms);
        (void)odx_link_poll(&g_host, g_bus.now_ms);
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
        if (!p) { break; }
    }
}

static void send_host_dgram_i64(uint32_t seq, uint16_t id, uint8_t vt, int64_t val) {
    uint8_t pl[24], f[ODX_DEFAULT_FRAME_SIZE];
    uint16_t fl = 0U;
    odx_le_write_u16(&pl[0], 12U);
    odx_le_write_u16(&pl[2], 1U);
    odx_le_write_u32(&pl[4], 0U);
    odx_le_write_u32(&pl[8], 1U);
    odx_le_write_u16(&pl[12], id);
    pl[14] = vt;
    pl[15] = 0U;
    odx_le_write_i64(&pl[16], val);
    odx_hdr_t h = {ODX_FRAME_MAGIC,
                   ODX_PROTO_VERSION,
                   ODX_MSG_TELEMETRY_BATCH,
                   1U,
                   0U,
                   0x11110001U,
                   seq,
                   10U,
                   ODX_LINK_SCHEMA_STREAM,
                   24U};
    odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &h, pl, f, sizeof(f), &fl, NULL);
    (void)odx_link_feed_dgram(&g_host, f, fl, 10U);
}

void setUp(void) {
    odx_mock_bus_init(&g_bus, false);
    g_now_ms = 0U;
    g_dgram_rc = 0;
    g_pipe_rc = 0;
    odx_link_cfg_t nc = {&g_bus.dgram_io_a,
                         &g_bus.ctx_a,
                         &g_bus.pipe_io_a,
                         &g_bus.ctx_a,
                         g_n_utx,
                         sizeof(g_n_utx),
                         g_n_trx,
                         sizeof(g_n_trx),
                         g_n_ttx,
                         sizeof(g_n_ttx),
                         g_n_ent,
                         32U,
                         g_n_rx,
                         16U,
                         NULL,
                         NULL,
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
                         g_h_utx,
                         sizeof(g_h_utx),
                         g_h_trx,
                         sizeof(g_h_trx),
                         g_h_ttx,
                         sizeof(g_h_ttx),
                         g_h_ent,
                         16U,
                         g_h_rx,
                         16U,
                         NULL,
                         NULL,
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

void test_types_inline_wrappers_and_stream_as_guards(void) {
    bool vb = true, rxb = false;
    int32_t vi32 = -5, rxi32 = 0;
    uint32_t vu32 = 10U, rxu32 = 0U;
    int64_t vi64 = -100, rxi64 = 0;
    uint64_t vu64 = 200ULL, rxu64 = 0ULL;
    float vf32 = 1.5F, rxf32 = 0.0F;
    double vf64 = 2.5, rxf64 = 0.0;

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_param_bind_bool(&g_node, 1U, "b", &vb, false, true, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_bool(&g_node, 1U, "rb", &vb, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_i32(&g_node, 2U, "i32", &vi32, -50, 50, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i32(&g_node, 3U, "ri32", &vi32, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_u32(&g_node, 4U, "u32", &vu32, 0U, 99U, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_u32(&g_node, 5U, "ru32", &vu32, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_i64(&g_node, 6U, "i64", &vi64, -999, 999, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i64(&g_node, 7U, "ri64", &vi64, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_u64(&g_node, 8U, "u64", &vu64, 0ULL, 999ULL, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_u64(&g_node, 9U, "ru64", &vu64, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f32(&g_node, 10U, "f32", &vf32, -5.0F, 5.0F, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_f32(&g_node, 11U, "rf32", &vf32, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f64(&g_node, 12U, "f64", &vf64, -9.0, 9.0, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_f64(&g_node, 13U, "rf64", &vf64, ODX_ACCESS_RW));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_bool(&g_node, 21U, "sb", &vb, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_i32(&g_node, 22U, "si32", &vi32, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_u32(&g_node, 23U, "su32", &vu32, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_i64(&g_node, 24U, "si64", &vi64, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_u64(&g_node, 25U, "su64", &vu64, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_f32(&g_node, 26U, "sf32", &vf32, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_f64(&g_node, 27U, "sf64", &vf64, 0U));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_bool(&g_host, 21U, "rb", &rxb));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_i32(&g_host, 22U, "ri32", &rxi32));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_u32(&g_host, 23U, "ru32", &rxu32));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_i64(&g_host, 24U, "ri64", &rxi64));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_u64(&g_host, 25U, "ru64", &rxu64));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_f32(&g_host, 26U, "rf32", &rxf32));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_f64(&g_host, 27U, "rf64", &rxf64));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bool(&g_node, 21U, true, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_i32(&g_node, 22U, -5, 2U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_u32(&g_node, 23U, 10U, 3U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_i64(&g_node, 24U, -100, 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_u64(&g_node, 25U, 200ULL, 5U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_f32(&g_node, 26U, 1.5F, 6U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_f64(&g_node, 27U, 2.5, 7U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_flush(&g_node));
    pump3();

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_last_bool(&g_host, 21U, &rxb, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_last_i32(&g_host, 22U, &rxi32, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_last_u32(&g_host, 23U, &rxu32, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_last_i64(&g_host, 24U, &rxi64, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_last_u64(&g_host, 25U, &rxu64, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_last_f32(&g_host, 26U, &rxf32, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_last_f64(&g_host, 27U, &rxf64, NULL));

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_last_as(&g_host, 21U, ODX_VAL_BOOL, &rxb, 2U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_last_as(&g_host, 22U, ODX_VAL_I32, &rxi32, 2U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_last_as(&g_host, 24U, ODX_VAL_I64, &rxi64, 2U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_last_as(&g_host, 21U, 99U, &rxb, 1U, NULL));

    /* All 7 param_set_* calls */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_bool(&g_host, 1U, false, false, 100U, noop_cd, NULL));
    pump3();
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_i32(&g_host, 2U, 5, false, 100U, noop_cd, NULL));
    pump3();
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_u32(&g_host, 4U, 15U, false, 100U, noop_cd, NULL));
    pump3();
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_i64(&g_host, 6U, 25, false, 100U, noop_cd, NULL));
    pump3();
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_u64(&g_host, 8U, 35ULL, false, 100U, noop_cd, NULL));
    pump3();
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_f32(&g_host, 10U, 2.5F, false, 100U, noop_cd, NULL));
    pump3();
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_f64(&g_host, 12U, 3.5, false, 100U, noop_cd, NULL));
    pump3();
}

void test_types_val_proto_stream_poll_and_client_failures(void) {
    /* Unbound param write + write-only read + non-finite bound float read */
    float bad_f = 1.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_f32(&g_node, 1U, "unb", NULL, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i32(&g_node, 2U, "wo", NULL, ODX_LINK_WRITE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_f32(&g_node, 3U, "bf", &bad_f, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_i32(&g_node, 4U, "rxb", (int32_t *)&g_now_ms));

    /* Short buffer sweep on on_schema_read(HELLO, PARAM, BROWSE) */
    uint8_t sbuf[64];
    for (uint16_t sz = 0U; sz <= 28U; ++sz) {
        uint16_t ol = sz;
        (void)g_node.pipe_cbs.on_schema_read(&g_node, ODX_LINK_SYS_HELLO, sbuf, &ol);
        ol = sz;
        (void)g_node.pipe_cbs.on_schema_read(&g_node, 1U, sbuf, &ol);
    }
    uint16_t ol2 = 64U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, g_node.pipe_cbs.on_schema_read(&g_node, 2U, sbuf, &ol2));
    uint32_t nan_bits = 0x7FC00000U;
    memcpy(&bad_f, &nan_bits, sizeof(bad_f));
    ol2 = 64U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, g_node.pipe_cbs.on_schema_read(&g_node, 3U, sbuf, &ol2));
    ol2 = 64U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL,
                            g_node.pipe_cbs.on_schema_read(&g_node, ODX_LINK_SYS_BROWSE_MASK, sbuf, &ol2));
    uint8_t bbuf[256];
    uint16_t ol3 = (uint16_t)sizeof(bbuf);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_node.pipe_cbs.on_schema_read(&g_node, ODX_LINK_SYS_BROWSE_MASK, bbuf, &ol3));

    /* Write to unbound param ID 1 */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_f32(&g_host, 1U, 7.5F, false, 100U, noop_cd, NULL));
    pump3();
    TEST_ASSERT_FLOAT_WITHIN(0.01F, 7.5F, g_node.cfg.entries[0].storage.v.f32);

    /* val_convert remaining paths & dec_cbor_val edge cases */
    odx_link_val_t s, d;
    memset(&s, 0, sizeof(s));
    s.type = ODX_VAL_F32;
    s.v.f32 = 3.25F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&s, ODX_VAL_F32, &d));
    s.v.f32 = bad_f;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_link_val_convert(&s, ODX_VAL_F64, &d));
    s.type = ODX_VAL_I64;
    s.v.i64 = (int64_t)INT32_MIN - 10LL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, odx_link_val_convert(&s, ODX_VAL_I32, &d));

    /* Feed PARAM_WRITE with F64->F32 valid/overflow, I32/U32 overflow, bad CBOR text */
    uint8_t cbuf[64];
    odx_cbor_enc_t enc;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i32(&g_node, 5U, "i5", NULL, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_u32(&g_node, 6U, "u6", NULL, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&g_node, 20U, "c20", ok_cmd3, NULL, ODX_ACCESS_RW_SBO));

    odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "val");
    odx_cbor_enc_f64(&enc, 2.25);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_node.pipe_cbs.on_cmd_exec(&g_node, ODX_LINK_SYS_PARAM_WRITE, cbuf,
                                                                (uint16_t)odx_cbor_enc_size(&enc)));
    odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "val");
    odx_cbor_enc_cstr(&enc, "bad");
    TEST_ASSERT_NOT_EQUAL_INT32(ODX_OK, g_node.pipe_cbs.on_cmd_exec(&g_node, ODX_LINK_SYS_PARAM_WRITE, cbuf,
                                                                    (uint16_t)odx_cbor_enc_size(&enc)));
    odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 5U);
    odx_cbor_enc_cstr(&enc, "val");
    odx_cbor_enc_int(&enc, (int64_t)INT32_MAX + 5LL);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, g_node.pipe_cbs.on_cmd_exec(&g_node, ODX_LINK_SYS_PARAM_WRITE, cbuf,
                                                                          (uint16_t)odx_cbor_enc_size(&enc)));
    odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 6U);
    odx_cbor_enc_cstr(&enc, "val");
    odx_cbor_enc_uint(&enc, (uint64_t)UINT32_MAX + 5ULL);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, g_node.pipe_cbs.on_cmd_exec(&g_node, ODX_LINK_SYS_PARAM_WRITE, cbuf,
                                                                          (uint16_t)odx_cbor_enc_size(&enc)));
    /* Truncated CBOR map & cmd_cancel user cmd */
    uint8_t trunc[2] = {0xA2U, 0xFFU};
    TEST_ASSERT_NOT_EQUAL_INT32(ODX_OK, g_node.pipe_cbs.on_cmd_exec(&g_node, ODX_LINK_SYS_PARAM_WRITE, trunc, 2U));
    TEST_ASSERT_NOT_EQUAL_INT32(ODX_OK, g_node.pipe_cbs.on_cmd_exec(&g_node, 20U, NULL, 2U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SBO_NOT_ARMED, g_node.pipe_cbs.on_cmd_exec(&g_node, 20U, NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_node.pipe_cbs.on_cmd_prepare(&g_node, 20U, NULL, 0U));
    g_node.pipe_cbs.on_cmd_cancel(&g_node, 20U);

    /* Host fire-and-forget hello_dgram + stream rec I32/U32 out of range */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_send_hello_ep(&g_host, 52002U, 0U, NULL, NULL));
    send_host_dgram_i64(1U, 1U, ODX_VAL_I32, (int64_t)INT32_MAX + 1LL);
    send_host_dgram_i64(2U, 1U, ODX_VAL_U32, (int64_t)UINT32_MAX + 5LL);

    /* Failing send_bytes rollback + failing dgram_tx_poll + watchdog rx_poll + no-rxcache feed */
    odx_dgram_io_t cuio = {custom_send_dgram, custom_tick, NULL};
    odx_pipe_io_t ctio = {custom_send_pipe, custom_tick, NULL};
    odx_link_t fail_l;
    odx_link_cfg_t fc = {&cuio,   NULL,
                         &ctio,   NULL,
                         g_h_utx, sizeof(g_h_utx),
                         g_h_trx, sizeof(g_h_trx),
                         g_h_ttx, sizeof(g_h_ttx),
                         g_h_ent, 8U,
                         NULL,    0U,
                         NULL,    NULL,
                         2U,      0x55550001U,
                         1U,      0U,
                         0U,      0U,
                         500U,    10U,
                         20U,     200U,
                         500U,    0U,
                         0U,      NULL,
                         NULL,    ODX_CRC32C,
                         false,   0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&fail_l, &fc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_i32(&fail_l, 1U, 5, 1U));
    g_dgram_rc = ODX_ERR_IO;
    g_now_ms = 25U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_link_poll(&fail_l, 25U)); /* dgram_tx_poll err */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_link_feed_dgram(&fail_l, g_n_utx, 0U, 25U));
    /* Watchdog timeout in rx_poll (after 1 valid dgram stream pkt sets has_peer) */
    uint8_t pl[24], uf[ODX_DEFAULT_FRAME_SIZE];
    uint16_t ufl = 0U;
    odx_le_write_u16(&pl[0], 12U);
    odx_le_write_u16(&pl[2], 1U);
    odx_le_write_u32(&pl[4], 0U);
    odx_le_write_u32(&pl[8], 1U);
    odx_le_write_u16(&pl[12], 1U);
    pl[14] = ODX_VAL_I32;
    pl[15] = 0U;
    odx_le_write_i64(&pl[16], 42);
    odx_hdr_t uh = {ODX_FRAME_MAGIC,
                    ODX_PROTO_VERSION,
                    ODX_MSG_TELEMETRY_BATCH,
                    1U,
                    0U,
                    0x11110001U,
                    1U,
                    25U,
                    ODX_LINK_SCHEMA_STREAM,
                    24U};
    odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &uh, pl, uf, sizeof(uf), &ufl, NULL);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_dgram(&fail_l, uf, ufl, 25U)); /* rx_cache == NULL branch */
    g_dgram_rc = 0;
    g_now_ms = 55U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_link_poll(&fail_l, 55U));

    g_pipe_rc = ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_link_param_get_async(&fail_l, 1U, 100U, noop_pg, NULL));
    TEST_ASSERT_EQUAL_UINT8(0U, fail_l.pending_schema_kind);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_link_hello_req_async(&fail_l, 100U, noop_hl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_link_browse_async(&fail_l, 0U, 100U, noop_bi, noop_bd, NULL));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_types_inline_wrappers_and_stream_as_guards);
    RUN_TEST(test_types_val_proto_stream_poll_and_client_failures);
    return UNITY_END();
}
