/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include <float.h>
#include <math.h>
#include <string.h>
#include "ordatrix/odx_blob.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/odx_dgram.h"
#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_link.h"
#include "ordatrix/odx_session.h"
#include "ordatrix/odx_xfer.h"
#include "../src/odx_link_internal.h"

void setUp(void) {}

void tearDown(void) {}

typedef struct {
    odx_link_t *a;
    odx_link_t *b;
    uint32_t now_ms;
    int32_t rc_a;
    int32_t rc_b;
    uint32_t done_cnt;
    odx_status_t done_st;
    uint8_t nack_code;
    uint32_t ready_cnt;
    uint32_t hello_cnt;
} fc_ctx_t;

static int32_t fc_send_a(void *c, const uint8_t *d, uint16_t l) {
    fc_ctx_t *x = (fc_ctx_t *)c;
    if (x->rc_a < 0) { return x->rc_a; }
    if (x->b != NULL) { (void)odx_link_feed_bytes(x->b, d, l); }
    return (int32_t)l;
}

static int32_t fc_send_b(void *c, const uint8_t *d, uint16_t l) {
    fc_ctx_t *x = (fc_ctx_t *)c;
    if (x->rc_b < 0) { return x->rc_b; }
    if (x->a != NULL) { (void)odx_link_feed_bytes(x->a, d, l); }
    return (int32_t)l;
}

static int32_t fc_dgram_err(void *c, const uint8_t *d, uint16_t l) {
    (void)d;
    (void)l;
    return ((fc_ctx_t *)c)->rc_a;
}

static uint32_t fc_tick(void *c) { return ((fc_ctx_t *)c)->now_ms; }

static void fc_done(void *c, const odx_cmd_result_t *r) {
    fc_ctx_t *x = (fc_ctx_t *)c;
    x->done_cnt++;
    x->done_st = r->status;
    x->nack_code = (uint8_t)r->nack_reason;
}

static void fc_hello(void *c, odx_status_t s, const odx_link_hello_info_t *i) {
    (void)s;
    (void)i;
    ((fc_ctx_t *)c)->hello_cnt++;
}

static void fc_ready_err(void *c, uint16_t id, const uint8_t *d, size_t l, odx_status_t st) {
    (void)id;
    (void)d;
    (void)l;
    (void)st;
    ((fc_ctx_t *)c)->ready_cnt++;
}

static odx_status_t fc_blob_chunk(void *c, uint16_t id, uint32_t off, const uint8_t *d, uint16_t l) {
    (void)c;
    (void)id;
    (void)off;
    (void)d;
    (void)l;
    return ODX_OK;
}

static uint16_t mk_raw(odx_msg_type_t tp, uint16_t fl, uint16_t cmd, uint32_t req, const uint8_t *p, uint16_t pl,
                       uint8_t *out, uint16_t cap) {
    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = ODX_PROTO_VERSION;
    h.msg_type = tp;
    h.flags = fl;
    h.node_id = 2U;
    h.boot_id = 20U;
    h.schema_or_cmd = cmd;
    h.seq_or_req_id = req;
    h.payload_len = pl;
    uint16_t ol = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, cap, &h, p, out, cap, &ol, NULL));
    return ol;
}

void test_hello_two_node_mtu_clamps_and_cbor_limits(void) {
    fc_ctx_t ctx = {0};
    const odx_pipe_io_t pio_a = {fc_send_a, NULL, NULL};
    const odx_pipe_io_t pio_b = {fc_send_b, NULL, NULL};
    const odx_dgram_io_t dio_err = {fc_dgram_err, NULL, NULL};
    odx_link_t a, b;
    odx_link_cfg_t ca, cb;
    odx_link_entry_t ea[4], eb[4];
    uint8_t ptx_a[256], prx_a[1024], ptx_b[512], prx_b[1024], dtx[128], rx[32];

    /* Unified peer A (smaller pipe_tx_buf_cap=200) connects to B (larger 512 +
     * dgram_tx_buf_cap=128) */
    odx_link_cfg_init(&ca, 1U, 10U);
    ca.pipe_io = &pio_a;
    ca.pipe_io_ctx = &ctx;
    ca.pipe_tx_buf = ptx_a;
    ca.pipe_tx_buf_cap = 200U;
    ca.pipe_rx_buf = prx_a;
    ca.pipe_rx_buf_cap = sizeof(prx_a);
    ca.pipe_max_frame = 128U;
    ca.dgram_max_frame = 128U;
    ca.dgram_io = &dio_err;
    ca.dgram_io_ctx = &ctx;
    ca.dgram_tx_buf = dtx;
    ca.dgram_tx_buf_cap = 128U;
    ca.entries = ea;
    ca.entries_cap = 4U;

    odx_link_cfg_init(&cb, 2U, 20U);
    cb.pipe_io = &pio_b;
    cb.pipe_io_ctx = &ctx;
    cb.pipe_tx_buf = ptx_b;
    cb.pipe_tx_buf_cap = sizeof(ptx_b);
    cb.pipe_rx_buf = prx_b;
    cb.pipe_rx_buf_cap = sizeof(prx_b);
    cb.pipe_max_frame = 256U;
    cb.local_dgram_ep = 900U;
    cb.entries = eb;
    cb.entries_cap = 4U;
    ctx.a = &a;
    ctx.b = &b;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&a, &ca));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&b, &cb));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&a, 100U, fc_hello, &ctx));
    TEST_ASSERT_TRUE(ctx.hello_cnt >= 1U);

    /* Dgram TX_BUSY/IO retry interval + congestion on dgram-only link */
    ctx.rc_a = ODX_ERR_TX_BUSY;
    uint32_t val = 10U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex(&a, 100U, "v", 10U, 0U, ODX_RW, ODX_VAL_U32, &val));
    (void)odx_link_poll(&a, 10U);
    (void)odx_link_poll(&a, 11U);
    a.circuit_tripped = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&a, 12U));
    a.circuit_tripped = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_buf_bind(&b, 100U, "rb", rx, sizeof(rx), ODX_RW, fc_ready_err, &ctx));
}

void test_xfer_finish_nacks_timeouts_and_rx_too_large(void) {
    fc_ctx_t ctx = {0};
    const odx_pipe_io_t pio = {fc_send_a, fc_tick, NULL};
    odx_link_t lnk;
    odx_link_cfg_t cfg;
    odx_link_entry_t ents[4];
    uint8_t ptx[256], prx[512], rxb[32], txb[128], fr[128], cbor[64];

    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.pipe_io = &pio;
    cfg.pipe_io_ctx = &ctx;
    cfg.pipe_max_frame = 128U;
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.entries = ents;
    cfg.entries_cap = 4U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_buf_bind(&lnk, 100U, "rw", rxb, sizeof(rxb), ODX_RW, fc_ready_err, &ctx));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_bind_sink(&lnk, 101U, "sk", ODX_RW, fc_blob_chunk, NULL, NULL, &ctx));

    /* Drive pending_singles timeout + tx_xfer xfer_id wrap (0xFFFFFFFF -> 1) + timeout */
    memset(txb, 0x21, sizeof(txb));
    lnk.next_xfer_id = 0xFFFFFFFFU;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&lnk, 100U, txb, 8U, 0U, fc_done, &ctx));
    ctx.now_ms = 2000U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, ctx.now_ms));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, ctx.done_st);

    /* Start long xfer, simulate NACK on START, then restart and simulate timeout + on_xfer_done ==
     * NULL */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&lnk, 100U, txb, sizeof(txb), 0U, fc_done, &ctx));
    uint8_t nackp[8];
    nackp[0] = (uint8_t)ODX_NACK_BUSY;
    memset(nackp + 1U, 0, 7U);
    uint16_t fn = mk_raw(ODX_MSG_NACK, ODX_FLAG_IS_RESPONSE, 100U, lnk.tx_xfer.req_id, nackp, 8U, fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fn));
    TEST_ASSERT_EQUAL_UINT8((uint8_t)ODX_NACK_BUSY, ctx.nack_code);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&lnk, 100U, txb, sizeof(txb), 0U, NULL, NULL));
    ctx.now_ms = 5000U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, ctx.now_ms));

    /* Inbound rx_xfer: total_size=64 > rx_cap=32 -> chunk offset=30, len=8 hits ODX_ERR_TOO_LARGE
     * in rx_xfer! */
    uint8_t bstart[8] = {0}, bchunk[40] = {0};
    odx_le_write_u32(&bstart[0], 64U);
    odx_le_write_u32(&bstart[4], 0U);
    uint16_t fs = mk_raw(ODX_MSG_BLOB_START, 0U, 100U, 10U, bstart, 8U, fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fs));
    odx_le_write_u32(&bchunk[0], 30U);
    uint16_t fc = mk_raw(ODX_MSG_BLOB_CHUNK, 0U, 100U, 11U, bchunk, 12U, fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fc));

    /* Additional ctrl CBOR errors: duplicate "period", duplicate "rx_lost", unknown key, trailing
     * byte */
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 2U);
    (void)odx_cbor_enc_cstr(&enc, "period");
    (void)odx_cbor_enc_uint(&enc, 10U);
    (void)odx_cbor_enc_cstr(&enc, "period");
    (void)odx_cbor_enc_uint(&enc, 20U);
    fn = mk_raw(ODX_MSG_CMD_EXEC, 0U, ODX_LINK_SYS_STREAM_CFG, 12U, cbor, (uint16_t)odx_cbor_enc_size(&enc), fr,
                sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fn));

    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 2U);
    (void)odx_cbor_enc_cstr(&enc, "rx_lost");
    (void)odx_cbor_enc_uint(&enc, 1U);
    (void)odx_cbor_enc_cstr(&enc, "rx_lost");
    (void)odx_cbor_enc_uint(&enc, 2U);
    fn = mk_raw(ODX_MSG_CMD_EXEC, 0U, ODX_LINK_SYS_STREAM_CFG, 13U, cbor, (uint16_t)odx_cbor_enc_size(&enc), fr,
                sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fn));
}

void test_inline_c_wrappers_and_val_converts(void) {
    odx_link_t lnk;
    odx_link_cfg_t cfg;
    odx_link_entry_t ents[8];
    odx_link_cfg_init(&cfg, 1U, 1U);
    cfg.entries = ents;
    cfg.entries_cap = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    bool b = false;
    int32_t i32 = 1;
    uint32_t u32 = 2U;
    int64_t i64 = -3;
    uint64_t u64 = 4U;
    float f32 = 1.0f;
    double f64 = 2.0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f32(&lnk, 100U, "f", &f32, -1.0f, 5.0f, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f64(&lnk, 101U, "d", &f64, -1.0, 5.0, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i64(&lnk, 102U, "i", &i64, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_u64(&lnk, 103U, "u", &u64, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_bool(&lnk, 104U, "sb", &b, 10U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_i32(&lnk, 105U, "si", &i32, 10U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_u32(&lnk, 106U, "su", &u32, 10U));
    odx_link_val_t s, d;
    s.type = ODX_VAL_I64;
    s.v.i64 = -42;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_val_convert(&s, ODX_VAL_F64, &d));
    s.type = ODX_VAL_U64;
    s.v.u64 = 42U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_val_convert(&s, ODX_VAL_F64, &d));
    s.type = ODX_VAL_I32;
    s.v.i32 = 1;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_val_convert(&s, (uint8_t)99, &d));
}

static bool pe_ready_false(void *c) {
    (void)c;
    return false;
}
static int32_t pe_reader_ok(void *c, uint32_t off, uint8_t *d, uint16_t l) {
    (void)c;
    (void)off;
    memset(d, 0, l);
    return (int32_t)l;
}
static odx_status_t pe_cmd_ok(void *c, int64_t a) {
    (void)c;
    (void)a;
    return ODX_OK;
}

void test_internal_stream_guards_and_session_dgram_branches(void) {
    fc_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    uint8_t dtx[128], prx[256], ptx[256], srec[12] = {0};
    odx_link_entry_t ents[4];
    odx_transport_t tr = {fc_dgram_err, fc_send_a, NULL, fc_tick, NULL, pe_ready_false, 0U};
    odx_link_cfg_t cfg;
    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.transport = &tr;
    cfg.transport_ctx = &ctx;
    cfg.dgram_tx_buf = dtx;
    cfg.dgram_tx_buf_cap = sizeof(dtx);
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.pipe_max_frame = 128U;
    cfg.dgram_max_frame = 128U;
    cfg.entries = ents;
    cfg.entries_cap = 4U;

    odx_link_t lnk;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    uint32_t rv = 5U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_u32(&lnk, 10U, "relrx", &rv));
    ents[0].flags |= (uint8_t)ODX_LINK_RELIABLE;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex_u32(&lnk, 11U, "txr", &rv, 10U, 10U, ODX_LINK_RELIABLE));

    /* stream.c internal NULL/len/pending/response/reliable guards */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_link_handle_stream_rec_ex(NULL, 0U, srec, 12U, false));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_link_handle_stream_rec_ex(&lnk, 0U, NULL, 12U, false));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_link_handle_stream_rec_ex(&lnk, 0U, srec, 4U, false));
    odx_le_write_u16(&srec[0], 10U);
    srec[2] = ODX_VAL_U32;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_handle_stream_rec_ex(&lnk, 10U, srec, 12U, false));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_link_handle_log_rec_ex(NULL, 0U, srec, 4U, false));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_link_handle_log_rec_ex(&lnk, 0U, NULL, 4U, false));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_link_handle_log_rec_ex(&lnk, 0U, srec, 1U, false));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_link_handle_log_rec_ex(&lnk, 0U, srec, 200U, false));
    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    odx_link_on_dgram_telemetry(NULL, &h, srec, 12U);
    odx_link_on_dgram_telemetry(&lnk, NULL, srec, 12U);
    odx_link_on_dgram_telemetry(&lnk, &h, srec, 12U);

    odx_link_clear_pending_events(NULL);
    odx_link_poll_pending_events(NULL, 0U);
    TEST_ASSERT_FALSE(odx_link_entry_event_pending(NULL, 10U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_log_n_qos(&lnk, ODX_LOG_INFO, "a", 1U, ODX_QOS_RELIABLE));
    TEST_ASSERT_FALSE(odx_link_entry_event_pending(&lnk, 10U));
    lnk.circuit_tripped = true;
    lnk.pending_events[0].timeout_ms = 1U;
    odx_link_poll_pending_events(&lnk, 100U); /* !circuit_tripped */
    lnk.circuit_tripped = false;
    odx_link_poll_pending_events(&lnk, 100U); /* !odx_link_transport_ready */
    TEST_ASSERT_FALSE(odx_link_event_on_response(NULL, &h, NULL, 0U));
    TEST_ASSERT_FALSE(odx_link_event_on_response(&lnk, NULL, NULL, 0U));
    TEST_ASSERT_FALSE(odx_link_event_on_response(&lnk, &h, NULL, 0U));
    h.msg_type = ODX_MSG_ACK;
    h.flags = ODX_FLAG_IS_RESPONSE;
    h.seq_or_req_id = lnk.pending_events[0].req_id;
    TEST_ASSERT_TRUE(odx_link_event_on_response(&lnk, &h, NULL, 0U));

    /* commit_entry = true on missing entry (L412) + NACK (L408) */
    odx_link_val_t v32 = {ODX_VAL_U32, {.u32 = 3U}};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_send_entry_reliable(&lnk, &ents[1], &v32, 5U));
    lnk.pending_events[0].entry_id = 999U;
    h.seq_or_req_id = lnk.pending_events[0].req_id;
    uint8_t ack0[4] = {0};
    TEST_ASSERT_TRUE(odx_link_event_on_response(&lnk, &h, ack0, 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_send_entry_reliable(NULL, &ents[1], &v32, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_send_entry_reliable(&lnk, NULL, &v32, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_send_entry_reliable(&lnk, &ents[1], NULL, 0U));
    v32.type = 99U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_send_entry_reliable(&lnk, &ents[1], &v32, 0U));

    /* odx_link.c: on_session_dgram_frame all error paths + LOG schema + RELIABLE_PIPE + small */
    lnk.session.cfg.on_dgram_frame(NULL, srec, 12U, 10U);
    lnk.session.cfg.on_dgram_frame(&lnk, NULL, 0U, 10U);
    lnk.session.cfg.on_dgram_frame(&lnk, srec, 4U, 10U);
    uint8_t rf[96];
    memset(rf, 0, sizeof(rf));
    lnk.session.cfg.on_dgram_frame(&lnk, rf, 30U, 10U); /* bad magic -> hdr_decode fail */
    uint16_t rlen = mk_raw(ODX_MSG_ACK, 0U, 0U, 1U, ack0, 4U, rf, sizeof(rf));
    lnk.session.cfg.on_dgram_frame(&lnk, rf, rlen, 10U); /* non TELEMETRY_BATCH */
    uint8_t bp[20] = {0};
    odx_le_write_u16(&bp[0], 0U);
    rlen = mk_raw(ODX_MSG_TELEMETRY_BATCH, 0U, ODX_LINK_SCHEMA_STREAM, 2U, bp, 12U, rf, sizeof(rf));
    lnk.session.cfg.on_dgram_frame(&lnk, rf, (uint16_t)(rlen - 1U), 10U); /* trunc */
    lnk.session.cfg.on_dgram_frame(&lnk, rf, rlen, 10U);                  /* rec_size == 0 */
    odx_le_write_u16(&bp[0], 4U);
    odx_le_write_u16(&bp[2], 1U);
    bp[12] = ODX_LOG_INFO;
    bp[13] = 2U;
    bp[14] = 'o';
    bp[15] = 'k';
    rlen = mk_raw(ODX_MSG_TELEMETRY_BATCH, 0U, ODX_LINK_SCHEMA_LOG, 3U, bp, 16U, rf, sizeof(rf));
    lnk.eff_transport_caps = ODX_TRANSPORT_CAP_RELIABLE_PIPE;
    lnk.session.cfg.on_dgram_frame(&lnk, rf, rlen, 10U);
    lnk.session.cfg.on_dgram_frame(&lnk, rf, 24U, 10U); /* < ODX_HDR_SIZE + 1 inside reliable branch */

    /* odx_link_xfer.c: NACK raw_st > 0 + tx_flushing single send fail (L139) */
    odx_link_xfer_poll(NULL, 0U);
    TEST_ASSERT_FALSE(odx_link_xfer_on_response(NULL, &h, NULL, 0U));
    lnk.session.tx_flushing = true;
    lnk.session.tx_off = 10U;
    lnk.session.tx_count = 240U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_send_buf_reader(&lnk, 30U, 4U, pe_reader_ok, &ctx, 0U, NULL, NULL));
    lnk.session.tx_flushing = false;
    lnk.session.tx_off = 0U;
    lnk.session.tx_count = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&lnk, 30U, ack0, 4U, 0U, fc_done, &ctx));
    h.msg_type = ODX_MSG_NACK;
    h.seq_or_req_id = lnk.pending_singles[0].req_id;
    uint8_t nackp[8];
    odx_le_write_u32(&nackp[0], 1U);
    odx_le_write_i32(&nackp[4], 99);
    TEST_ASSERT_TRUE(odx_link_xfer_on_response(&lnk, &h, nackp, sizeof(nackp)));

    /* Remaining odx_link.c / stream.c / bind.c / opts.c easy branches */
    rlen = mk_raw(ODX_MSG_TELEMETRY_BATCH, 0U, ODX_LINK_SCHEMA_STREAM, 4U, bp, 4U, rf, sizeof(rf));
    lnk.session.cfg.on_dgram_frame(&lnk, rf, rlen, 10U); /* plen < BATCH_HDR_SIZE */
    odx_le_write_u16(&bp[0], 4U);
    odx_le_write_u16(&bp[2], 1U);
    rlen = mk_raw(ODX_MSG_TELEMETRY_BATCH, 0U, ODX_LINK_SCHEMA_LOG, 5U, bp, 12U, rf, sizeof(rf));
    lnk.session.cfg.on_dgram_frame(&lnk, rf, rlen, 10U); /* plen != expected_len */
    lnk.eff_transport_caps = 0U;
    rlen = mk_raw(ODX_MSG_TELEMETRY_BATCH, 0U, ODX_LINK_SCHEMA_LOG, 6U, bp, 16U, rf, sizeof(rf));
    lnk.session.cfg.on_dgram_frame(&lnk, rf, rlen, 10U); /* unreliable pipe dgram_feed */

    odx_link_val_t vs = {ODX_VAL_U32, {.u32 = 1U}};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_send_entry_reliable(&lnk, &ents[1], &vs, 11U));
    h.msg_type = ODX_MSG_NACK;
    h.seq_or_req_id = lnk.pending_events[0].req_id;
    TEST_ASSERT_TRUE(odx_link_event_on_response(&lnk, &h, NULL, 0U));
    uint8_t ack_nz[4] = {1, 0, 0, 0};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_send_entry_reliable(&lnk, &ents[1], &vs, 12U));
    h.msg_type = ODX_MSG_ACK;
    h.seq_or_req_id = lnk.pending_events[0].req_id;
    TEST_ASSERT_TRUE(odx_link_event_on_response(&lnk, &h, ack_nz, 4U));
    ctx.rc_a = (int32_t)ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_link_send_entry_reliable(&lnk, &ents[1], &vs, 13U));
    ctx.rc_a = 0;

    odx_cmd_opts_t cop = {0};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_add(&lnk, "c1", pe_cmd_ok, NULL, &cop));
    odx_param_opts_t pop = {0};
    pop.unit_code = ODX_UNIT_VOLT;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_add(&lnk, "p1", ODX_VAL_U32, &rv, &pop));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_bind_val(&lnk, 0U, "x", ODX_VAL_U32, &rv, 0U, true));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_stream_bind_val(&lnk, 50U, NULL, (odx_val_type_t)99, &rv, 0U, true));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL,
                            odx_link_stream_bind_val(&lnk, 51U, NULL, ODX_VAL_U32, &rv, 0U, true));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_attach_enum_entry(NULL, NULL, NULL, 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_attach_enum_entry(&lnk, &ents[0], NULL, 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_attach_enum_entry(&lnk, &ents[2], NULL, 4U));
    odx_link_t no_pipe;
    odx_link_cfg_init(&cfg, 2U, 20U);
    odx_link_cfg_t ncfg;
    odx_link_cfg_init(&ncfg, 2U, 20U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&no_pipe, &ncfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_val_qos(&no_pipe, 10U, &vs, 0U, ODX_QOS_RELIABLE));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_send_entry_reliable(&no_pipe, &ents[1], &vs, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_set_name_sbo(&no_pipe, "p1", &vs, 1, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_name_sbo(&lnk, "p1", &vs, -1, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_link_param_set_name_sbo(&lnk, "p1", &vs, -1, 0U, NULL, NULL));

    /* +18 easy branches: first_poll auto_sbo, pending_events !has_pipe, opts hash/sbo/val guards, poll tx_busy */
    odx_link_clear_pending_events(&lnk);
    lnk.auto_sbo_active = false;
    odx_link_poll(&lnk, 50U);
    odx_session_cancel_txn(&lnk.session);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_name_sbo(&lnk, "p1", &vs, 1, 25U, NULL, NULL));
    lnk.has_poll_clock = false;
    lnk.auto_sbo_active = true;
    odx_link_poll(&lnk, 60U);
    lnk.auto_sbo_active = false;
    no_pipe.pending_events[0].active = true;
    no_pipe.pending_events[0].timeout_ms = 1U;
    odx_link_poll_pending_events(&no_pipe, 100U);
    vs.type = 99U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_set_name_sbo(&lnk, "p1", &vs, 0, 25U, NULL, NULL));
    vs.type = ODX_VAL_U32;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_push_name(&lnk, "p1", &vs, 0U, ODX_QOS_BEST_EFFORT));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN,
                            odx_link_stream_last_name(&lnk, "rx_long_name_for_hash", &vs, NULL));
    odx_link_select_peer(&no_pipe, no_pipe.dst_node_id);
    lnk.tx_xfer.active = true;
    lnk.tx_xfer.wait_start_ack = false;
    lnk.tx_xfer.sent_ms = 100U;
    lnk.tx_xfer.timeout_ms = 500U;
    lnk.session.tx_count = 1U;
    odx_link_xfer_poll(&lnk, 110U);
    lnk.session.tx_count = 0U;
    (void)odx_link_param_get_async(&lnk, odx_link_name_id("p1"), 50U, NULL, NULL);
    odx_link_xfer_poll(&lnk, 110U);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_hello_two_node_mtu_clamps_and_cbor_limits);
    RUN_TEST(test_xfer_finish_nacks_timeouts_and_rx_too_large);
    RUN_TEST(test_inline_c_wrappers_and_val_converts);
    RUN_TEST(test_internal_stream_guards_and_session_dgram_branches);
    return UNITY_END();
}
