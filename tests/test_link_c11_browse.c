/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include <stdint.h>
#include <string.h>
#include "mock_io.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/ordatrix.h"

typedef struct {
    bool done;
    odx_cmd_result_t res;
} c2_cmd_t;

typedef struct {
    bool done;
    odx_status_t st;
} c2_hl_t;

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

static uint32_t g_log_cnt;

static void on_log2(void *c, odx_log_level_t l, uint32_t t, const char *s) {
    (void)c;
    (void)l;
    (void)t;
    (void)s;
    g_log_cnt++;
}

static void on_cd(void *c, const odx_cmd_result_t *r) {
    ((c2_cmd_t *)c)->done = true;
    ((c2_cmd_t *)c)->res = *r;
}

static void on_hl(void *c, odx_status_t s, const odx_link_hello_info_t *i) {
    (void)i;
    ((c2_hl_t *)c)->done = true;
    ((c2_hl_t *)c)->st = s;
}

static odx_status_t ok_cmd(void *c, int64_t a) {
    (void)c;
    (void)a;
    return ODX_OK;
}

static void feed_node(uint8_t msg, uint32_t rid, uint16_t cmd, const uint8_t *pl, uint16_t len) {
    uint8_t f[ODX_DEFAULT_FRAME_SIZE];
    uint16_t fl = 0U;
    odx_hdr_t h = {ODX_FRAME_MAGIC, ODX_PROTO_VERSION, msg, 2U, 0U, 0x22220002U, rid, 10U, cmd, len};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, pl, f, sizeof(f), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_node, f, fl));
}

static void feed_host_dgram_rec(uint32_t seq, uint16_t sid, uint16_t rec_id, uint8_t vtype, const uint8_t *raw8) {
    uint8_t pl[24], f[ODX_DEFAULT_FRAME_SIZE];
    uint16_t fl = 0U;
    odx_le_write_u16(&pl[0], 12U);
    odx_le_write_u16(&pl[2], 1U);
    odx_le_write_u32(&pl[4], 0U);
    odx_le_write_u32(&pl[8], 1U);
    odx_le_write_u16(&pl[12], rec_id);
    pl[14] = vtype;
    pl[15] = 0U;
    memcpy(&pl[16], raw8, 8U);
    odx_hdr_t h = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_TELEMETRY_BATCH, 1U, 0U, 0x11110001U, seq, 10U, sid, 24U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &h, pl, f, sizeof(f), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_dgram(&g_host, f, fl, 10U));
}

static const odx_link_callbacks_t k_cbs = {NULL, NULL, NULL, on_log2, NULL, NULL, NULL};

void setUp(void) {
    odx_mock_bus_init(&g_bus, false);
    g_log_cnt = 0U;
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
                         &k_cbs,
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
                         &k_cbs,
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

void test_browse_macro_helpers_and_null_cb_paths(void) {
    bool vb = false;
    int32_t vi32 = 0;
    uint32_t vu32 = 0U;
    int64_t vi64 = 0;
    uint64_t vu64 = 0ULL;
    float vf32 = 0.0F;
    double vf64 = 0.0;

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_f32(&g_node, 1U, NULL, &vf32, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_i32(&g_node, 2U, "s2", &vi32, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_i32(&g_node, 2U, "r2", &vi32));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_bind_rx_i32(&g_node, 2U, "dup", &vi32));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_stream_bind_i32(&g_node, 3U, "way_too_long_stream_name_for_odx_link", &vi32, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_cmd_bind(&g_node, 4U, "way_too_long_cmd_name_for_odx_link_x",
                                                                   ok_cmd, NULL, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_reg_f32(&g_node, 1U, "dup", NULL, 0U));

    /* Fill remaining slots to test ODX_ERR_BUFFER_TOO_SMALL on stream_bind & cmd_bind */
    for (uint16_t i = 3U; i < 32U; ++i) {
        if (odx_link_param_reg_u32(&g_node, (uint16_t)(50U + i), "fill", NULL, 0U) != ODX_OK) { break; }
    }
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_link_stream_bind_u32(&g_node, 90U, "o", &vu32, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_link_cmd_bind(&g_node, 91U, "c", ok_cmd, NULL, 0U));

    /* Hit every macro inline instantiation + rx_bind type mismatch over DGRAM */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_u32(&g_host, 1U, "u", &vu32));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_bool(&g_host, 2U, "b", &vb));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_i64(&g_host, 3U, "i64", &vi64));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_u64(&g_host, 4U, "u64", &vu64));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_f64(&g_host, 5U, "f64", &vf64));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_f32(&g_host, 6U, "f32", &vf32));

    uint8_t raw8[8] = {1U, 0, 0, 0, 0, 0, 0, 0};
    feed_host_dgram_rec(1U, ODX_LINK_SCHEMA_STREAM, 1U, ODX_VAL_I32, raw8); /* rx_bind type mismatch! */
    feed_host_dgram_rec(2U, ODX_LINK_SCHEMA_STREAM, 3U, ODX_VAL_I64, raw8); /* ok -> rx_bind & cache */
    feed_host_dgram_rec(3U, ODX_LINK_SCHEMA_STREAM, 4U, ODX_VAL_U64, raw8);
    feed_host_dgram_rec(4U, ODX_LINK_SCHEMA_STREAM, 2U, ODX_VAL_BOOL, raw8);
    uint8_t nan32[8] = {0, 0, 0xC0U, 0x7FU, 0, 0, 0, 0};
    uint8_t nan64[8] = {0, 0, 0, 0, 0, 0, 0xF8U, 0x7FU};
    feed_host_dgram_rec(5U, ODX_LINK_SCHEMA_STREAM, 6U, ODX_VAL_F32, nan32); /* non-finite f32 */
    feed_host_dgram_rec(6U, ODX_LINK_SCHEMA_STREAM, 5U, ODX_VAL_F64, nan64); /* non-finite f64 */
    feed_host_dgram_rec(7U, ODX_LINK_SCHEMA_STREAM, 9U, 99U, raw8);          /* invalid val_type */

    /* Log with empty text (=OK) vs inner NUL (=dropped) */
    uint8_t ulog[16], uf[ODX_DEFAULT_FRAME_SIZE];
    uint16_t ufl = 0U;
    odx_le_write_u16(&ulog[0], 2U);
    odx_le_write_u16(&ulog[2], 1U);
    odx_le_write_u32(&ulog[4], 0U);
    odx_le_write_u32(&ulog[8], 1U);
    ulog[12] = ODX_LOG_INFO;
    ulog[13] = 0U;
    odx_hdr_t lh = {ODX_FRAME_MAGIC,
                    ODX_PROTO_VERSION,
                    ODX_MSG_TELEMETRY_BATCH,
                    1U,
                    0U,
                    0x11110001U,
                    8U,
                    10U,
                    ODX_LINK_SCHEMA_LOG,
                    14U};
    odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &lh, ulog, uf, sizeof(uf), &ufl, NULL);
    odx_link_feed_dgram(&g_host, uf, ufl, 10U);
    TEST_ASSERT_EQUAL_UINT32(1U, g_log_cnt);

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_stream_last_u32(&g_host, 4U, &vu32, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_stream_last_i32(&g_host, 3U, &vi32, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, odx_link_stream_last_bool(&g_host, 99U, &vb, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, odx_link_stream_last_i32(&g_host, 99U, &vi32, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, odx_link_stream_last_i64(&g_host, 99U, &vi64, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, odx_link_stream_last_u64(&g_host, 99U, &vu64, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, odx_link_stream_last_f32(&g_host, 99U, &vf32, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, odx_link_stream_last_f64(&g_host, 99U, &vf64, NULL));

    c2_cmd_t cw;
    memset(&cw, 0, sizeof(cw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_f32(&g_host, 1U, 1.0F, false, 100U, on_cd, &cw));

    /* Callback NULL context guards */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, g_node.pipe_cbs.on_schema_read(NULL, 1U, g_n_trx, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, g_node.pipe_cbs.on_cmd_exec(NULL, 1U, NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, g_node.pipe_cbs.on_cmd_prepare(NULL, 1U, NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, g_node.pipe_cbs.on_cmd_commit(NULL, 1U));
    g_node.pipe_cbs.on_cmd_cancel(NULL, 1U);
    g_node.pipe_cbs.on_peer_reboot(NULL, 1U, 1U, 2U);
    g_node.pipe_cbs.on_comm_error(NULL, ODX_OK, NULL);
    g_node.pipe_cbs.on_schema_resp(NULL, NULL, NULL, 0U);
    g_node.pipe_cbs.on_response(NULL, NULL, NULL, 0U);
}

void test_browse_ops_and_client_cbor_corner_cases(void) {
    float kp = 1.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_f32(&g_node, 1U, "kp", &kp, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&g_node, 20U, "c", ok_cmd, NULL, ODX_ACCESS_RW_SBO));

    /* Unsupported cmd IDs & empty/dup/trailing CBOR on node ops */
    feed_node(ODX_MSG_CMD_EXEC, 1U, 0x9999U, NULL, 0U);
    feed_node(ODX_MSG_CMD_PREPARE, 2U, 0x9999U, NULL, 0U);
    feed_node(ODX_MSG_CMD_COMMIT, 3U, 0x9999U, NULL, 0U);
    feed_node(ODX_MSG_CMD_COMMIT, 4U, ODX_LINK_SYS_PARAM_WRITE, NULL, 0U);
    feed_node(ODX_MSG_CMD_COMMIT, 5U, 20U, NULL, 0U);
    feed_node(ODX_MSG_CMD_CANCEL, 6U, 0x9999U, NULL, 0U);
    feed_node(ODX_MSG_CMD_EXEC, 7U, ODX_LINK_SYS_HELLO, NULL, 0U);
    feed_node(ODX_MSG_CMD_EXEC, 8U, ODX_LINK_SYS_PARAM_WRITE, NULL, 0U);

    uint8_t cbuf[128];
    odx_cbor_enc_t enc;
    /* Duplicate keys & u16 overflow (70000) & trailing byte & missing arg */
    odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 1U);
    feed_node(ODX_MSG_CMD_EXEC, 9U, ODX_LINK_SYS_PARAM_WRITE, cbuf, (uint16_t)odx_cbor_enc_size(&enc));

    odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "val");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "val");
    odx_cbor_enc_uint(&enc, 2U);
    feed_node(ODX_MSG_CMD_EXEC, 10U, ODX_LINK_SYS_PARAM_WRITE, cbuf, (uint16_t)odx_cbor_enc_size(&enc));

    odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 70000ULL);
    odx_cbor_enc_cstr(&enc, "val");
    odx_cbor_enc_uint(&enc, 1U);
    feed_node(ODX_MSG_CMD_EXEC, 11U, ODX_LINK_SYS_PARAM_WRITE, cbuf, (uint16_t)odx_cbor_enc_size(&enc));

    odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "val");
    odx_cbor_enc_f32(&enc, 2.0F);
    size_t sz = odx_cbor_enc_size(&enc);
    cbuf[sz] = 0x00U;
    feed_node(ODX_MSG_CMD_EXEC, 12U, ODX_LINK_SYS_PARAM_WRITE, cbuf, (uint16_t)(sz + 1U));

    odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "dgram_ep");
    odx_cbor_enc_uint(&enc, 10U);
    odx_cbor_enc_cstr(&enc, "dgram_ep");
    odx_cbor_enc_uint(&enc, 10U);
    feed_node(ODX_MSG_CMD_EXEC, 13U, ODX_LINK_SYS_HELLO, cbuf, (uint16_t)odx_cbor_enc_size(&enc));

    odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "dgram_ep");
    odx_cbor_enc_uint(&enc, 10U);
    sz = odx_cbor_enc_size(&enc);
    cbuf[sz] = 0x00U;
    feed_node(ODX_MSG_CMD_EXEC, 14U, ODX_LINK_SYS_HELLO, cbuf, (uint16_t)(sz + 1U));

    odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "arg");
    odx_cbor_enc_int(&enc, 1);
    odx_cbor_enc_cstr(&enc, "arg");
    odx_cbor_enc_int(&enc, 2);
    feed_node(ODX_MSG_CMD_PREPARE, 15U, 20U, cbuf, (uint16_t)odx_cbor_enc_size(&enc));

    odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "other");
    odx_cbor_enc_uint(&enc, 1U);
    feed_node(ODX_MSG_CMD_PREPARE, 16U, 20U, cbuf, (uint16_t)odx_cbor_enc_size(&enc));

    odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "arg");
    odx_cbor_enc_int(&enc, 1);
    sz = odx_cbor_enc_size(&enc);
    cbuf[sz] = 0x00U;
    feed_node(ODX_MSG_CMD_PREPARE, 17U, 20U, cbuf, (uint16_t)(sz + 1U));

    /* Unrelated on_comm_error(TIMEOUT, NULL) does not abort schema; poll timeout does */
    c2_hl_t hl;
    memset(&hl, 0, sizeof(hl));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_hello_req_async(&g_host, 500U, on_hl, &hl));
    g_host.pipe_cbs.on_comm_error(&g_host, ODX_ERR_TIMEOUT, NULL);
    TEST_ASSERT_FALSE(hl.done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&g_host, g_bus.now_ms));
    g_bus.now_ms += 600U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_link_poll(&g_host, g_bus.now_ms));
    TEST_ASSERT_TRUE(hl.done);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, hl.st);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_browse_macro_helpers_and_null_cb_paths);
    RUN_TEST(test_browse_ops_and_client_cbor_corner_cases);
    return UNITY_END();
}
