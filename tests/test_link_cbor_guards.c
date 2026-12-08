/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include <float.h>
#include <limits.h>
#include <stdint.h>
#include <string.h>
#include "mock_io.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/ordatrix.h"

typedef struct {
    bool done;
    odx_cmd_result_t res;
} guard_cmd_w_t;

typedef struct {
    bool done;
    odx_status_t st;
    uint16_t id;
    odx_link_val_t val;
} guard_pg_w_t;

typedef struct {
    bool done;
    odx_status_t st;
    uint16_t tot;
    uint16_t nxt;
    uint32_t items;
} guard_br_w_t;

typedef struct {
    bool done;
    odx_status_t st;
    odx_link_hello_info_t info;
} guard_hl_w_t;

static odx_mock_bus_t g_bus;

static odx_link_t g_node;

static odx_link_t g_host;

static uint8_t g_n_utx[ODX_DEFAULT_FRAME_SIZE];

static uint8_t g_n_trx[4096];

static uint8_t g_n_ttx[4096];

static odx_link_entry_t g_n_ent[16];

static odx_link_rx_sample_t g_n_rx[4];

static uint8_t g_h_utx[ODX_DEFAULT_FRAME_SIZE];

static uint8_t g_h_trx[4096];

static uint8_t g_h_ttx[4096];

static odx_link_entry_t g_h_ent[8];

static odx_link_rx_sample_t g_h_rx[4];

static void on_cdone(void *c, const odx_cmd_result_t *r) {
    guard_cmd_w_t *w = (guard_cmd_w_t *)c;
    w->done = true;
    w->res = *r;
}

static void on_pg(void *c, odx_status_t st, uint16_t id, const odx_link_val_t *v) {
    guard_pg_w_t *w = (guard_pg_w_t *)c;
    w->done = true;
    w->st = st;
    w->id = id;
    if (v != NULL) { w->val = *v; }
}

static void on_hl(void *c, odx_status_t st, const odx_link_hello_info_t *info) {
    guard_hl_w_t *w = (guard_hl_w_t *)c;
    w->done = true;
    w->st = st;
    if (info != NULL) { w->info = *info; }
}

static void on_bi(void *c, const odx_link_remote_item_t *it) {
    (void)it;
    ((guard_br_w_t *)c)->items++;
}

static void on_bd(void *c, odx_status_t st, uint16_t t, uint16_t n) {
    guard_br_w_t *w = (guard_br_w_t *)c;
    w->done = true;
    w->st = st;
    w->tot = t;
    w->nxt = n;
}

static odx_status_t dummy_cmd(void *c, int64_t arg) {
    (void)c;
    return (arg == -1) ? ODX_ERR_REJECTED : ODX_OK;
}

static void pump_cov(void) {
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

static void send_node_pipe(uint8_t msg_type, uint32_t req_id, uint16_t cmd, const uint8_t *pl, uint16_t plen) {
    uint8_t buf[ODX_DEFAULT_FRAME_SIZE];
    uint16_t fl = 0U;
    odx_hdr_t h = {ODX_FRAME_MAGIC, ODX_PROTO_VERSION, msg_type, 2U, 0U, 0x22220002U, req_id, 10U, cmd, plen};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, pl, buf, sizeof(buf), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_node, buf, fl));
}

static void send_host_pipe(uint8_t msg_type, uint32_t req_id, uint16_t cmd, const uint8_t *pl, uint16_t plen) {
    uint8_t buf[ODX_DEFAULT_FRAME_SIZE];
    uint16_t fl = 0U;
    odx_hdr_t h = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION, msg_type, 1U, ODX_FLAG_IS_RESPONSE, 0x11110001U, req_id, 10U, cmd, plen};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, pl, buf, sizeof(buf), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_host, buf, fl));
}

static void send_host_dgram_raw(uint32_t seq, uint16_t sid, const uint8_t *pl, uint16_t plen) {
    uint8_t buf[ODX_DEFAULT_FRAME_SIZE];
    uint16_t fl = 0U;
    odx_hdr_t h = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_TELEMETRY_BATCH, 1U, 0U, 0x11110001U, seq, 10U, sid, plen};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &h, pl, buf, sizeof(buf), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_dgram(&g_host, buf, fl, 10U));
}

static int32_t fail_send_dgram(void *ctx, const uint8_t *frame, uint16_t len) {
    (void)ctx;
    (void)frame;
    (void)len;
    return ODX_ERR_IO;
}

void setUp(void) {
    odx_mock_bus_init(&g_bus, false);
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
                         16U,
                         g_n_rx,
                         4U,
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
                         8U,
                         g_h_rx,
                         4U,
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

void test_guards_inline_helpers_rw_and_nack_timeout(void) {
    bool vb = true, rxb = false;
    int32_t vi32 = -1, rxi32 = 0;
    uint32_t vu32 = 2U, rxu32 = 0U;
    int64_t vi64 = -3, rxi64 = 0;
    uint64_t vu64 = 4ULL, rxu64 = 0ULL;
    float vf32 = 1.0F;
    double vf64 = 2.0, rxf64 = 0.0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_u32(&g_node, 1U, "u32", &vu32, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i64(&g_node, 2U, "i64", &vi64, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_u64(&g_node, 3U, "u64", &vu64, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_f64(&g_node, 4U, "f64", &vf64, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_param_bind_bool(&g_node, 5U, "bp", &vb, false, true, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_bool(&g_node, 5U, "bp", &vb, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i32(&g_node, 6U, "ip", &vi32, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_f32(&g_node, 7U, "fp", &vf32, ODX_ACCESS_RW));
    /* Test param_get_async for ALL bound pointer types (hits read_entry_val cases) */
    guard_pg_w_t pg;
    uint16_t ids[7] = {1U, 2U, 3U, 4U, 5U, 6U, 7U};
    for (int i = 0; i < 7; ++i) {
        memset(&pg, 0, sizeof(pg));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&g_host, ids[i], 200U, on_pg, &pg));
        pump_cov();
        TEST_ASSERT_TRUE(pg.done);
        TEST_ASSERT_EQUAL_INT32(ODX_OK, pg.st);
    }
    /* Set via i32 & u32 inline helpers + invalid NACK on param_get(unknown ID) */
    guard_cmd_w_t cw;
    memset(&cw, 0, sizeof(cw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_i32(&g_host, 6U, 44, false, 200U, on_cdone, &cw));
    pump_cov();
    TEST_ASSERT_EQUAL_INT32(44, vi32);
    memset(&cw, 0, sizeof(cw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_u32(&g_host, 1U, 88U, false, 200U, on_cdone, &cw));
    pump_cov();
    TEST_ASSERT_EQUAL_UINT32(88U, vu32);
    memset(&cw, 0, sizeof(cw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_bool(&g_host, 5U, true, false, 200U, on_cdone, &cw));
    pump_cov();
    TEST_ASSERT_TRUE(vb);

    memset(&pg, 0, sizeof(pg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&g_host, 999U, 200U, on_pg, &pg));
    pump_cov();
    TEST_ASSERT_TRUE(pg.done);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, pg.st);

    /* Read cmd entry as param -> server rejects via NACK(SchemaUnknown) */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&g_node, 20U, "cmd", dummy_cmd, NULL, ODX_ACCESS_RW));
    memset(&pg, 0, sizeof(pg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&g_host, 20U, 200U, on_pg, &pg));
    pump_cov();
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, pg.st);

    /* Timeout of pending schema while pipe.pending_req is STILL active (schema_to 30 < req_to 500) */
    odx_link_t noclk;
    odx_pipe_io_t nio = {g_bus.pipe_io_b.send_bytes, NULL, NULL};
    odx_link_cfg_t nc2 = {NULL,    NULL,
                          &nio,    &g_bus.ctx_b,
                          NULL,    0U,
                          g_h_trx, sizeof(g_h_trx),
                          g_h_ttx, sizeof(g_h_ttx),
                          NULL,    0U,
                          NULL,    0U,
                          NULL,    NULL,
                          2U,      0x33330009U,
                          1U,      0U,
                          0U,      0U,
                          0U,      0U,
                          0U,      500U,
                          500U,    0U,
                          0U,      NULL,
                          NULL,    ODX_CRC32C,
                          false,   0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&noclk, &nc2));
    memset(&pg, 0, sizeof(pg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&noclk, 6U, 30U, on_pg, &pg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&noclk, 1000U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_link_poll(&noclk, 1040U));
    TEST_ASSERT_TRUE(pg.done);
    (void)odx_mock_pipe_pop(&g_bus.pipe_b_to_a, g_h_trx, sizeof(g_h_trx));

    /* Test stream_bind / stream_bind_rx / stream / stream_last for all remaining types + cache full */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_bool(&g_node, 30U, "sb", &vb, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_u32(&g_node, 31U, "su", &vu32, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_i64(&g_node, 32U, "si64", &vi64, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_u64(&g_node, 33U, "su64", &vu64, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_f64(&g_node, 34U, "sf64", &vf64, 0U));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_bool(&g_host, 30U, "rb", &rxb));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_u32(&g_host, 31U, "ru", &rxu32));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_i32(&g_host, 35U, "ri", &rxi32));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_i64(&g_host, 32U, "ri64", &rxi64));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_u64(&g_host, 33U, "ru64", &rxu64));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_f64(&g_host, 34U, "rf64", &rxf64));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bool(&g_node, 30U, true, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_f64(&g_node, 34U, -3.5, 2U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_i32(&g_node, 35U, -77, 3U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_f32(&g_node, 36U, 9.5F, 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_flush(&g_node));
    pump_cov();
    bool got_b = false;
    double got_f64 = 0.0;
    int32_t got_i32 = 0;
    float got_f32 = 0.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_last_bool(&g_host, 30U, &got_b, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_last_f64(&g_host, 34U, &got_f64, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_last_i32(&g_host, 35U, &got_i32, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_last_f32(&g_host, 36U, &got_f32, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_stream_last_i32(&g_host, 30U, &got_i32, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_stream_last_i64(&g_host, 30U, &rxi64, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_stream_last_u64(&g_host, 30U, &rxu64, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_stream_last_f32(&g_host, 30U, &got_f32, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_stream_last_f64(&g_host, 30U, &got_f64, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_last_u64(&g_host, 30U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_last_i64(&g_host, 30U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_last_f64(&g_host, 30U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_last_f32(&g_host, 30U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_last_bool(&g_host, 30U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_last_u32(&g_host, 30U, NULL, NULL));
    /* Stream ID 37 overflows host 4-slot rx_cache */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_u32(&g_node, 37U, 1U, 5U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_flush(&g_node));
    pump_cov();

    /* Failing send_dgram during periodic poll and stream_flush */
    odx_dgram_io_t fail_uio = {fail_send_dgram, g_bus.dgram_io_a.get_tick_ms, NULL};
    g_node.dgram_tx.cfg.io = &fail_uio;
    vf32 = 2.0F;
    odx_link_stream_bind_f32(&g_node, 38U, "failp", &vf32, 10U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_link_poll(&g_node, g_bus.now_ms + 20U));
}

void test_guards_malformed_cbor_and_dgram_packets(void) {
    float kp = 1.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_f32(&g_node, 1U, "kp", &kp, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&g_node, 20U, "cmd", dummy_cmd, NULL, ODX_ACCESS_RW_SBO));

    /* Malformed CMD_EXEC(0xFF00), (0xFF01), user cmd */
    uint8_t cbuf[64];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
    odx_cbor_enc_uint(&enc, 5U); /* not a map */
    send_node_pipe(ODX_MSG_CMD_EXEC, 1U, ODX_LINK_SYS_HELLO, cbuf, (uint16_t)odx_cbor_enc_size(&enc));
    send_node_pipe(ODX_MSG_CMD_EXEC, 2U, ODX_LINK_SYS_PARAM_WRITE, cbuf, (uint16_t)odx_cbor_enc_size(&enc));
    send_node_pipe(ODX_MSG_CMD_EXEC, 3U, 20U, cbuf, (uint16_t)odx_cbor_enc_size(&enc));

    /* Extra keys skipped + missing required keys */
    odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "extra");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "other");
    odx_cbor_enc_bool(&enc, true);
    send_node_pipe(ODX_MSG_CMD_EXEC, 4U, ODX_LINK_SYS_HELLO, cbuf, (uint16_t)odx_cbor_enc_size(&enc));
    send_node_pipe(ODX_MSG_CMD_EXEC, 5U, ODX_LINK_SYS_PARAM_WRITE, cbuf, (uint16_t)odx_cbor_enc_size(&enc));

    /* 0xFF01 with unknown param id and F64 overflow (> FLT_MAX) for F32 param */
    odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&enc, 3U);
    odx_cbor_enc_cstr(&enc, "extra");
    odx_cbor_enc_uint(&enc, 9U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 999U);
    odx_cbor_enc_cstr(&enc, "val");
    odx_cbor_enc_uint(&enc, 1U);
    send_node_pipe(ODX_MSG_CMD_EXEC, 6U, ODX_LINK_SYS_PARAM_WRITE, cbuf, (uint16_t)odx_cbor_enc_size(&enc));

    odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "val");
    odx_cbor_enc_f64(&enc, DBL_MAX);
    send_node_pipe(ODX_MSG_CMD_EXEC, 7U, ODX_LINK_SYS_PARAM_WRITE, cbuf, (uint16_t)odx_cbor_enc_size(&enc));

    /* 0xFF01 non-int "id" / non-text key */
    odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&enc, 1U);
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_uint(&enc, 2U);
    send_node_pipe(ODX_MSG_CMD_EXEC, 8U, ODX_LINK_SYS_PARAM_WRITE, cbuf, (uint16_t)odx_cbor_enc_size(&enc));
    send_node_pipe(ODX_MSG_CMD_EXEC, 9U, ODX_LINK_SYS_HELLO, cbuf, (uint16_t)odx_cbor_enc_size(&enc));
    send_node_pipe(ODX_MSG_CMD_EXEC, 10U, 20U, cbuf, (uint16_t)odx_cbor_enc_size(&enc));

    /* User command with extra key & negative arg rejected */
    odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "foo");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "arg");
    odx_cbor_enc_int(&enc, -1);
    send_node_pipe(ODX_MSG_CMD_PREPARE, 11U, 20U, cbuf, (uint16_t)odx_cbor_enc_size(&enc));

    /* Bad browse small buffer */
    uint8_t tiny[10];
    uint16_t tlen = sizeof(tiny);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL,
                            g_node.pipe_cbs.on_schema_read(&g_node, ODX_LINK_SYS_BROWSE_MASK, tiny, &tlen));
    tlen = sizeof(cbuf);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, g_node.pipe_cbs.on_schema_read(&g_node, 0x7FFFU, cbuf, &tlen));

    /* Host schema_resp edge cases + crafted NACK */
    guard_hl_w_t hl;
    memset(&hl, 0, sizeof(hl));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_hello_req_async(&g_host, 500U, on_hl, &hl));
    odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
    odx_cbor_enc_uint(&enc, 1U);
    send_host_pipe(ODX_MSG_SCHEMA_RESP, g_host.pending_schema_req_id, ODX_LINK_SYS_HELLO, cbuf,
                   (uint16_t)odx_cbor_enc_size(&enc));
    TEST_ASSERT_TRUE(hl.done);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, hl.st);

    guard_br_w_t br;
    memset(&br, 0, sizeof(br));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&g_host, 0U, 500U, on_bi, on_bd, &br));
    uint8_t nack_pl[8];
    odx_le_write_u16(&nack_pl[0], ODX_NACK_REJECTED);
    odx_le_write_u16(&nack_pl[2], 0U);
    odx_le_write_i32(&nack_pl[4], 42); /* positive raw_st -> ODX_ERR_INVALID_ARG */
    send_host_pipe(ODX_MSG_NACK, g_host.pending_schema_req_id, ODX_LINK_SYS_BROWSE_MASK, nack_pl, 8U);
    TEST_ASSERT_TRUE(br.done);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, br.st);

    /* Malformed DGRAM stream & log packets */
    uint8_t ubad[ODX_DEFAULT_MAX_PAYLOAD];
    odx_le_write_u16(&ubad[0], 10U);
    odx_le_write_u16(&ubad[2], 1U);
    odx_le_write_u32(&ubad[4], 0U);
    odx_le_write_u32(&ubad[8], 1U);
    memset(&ubad[12], 0, 10U);
    send_host_dgram_raw(1U, ODX_LINK_SCHEMA_STREAM, ubad, 22U); /* rec_sz != 12 */
    odx_le_write_u16(&ubad[0], 1U);
    send_host_dgram_raw(2U, ODX_LINK_SCHEMA_LOG, ubad, 13U); /* log < 2 bytes */
    ubad[12] = 99U;
    ubad[13] = 0U; /* invalid log lvl */
    odx_le_write_u16(&ubad[0], 2U);
    send_host_dgram_raw(3U, ODX_LINK_SCHEMA_LOG, ubad, 14U);
    ubad[12] = ODX_LOG_INFO;
    ubad[13] = 5U; /* truncated text */
    send_host_dgram_raw(4U, ODX_LINK_SCHEMA_LOG, ubad, 14U);
    send_host_dgram_raw(5U, 1234U, ubad, 14U); /* unknown non-link schema */
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_guards_inline_helpers_rw_and_nack_timeout);
    RUN_TEST(test_guards_malformed_cbor_and_dgram_packets);
    return UNITY_END();
}
