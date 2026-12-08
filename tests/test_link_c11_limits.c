/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "mock_io.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/ordatrix.h"

void setUp(void) {}

void tearDown(void) {}

static uint32_t g_now5;

static uint32_t tick5(void *c) {
    (void)c;
    return g_now5;
}

static int32_t dgram5(void *c, const uint8_t *f, uint16_t l) {
    (void)c;
    (void)f;
    return (int32_t)l;
}

static int32_t pipe5(void *c, const uint8_t *d, uint16_t l) {
    (void)c;
    (void)d;
    return (int32_t)l;
}

static odx_status_t ok_cmd5(void *c, int64_t a) {
    (void)c;
    (void)a;
    return ODX_OK;
}

static void hdr5(odx_hdr_t *h, uint8_t mt, uint32_t req, uint16_t sc, uint16_t len) {
    memset(h, 0, sizeof(*h));
    h->magic = ODX_FRAME_MAGIC;
    h->proto_ver = ODX_PROTO_VERSION;
    h->msg_type = mt;
    h->flags = (mt == ODX_MSG_TELEMETRY_BATCH) ? 0U : ODX_FLAG_IS_RESPONSE;
    h->node_id = 2U;
    h->boot_id = 0x10U;
    h->seq_or_req_id = req;
    h->schema_or_cmd = sc;
    h->payload_len = len;
}

static void test_limits_null_and_arg_guards(void) {
    static uint8_t utx[ODX_DEFAULT_FRAME_SIZE], trx[4096], ttx[4096];
    static odx_link_entry_t ent[4];
    static odx_link_rx_sample_t rxc[2];
    g_now5 = 10U;
    odx_dgram_io_t uio = {dgram5, tick5, NULL};
    odx_pipe_io_t tio_notick = {pipe5, NULL, NULL};

    /* odx_link_init: cfg == NULL, want_pipe partial variants, entry_count overwrite & full */
    odx_link_t l;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_init(&l, NULL));
    odx_link_cfg_t c = {&uio, NULL, NULL, NULL, utx, sizeof(utx), trx,  0U,         NULL,  0U, ent,  1U,
                        rxc,  0U,   NULL, NULL, 1U,  0x101U,      2U,   0U,         0U,    0U, 500U, 0U,
                        0U,   200U, 500U, 0U,   0U,  NULL,        NULL, ODX_CRC32C, false, 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_init(&l, &c)); /* pipe_io NULL, pipe_rx_buf != NULL */
    c.pipe_rx_buf = NULL;
    c.pipe_tx_buf = ttx;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_init(&l, &c)); /* pipe_io NULL, pipe_tx_buf != NULL */
    c.pipe_tx_buf = NULL;
    c.pipe_io = &tio_notick;
    c.pipe_rx_buf = trx;
    c.pipe_rx_buf_cap = sizeof(trx);
    c.pipe_tx_buf = ttx;
    c.pipe_tx_buf_cap = sizeof(ttx);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&l, &c));

    /* Start param_get BEFORE first poll while pipe get_tick_ms == NULL -> hits first_poll clock
     * seed */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&l, 1U, 50U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&l, 20U));
    l.session.pending_req.active = false;
    odx_link_cancel_pending_schema(&l, ODX_ERR_TIMEOUT);

    /* Start CMD_EXEC so pipe.pending_req.msg_type != ODX_MSG_SCHEMA_REQ -> hello_req sees msg_type
     * branch */
    uint32_t creq = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec(&l.session, 1U, NULL, 0U, 100U, NULL, NULL, &creq));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_hello_req_async(&l, 50U, NULL, NULL));
    odx_link_cancel_pending_schema(&l, ODX_ERR_TIMEOUT);
    odx_session_cancel_txn(&l.session);
    l.session.pending_req.active = false;

    /* param_bind_val, stream_bind_val, cmd_bind guards */
    int32_t v = 0;
    odx_link_val_t nanv;
    nanv.type = ODX_VAL_F32;
    nanv.v.f32 = NAN;
    odx_link_val_t okv;
    okv.type = ODX_VAL_F32;
    okv.v.f32 = 1.0f;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_param_bind_val(NULL, 1U, "a", ODX_VAL_I32, &v, false, NULL, NULL, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_param_bind_val(&l, 0U, "a", ODX_VAL_I32, &v, false, NULL, NULL, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_bind_val(&l, 0x8000U, "a", ODX_VAL_I32, &v, false, NULL,
                                                                         NULL, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_param_bind_val(&l, 1U, "a", ODX_VAL_NONE, &v, false, NULL, NULL, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_param_bind_val(&l, 1U, "a", ODX_VAL_BOOL, &v, true, &okv, &okv, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_param_bind_val(&l, 1U, "a", ODX_VAL_I32, &v, true, NULL, &okv, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_param_bind_val(&l, 1U, "a", ODX_VAL_I32, &v, true, &okv, NULL, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_param_bind_val(&l, 1U, "a", ODX_VAL_F32, &v, true, &nanv, &okv, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_param_bind_val(&l, 1U, "a", ODX_VAL_F32, &v, true, &okv, &nanv, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i32(&l, 1U, "p1", &v, ODX_ACCESS_RW)); /* fills entries_cap=1 */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_link_param_reg_i32(&l, 1U, "p1b", &v, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_link_param_reg_i32(&l, 2U, "p2", &v, ODX_ACCESS_RW));
    c.entries_cap = 4U;
    c.rx_cache_cap = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&l, &c));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i32(&l, 1U, "p1", &v, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_reg_i32(&l, 1U, "p1b", &v, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_bind_val(NULL, 1U, "s", ODX_VAL_I32, NULL, 0U, false));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_bind_val(&l, 0U, "s", ODX_VAL_I32, NULL, 0U, false));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_stream_bind_val(&l, 0x8000U, "s", ODX_VAL_I32, NULL, 0U, false));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_bind_val(&l, 2U, "s", ODX_VAL_NONE, NULL, 0U, false));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_stream_bind_val(&l, 1U, "s", ODX_VAL_I32, NULL, 0U, false)); /* pub id clash */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_cmd_bind(NULL, 2U, "c", ok_cmd5, NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_cmd_bind(&l, 0U, "c", ok_cmd5, NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_cmd_bind(&l, 0x8000U, "c", ok_cmd5, NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_cmd_bind(&l, 2U, "c", NULL, NULL, 0U));
    TEST_ASSERT_NOT_NULL(odx_link_find_entry(&l, 1U, 0U));
}

static void test_limits_client_ops_stream_val_edges(void) {
    static uint8_t utx[ODX_DEFAULT_FRAME_SIZE], trx[4096], ttx[4096];
    static odx_link_entry_t ent[4];
    static odx_link_rx_sample_t rxc[2];
    odx_dgram_io_t uio = {dgram5, tick5, NULL};
    odx_pipe_io_t tio = {pipe5, tick5, NULL};
    odx_link_t l, dgram_only;
    odx_link_cfg_t c = {&uio, NULL, &tio, NULL, utx, sizeof(utx), trx,  sizeof(trx), ttx,   sizeof(ttx), ent,  4U,
                        rxc,  2U,   NULL, NULL, 1U,  0x202U,      2U,   0U,          0U,    0U,          500U, 0U,
                        0U,   200U, 500U, 0U,   0U,  NULL,        NULL, ODX_CRC32C,  false, 0U};
    odx_link_cfg_t cu = {&uio, NULL, NULL, NULL, utx, sizeof(utx), NULL, 0U,         NULL,  0U, ent,  4U,
                         rxc,  2U,   NULL, NULL, 1U,  0x203U,      2U,   0U,         0U,    0U, 500U, 0U,
                         0U,   0U,   0U,   0U,   0U,  NULL,        NULL, ODX_CRC32C, false, 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&l, &c));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&dgram_only, &cu));
    int32_t p1 = 1;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i32(&l, 1U, "p1", &p1, ODX_ACCESS_RW));

    /* client guards */
    odx_link_val_t iv;
    iv.type = ODX_VAL_I32;
    iv.v.i32 = 3;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_set_val(NULL, 1U, &iv, false, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_set_val(&dgram_only, 1U, &iv, false, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_set_val(&l, 1U, NULL, false, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_set_val(&l, 0U, &iv, false, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_set_val(&l, 0x8000U, &iv, false, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_get_async(&l, 0U, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_get_async(&l, 0x8000U, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_cmd_send(&l, 0U, 0, false, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_cmd_send(&l, 0x8000U, 0, false, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_send_hello_ep(NULL, 1U, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_send_hello_ep(&dgram_only, 1U, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_browse_async(&l, 0x8000U, 0U, NULL, NULL, NULL));

    /* NULL / empty / mismatched schema_resp & on_response guards */
    uint8_t cb[32];
    odx_hdr_t h;
    odx_cbor_enc_t enc;
    l.pipe_cbs.on_schema_resp(NULL, NULL, NULL, 0U);
    l.pipe_cbs.on_schema_resp(&l, NULL, NULL, 0U);
    l.pipe_cbs.on_response(NULL, NULL, NULL, 0U);
    l.pipe_cbs.on_response(&l, NULL, NULL, 0U);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&l, 1U, 50U, NULL, NULL));
    l.session.pending_req.active = false;
    hdr5(&h, ODX_MSG_ACK, l.pending_schema_req_id ^ 1U, 1U, 0U);
    l.pipe_cbs.on_response(&l, &h, NULL, 0U); /* wrong req_id */
    hdr5(&h, ODX_MSG_ACK, l.pending_schema_req_id, 1U, 0U);
    l.pipe_cbs.on_response(&l, &h, NULL, 0U); /* wrong msg_type cancels pending_schema */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&l, 1U, 50U, NULL, NULL));
    l.session.pending_req.active = false;
    hdr5(&h, ODX_MSG_SCHEMA_RESP, l.pending_schema_req_id, 1U, 0U);
    l.pipe_cbs.on_schema_resp(&l, &h, cb, 0U); /* len == 0 PARAM_GET */

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&l, 1U, 50U, NULL, NULL));
    l.session.pending_req.active = false;
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 1U);
    hdr5(&h, ODX_MSG_SCHEMA_RESP, l.pending_schema_req_id, 1U, (uint16_t)odx_cbor_enc_size(&enc));
    l.pipe_cbs.on_schema_resp(&l, &h, cb, h.payload_len); /* !seen_val */

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_hello_req_async(&l, 50U, NULL, NULL));
    l.session.pending_req.active = false;
    hdr5(&h, ODX_MSG_SCHEMA_RESP, l.pending_schema_req_id, ODX_LINK_SYS_HELLO, 0U);
    l.pipe_cbs.on_schema_resp(&l, &h, NULL, 0U); /* payload NULL HELLO */

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&l, 0U, 50U, NULL, NULL, NULL));
    l.session.pending_req.active = false;
    hdr5(&h, ODX_MSG_SCHEMA_RESP, l.pending_schema_req_id, ODX_LINK_SYS_BROWSE_MASK, 0U);
    l.pipe_cbs.on_schema_resp(&l, &h, NULL, 0U); /* payload NULL BROWSE */

    /* ops + proto empty payload / unknown param / truncated browse min / NULL schema_read */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, l.pipe_cbs.on_cmd_exec(&l, ODX_LINK_SYS_PARAM_WRITE, NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, l.pipe_cbs.on_cmd_exec(&l, ODX_LINK_SYS_HELLO, NULL, 0U));
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 1U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_MISSING, l.pipe_cbs.on_cmd_exec(&l, ODX_LINK_SYS_PARAM_WRITE, cb,
                                                                         (uint16_t)odx_cbor_enc_size(&enc)));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, l.pipe_cbs.on_schema_read(NULL, 1U, cb, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, l.pipe_cbs.on_schema_read(&l, 1U, NULL, &h.payload_len));

    /* stream guards, INT32_MIN underflow, overlong log, NAN f64 stream */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_val(NULL, 1U, &iv, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_val(&l, 0U, &iv, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_val(&l, 0x8000U, &iv, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_log(NULL, ODX_LOG_INFO, "a"));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_last_val(NULL, 1U, &iv, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_last_val(&l, 1U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_last_val(&l, 0U, &iv, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_last_val(&l, 0x8000U, &iv, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_link_stream_f64(&l, 1U, NAN, 1U));
    l.dgram_cbs.on_telemetry(NULL, &h, NULL, 0U);
    l.dgram_cbs.on_telemetry(&l, NULL, NULL, 0U);
    hdr5(&h, ODX_MSG_TELEMETRY_BATCH, 1U, ODX_LINK_SCHEMA_STREAM, 4U);
    l.dgram_cbs.on_telemetry(&l, &h, cb, 4U); /* bad rec_sz */
    uint8_t srec[12];
    memset(srec, 0, sizeof(srec));
    srec[2] = ODX_VAL_I32; /* id==0 */
    hdr5(&h, ODX_MSG_TELEMETRY_BATCH, 1U, ODX_LINK_SCHEMA_STREAM, 12U);
    l.dgram_cbs.on_telemetry(&l, &h, srec, 12U);
    odx_le_write_u16(&srec[0], 1U);
    odx_le_write_i64(&srec[4], (int64_t)INT32_MIN - 1LL);
    l.dgram_cbs.on_telemetry(&l, &h, srec, 12U); /* INT32_MIN - 1 */
    hdr5(&h, ODX_MSG_TELEMETRY_BATCH, 1U, ODX_LINK_SCHEMA_LOG, 2U + ODX_LINK_LOG_MAX_TEXT + 1U);
    l.dgram_cbs.on_telemetry(&l, &h, utx, 2U + ODX_LINK_LOG_MAX_TEXT + 1U);
    odx_link_val_t vsrc;
    vsrc.type = ODX_VAL_I32;
    vsrc.v.i32 = 1;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_val_convert(NULL, ODX_VAL_I32, &iv));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_val_convert(&vsrc, ODX_VAL_I32, NULL));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_limits_null_and_arg_guards);
    RUN_TEST(test_limits_client_ops_stream_val_edges);
    return UNITY_END();
}
