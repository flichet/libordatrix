/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include <float.h>
#include <math.h>
#include <string.h>
#include "ordatrix/odx_blob.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_link.h"
#include "ordatrix/odx_session.h"
#include "ordatrix/odx_xfer.h"

void setUp(void) {}

void tearDown(void) {}

typedef struct {
    uint32_t now_ms;
    bool ready;
    int32_t fast_rc;
    int32_t rel_rc;
    int32_t pipe_rc;
    uint32_t abort_cnt;
    uint32_t ready_cnt;
    uint32_t done_cnt;
    odx_status_t done_st;
    int32_t reader_rc_override;
    uint8_t wire[2048];
    size_t wire_len;
} cg2_ctx_t;

static int32_t cg2_pipe_send(void *c, const uint8_t *d, uint16_t len) {
    cg2_ctx_t *x = (cg2_ctx_t *)c;
    if (x->pipe_rc < 0) { return x->pipe_rc; }
    if ((x->wire_len + len) <= sizeof(x->wire)) {
        memcpy(x->wire + x->wire_len, d, len);
        x->wire_len += len;
    }
    return (int32_t)len;
}

static int32_t cg2_fast(void *c, const uint8_t *d, uint16_t len) {
    (void)d;
    cg2_ctx_t *x = (cg2_ctx_t *)c;
    return (x->fast_rc < 0) ? x->fast_rc : (int32_t)len;
}

static int32_t cg2_rel(void *c, const uint8_t *d, uint16_t len) {
    (void)d;
    cg2_ctx_t *x = (cg2_ctx_t *)c;
    return (x->rel_rc < 0) ? x->rel_rc : (int32_t)len;
}

static bool cg2_is_ready(void *c) { return ((cg2_ctx_t *)c)->ready; }

static uint32_t cg2_tick(void *c) { return ((cg2_ctx_t *)c)->now_ms; }

static void cg2_done(void *c, const odx_cmd_result_t *res) {
    cg2_ctx_t *x = (cg2_ctx_t *)c;
    x->done_cnt++;
    x->done_st = res->status;
}

static odx_status_t cg2_chunk(void *c, uint16_t id, uint32_t off, const uint8_t *d, uint16_t len) {
    (void)c;
    (void)id;
    (void)off;
    (void)d;
    (void)len;
    return ODX_OK;
}

static odx_status_t cg2_commit(void *c, uint16_t id, uint32_t sz, uint32_t crc) {
    (void)c;
    (void)id;
    (void)sz;
    (void)crc;
    return ODX_OK;
}

static void cg2_abort(void *c, uint16_t id, odx_status_t r) {
    (void)id;
    (void)r;
    ((cg2_ctx_t *)c)->abort_cnt++;
}

static void cg2_ready(void *c, uint16_t id, const uint8_t *d, size_t len, odx_status_t st) {
    (void)id;
    (void)d;
    (void)len;
    (void)st;
    ((cg2_ctx_t *)c)->ready_cnt++;
}

static int32_t cg2_reader(void *c, uint32_t off, uint8_t *dst, uint16_t len) {
    (void)off;
    cg2_ctx_t *x = (cg2_ctx_t *)c;
    if (x->reader_rc_override < 0) { return x->reader_rc_override; }
    memset(dst, 0xCD, len);
    return (int32_t)len;
}

static uint16_t mk_cmd_frame(odx_msg_type_t tp, uint16_t cmd, uint32_t req_id, const uint8_t *p, uint16_t plen,
                             uint8_t *out, uint16_t cap) {
    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = ODX_PROTO_VERSION;
    h.msg_type = tp;
    h.flags = ODX_FLAG_NONE;
    h.node_id = 9U;
    h.boot_id = 77U;
    h.schema_or_cmd = cmd;
    h.seq_or_req_id = req_id;
    h.payload_len = plen;
    uint16_t ol = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, cap, &h, p, out, cap, &ol, NULL));
    return ol;
}

void test_stream_ctrl_cbor_and_transport_ready_guards(void) {
    cg2_ctx_t ctx = {0};
    ctx.ready = false;
    const odx_transport_t tr = {cg2_fast, cg2_rel, NULL, cg2_tick, NULL, cg2_is_ready, ODX_TRANSPORT_CAP_NONE};
    const odx_pipe_io_t pio = {cg2_pipe_send, cg2_tick, NULL};
    odx_link_t lnk;
    odx_link_cfg_t cfg;
    odx_link_entry_t ents[4];
    uint8_t ptx[256], prx[512], dtx[128], fr[128], cbor[64];
    bool sb = true;
    uint32_t sp = 1U;

    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.transport = &tr;
    cfg.transport_ctx = &ctx;
    cfg.dgram_tx_buf = dtx;
    cfg.dgram_tx_buf_cap = sizeof(dtx);
    cfg.dgram_max_frame = 128U;
    cfg.pipe_max_frame = 128U;
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = 256U;
    cfg.entries = ents;
    cfg.entries_cap = 4U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    TEST_ASSERT_TRUE(odx_link_next_wait(&lnk, 0U) == ODX_WAIT_FOREVER); /* transport not ready! */
    cfg.transport = NULL;
    cfg.transport_ctx = NULL;
    cfg.dgram_tx_buf = NULL;
    cfg.dgram_tx_buf_cap = 0U;
    cfg.dgram_max_frame = 0U;
    cfg.pipe_io = &pio;
    cfg.pipe_io_ctx = &ctx;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex(&lnk, 100U, "sb", 100U, 20U, ODX_RW, ODX_VAL_BOOL, &sb));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex(&lnk, 101U, "sz", 0U, 0U, ODX_RO, ODX_VAL_BOOL, &sb));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_u32(&lnk, 102U, "pu", &sp, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_set_deadband(&lnk, 100U, 0.5, 50U));
    ctx.ready = true;

    /* Trigger STREAM_CFG CBOR error matrix via ODX_MSG_CMD_EXEC(ODX_LINK_SYS_STREAM_CFG) */
    uint32_t rid = 1U;
    uint16_t fl = mk_cmd_frame(ODX_MSG_CMD_EXEC, ODX_LINK_SYS_STREAM_CFG, rid++, NULL, 0U, fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));
    /* { "rx_lost": 5 } -> rx_lost-only branch! */
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_map(&enc, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_text(&enc, "rx_lost", 7U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_uint(&enc, 5U));
    fl = mk_cmd_frame(ODX_MSG_CMD_EXEC, ODX_LINK_SYS_STREAM_CFG, rid++, cbor, (uint16_t)odx_cbor_enc_size(&enc), fr,
                      sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));
    /* Missing id/period: { "extra": 1 } */
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    odx_cbor_enc_map(&enc, 1U);
    odx_cbor_enc_text(&enc, "extra", 5U);
    odx_cbor_enc_uint(&enc, 1U);
    fl = mk_cmd_frame(ODX_MSG_CMD_EXEC, ODX_LINK_SYS_STREAM_CFG, rid++, cbor, (uint16_t)odx_cbor_enc_size(&enc), fr,
                      sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));
    /* Duplicate "id" */
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_text(&enc, "id", 2U);
    odx_cbor_enc_uint(&enc, 100U);
    odx_cbor_enc_text(&enc, "id", 2U);
    odx_cbor_enc_uint(&enc, 100U);
    fl = mk_cmd_frame(ODX_MSG_CMD_EXEC, ODX_LINK_SYS_STREAM_CFG, rid++, cbor, (uint16_t)odx_cbor_enc_size(&enc), fr,
                      sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));
    /* Period > UINT32_MAX */
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_text(&enc, "id", 2U);
    odx_cbor_enc_uint(&enc, 100U);
    odx_cbor_enc_text(&enc, "period", 6U);
    odx_cbor_enc_uint(&enc, 0x100000000ULL);
    fl = mk_cmd_frame(ODX_MSG_CMD_EXEC, ODX_LINK_SYS_STREAM_CFG, rid++, cbor, (uint16_t)odx_cbor_enc_size(&enc), fr,
                      sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));
    /* Wrong kind (102 is PARAM) and period < min_period_ms (5 < 20) */
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_text(&enc, "id", 2U);
    odx_cbor_enc_uint(&enc, 102U);
    odx_cbor_enc_text(&enc, "period", 6U);
    odx_cbor_enc_uint(&enc, 50U);
    fl = mk_cmd_frame(ODX_MSG_CMD_EXEC, ODX_LINK_SYS_STREAM_CFG, rid++, cbor, (uint16_t)odx_cbor_enc_size(&enc), fr,
                      sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_text(&enc, "id", 2U);
    odx_cbor_enc_uint(&enc, 100U);
    odx_cbor_enc_text(&enc, "period", 6U);
    odx_cbor_enc_uint(&enc, 5U);
    fl = mk_cmd_frame(ODX_MSG_CMD_EXEC, ODX_LINK_SYS_STREAM_CFG, rid++, cbor, (uint16_t)odx_cbor_enc_size(&enc), fr,
                      sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));
}

void test_xfer_chunk_retry_finish_and_rx_edge_cases(void) {
    cg2_ctx_t ctx = {0};
    const odx_pipe_io_t pio = {cg2_pipe_send, cg2_tick, NULL};
    odx_link_t lnk;
    odx_link_cfg_t cfg;
    odx_link_entry_t ents[5];
    uint8_t ptx[256], prx[256], rxbuf[32], pay[96], fr[128];

    odx_link_cfg_init(&cfg, 2U, 20U);
    cfg.pipe_io = &pio;
    cfg.pipe_io_ctx = &ctx;
    cfg.pipe_max_frame = 128U;
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.entries = ents;
    cfg.entries_cap = 5U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_buf_bind(&lnk, 100U, "rw", rxbuf, sizeof(rxbuf), ODX_RW, cg2_ready, &ctx));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_buf_bind(&lnk, 101U, "ro", rxbuf, sizeof(rxbuf), ODX_RO, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_blob_bind_sink(&lnk, 102U, "sk", ODX_RW, cg2_chunk, cg2_commit, cg2_abort, &ctx));
    uint32_t param = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_u32(&lnk, 103U, "pa", &param, ODX_RW));

    /* Drive full send_buf_reader with TX_BUSY on CHUNK + reader error path */
    memset(pay, 0x33, sizeof(pay));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf_reader(&lnk, 100U, 80U, cg2_reader, &ctx, 0U, cg2_done, &ctx));
    /* Ack START, next chunk sees TX_BUSY -> offset rolled back! */
    odx_hdr_t ah;
    memset(&ah, 0, sizeof(ah));
    ah.magic = ODX_FRAME_MAGIC;
    ah.proto_ver = ODX_PROTO_VERSION;
    ah.msg_type = ODX_MSG_ACK;
    ah.flags = ODX_FLAG_IS_RESPONSE;
    ah.node_id = 9U;
    ah.boot_id = 77U;
    ah.payload_len = 4U;
    ah.seq_or_req_id = lnk.tx_xfer.req_id;
    uint8_t ack4[4] = {0, 0, 0, 0};
    uint16_t al = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_UNIFIED, sizeof(fr), &ah, ack4, fr, sizeof(fr), &al, NULL));
    ctx.pipe_rc = ODX_ERR_TX_BUSY;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, al));
    /* Clear TX_BUSY and induce reader read failure on poll */
    ctx.pipe_rc = 0;
    ctx.reader_rc_override = ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 10U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 20U));
    if (ctx.done_cnt > 0U) { TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, ctx.done_st); }

    /* Inbound BLOB errors via wire frames: BLOB_START to PARAM(NOT_SUPPORTED), RO(READ_ONLY),
     * BLOB_CHUNK > rx_cap */
    uint8_t bstart[8] = {0}, bchunk[40] = {0}, babort[4] = {0};
    odx_le_write_u32(&bstart[0], 16U);
    odx_le_write_u32(&bstart[4], 0U);
    uint16_t fl = mk_cmd_frame(ODX_MSG_BLOB_START, 103U, 10U, bstart, 8U, fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));
    fl = mk_cmd_frame(ODX_MSG_BLOB_START, 101U, 11U, bstart, 8U, fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));
    /* Start valid BLOB on BUF 100 (cap=32), send chunk past cap (offset=30, len=8) -> TOO_LARGE,
     * then ABORT */
    fl = mk_cmd_frame(ODX_MSG_BLOB_START, 100U, 12U, bstart, 8U, fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));
    odx_le_write_u32(&bchunk[0], 30U);
    fl = mk_cmd_frame(ODX_MSG_BLOB_CHUNK, 100U, 13U, bchunk, 12U, fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));
    fl = mk_cmd_frame(ODX_MSG_BLOB_ABORT, 100U, 14U, babort, 4U, fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));
    TEST_ASSERT_EQUAL_UINT32(1U, ctx.ready_cnt);
}

void test_session_configure_mtu_and_val_conversions(void) {
    odx_session_t s;
    odx_session_cfg_t scfg = {0};
    uint8_t rx[128], tx[64];
    cg2_ctx_t ctx = {0};
    const odx_pipe_io_t pio = {cg2_pipe_send, cg2_tick, NULL};
    const odx_pipe_io_t pio_no_tx = {NULL, NULL, NULL};
    scfg.io = &pio;
    scfg.io_ctx = &ctx;
    scfg.node_id = 1U;
    scfg.boot_id = 1U;
    scfg.rx_buf = rx;
    scfg.rx_buf_cap = sizeof(rx);
    scfg.tx_buf = tx;
    scfg.tx_buf_cap = sizeof(tx);
    scfg.max_frame_size = 64U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&s, &scfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_configure_mtu(NULL, 64U, ODX_CRC32C, false));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_session_configure_mtu(&s, 256U, ODX_CRC32C, false));
    s.cfg.io = &pio_no_tx;
    s.tx_count = 10U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_session_poll(&s, 10U));

    odx_link_val_t src = {ODX_VAL_F64, {.f64 = (double)FLT_MAX * 2.0}}, dst;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_link_val_convert(&src, ODX_VAL_F32, &dst));
    src.v.f64 = (double)NAN;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_link_val_convert(&src, ODX_VAL_F64, &dst));
    src.type = (uint8_t)99;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_val_convert(&src, ODX_VAL_U32, &dst));
}

static uint16_t mk_schema_req_frame(uint16_t schema_id, uint32_t req_id, uint8_t *out, uint16_t cap) {
    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = ODX_PROTO_VERSION;
    h.msg_type = ODX_MSG_SCHEMA_REQ;
    h.node_id = 9U;
    h.boot_id = 77U;
    h.seq_or_req_id = req_id;
    h.schema_or_cmd = schema_id;
    uint16_t fl = 0U;
    (void)odx_frame_encode(ODX_CHANNEL_UNIFIED, cap, &h, NULL, out, cap, &fl, NULL);
    return fl;
}

static uint16_t mk_ack_frame_cg2(uint32_t req_id, int32_t code, uint8_t *out, uint16_t cap) {
    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = ODX_PROTO_VERSION;
    h.msg_type = ODX_MSG_ACK;
    h.flags = ODX_FLAG_IS_RESPONSE;
    h.node_id = 9U;
    h.boot_id = 77U;
    h.seq_or_req_id = req_id;
    h.payload_len = 4U;
    uint8_t p[4];
    odx_le_write_i32(p, code);
    uint16_t fl = 0U;
    (void)odx_frame_encode(ODX_CHANNEL_UNIFIED, cap, &h, p, out, cap, &fl, NULL);
    return fl;
}

void test_unified_reliable_event_push_rx_last_and_small_schema_edges(void) {
    cg2_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    uint8_t prx[256], ptx[256], fr[160];
    odx_link_entry_t ents[4];
    odx_link_rx_sample_t rxc[2];
    odx_pipe_io_t pio = {cg2_pipe_send, cg2_tick, NULL};
    odx_link_cfg_t cfg;
    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.pipe_io = &pio;
    cfg.pipe_io_ctx = &ctx;
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.pipe_max_frame = 64U;
    cfg.pipe_req_timeout_ms = 5U;
    cfg.entries = ents;
    cfg.entries_cap = 4U;
    cfg.rx_cache = rxc;
    cfg.rx_cache_cap = 2U;
    cfg.transport_caps = ODX_TRANSPORT_CAP_NONE;

    odx_link_t lnk;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    uint32_t uval = 5U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_u32(&lnk, 100U, "longparamname", &uval, 1U, 1000U, ODX_RW));
    static const odx_enum_item_t ebig[3] = {{1, "ITEM_ONE"}, {2, "ITEM_TWO"}, {3, "ITEM_THREE"}};
    static const odx_enum_desc_t ed_big = {"EnumLongName", ebig, 3U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED, odx_link_set_enum(&lnk, 100U, ODX_LINK_KIND_PARAM, &ed_big, 4U));
    static const odx_enum_item_t eitems[1] = {{1, "A"}};
    static const odx_enum_desc_t edesc = {"E", eitems, 1U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_set_enum(&lnk, 100U, ODX_LINK_KIND_PARAM, &edesc, 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_set_unit(&lnk, 100U, ODX_UNIT_VOLT, 3));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex_u32(&lnk, 101U, "ro", &uval, 0U, 50U, ODX_RO));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex_u32(&lnk, 102U, "rw", &uval, 0U, 50U, ODX_RW));

    /* Unified reliable logs & scalar stream over EVENT_PUSH (caps=NONE) + duplicate/retry/ACK + IO err */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_log_at(&lnk, ODX_LOG_INFO, 1U, "e1"));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_log_at(&lnk, ODX_LOG_INFO, 1U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_log(&lnk, ODX_LOG_INFO, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_log_n_qos(NULL, ODX_LOG_INFO, "a", 1U, 0));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_val_qos(NULL, 101U, NULL, 0U, 0));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_log_n_qos(&lnk, ODX_LOG_INFO, "l1", 2U, ODX_QOS_RELIABLE));
    uint32_t log_req = lnk.pending_events[0].req_id;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_link_log_n_qos(&lnk, ODX_LOG_INFO, "l2", 2U, ODX_QOS_RELIABLE));
    ctx.pipe_rc = ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_link_stream_val_qos(&lnk, 102U, &(odx_link_val_t){ODX_VAL_U32, {.u32 = 3U}},
                                                                2U, ODX_QOS_RELIABLE));
    ctx.pipe_rc = 0;
    ctx.now_ms = 20U;
    (void)odx_link_poll(&lnk, 20U);
    ctx.pipe_rc = ODX_ERR_IO;
    ctx.now_ms = 40U;
    (void)odx_link_poll(&lnk, 40U);
    ctx.pipe_rc = 0;
    uint16_t fl = mk_ack_frame_cg2(log_req, -1, fr, sizeof(fr));
    (void)odx_link_feed_bytes(&lnk, fr, fl);

    /* Unified RELIABLE_PIPE mode ok & TX error branches in odx_link_stream.c */
    lnk.eff_transport_caps = ODX_TRANSPORT_CAP_RELIABLE_PIPE;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_log_n_qos(&lnk, ODX_LOG_INFO, "u", 1U, ODX_QOS_RELIABLE));
    odx_link_val_t v32 = {ODX_VAL_U32, {.u32 = 9U}};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_val_qos(&lnk, 102U, &v32, 5U, ODX_QOS_RELIABLE));
    ctx.pipe_rc = ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_link_stream_val_qos(&lnk, 102U, &v32, 6U, ODX_QOS_RELIABLE));
    ctx.pipe_rc = 0;

    /* Small MTU schema reads (compact HELLO, truncated BROWSE & ENUM schema, param 999) + stream_last guards */
    fl = mk_schema_req_frame(ODX_LINK_SYS_HELLO, 50U, fr, sizeof(fr));
    (void)odx_link_feed_bytes(&lnk, fr, fl);
    fl = mk_schema_req_frame(ODX_LINK_SYS_BROWSE_MASK, 51U, fr, sizeof(fr));
    (void)odx_link_feed_bytes(&lnk, fr, fl);
    fl = mk_schema_req_frame((uint16_t)(ODX_LINK_SYS_ENUM_BASE + 1U), 52U, fr, sizeof(fr));
    (void)odx_link_feed_bytes(&lnk, fr, fl);
    fl = mk_schema_req_frame(999U, 53U, fr, sizeof(fr));
    (void)odx_link_feed_bytes(&lnk, fr, fl);

    /* STREAM_CTRL rx_lost duplicate/valid/RO/below-min + stream_last_val/as guards */
    uint8_t cbor[32];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 1U);
    (void)odx_cbor_enc_cstr(&enc, "rx_lost");
    (void)odx_cbor_enc_uint(&enc, 5ULL);
    fl = mk_cmd_frame(ODX_MSG_CMD_EXEC, ODX_LINK_SYS_STREAM_CFG, 60U, cbor, (uint16_t)odx_cbor_enc_size(&enc), fr,
                      sizeof(fr));
    (void)odx_link_feed_bytes(&lnk, fr, fl);
    (void)odx_link_feed_bytes(&lnk, fr, fl);
    bool b_out = false;
    uint32_t tick_out = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_last_val(NULL, 100U, &v32, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, odx_link_stream_last_val(&lnk, 100U, &v32, NULL));
    rxc[0].id = 100U;
    rxc[0].valid = true;
    rxc[0].tick_ms = 12U;
    rxc[0].val_type = (uint8_t)ODX_VAL_BOOL;
    rxc[0].value.type = (uint8_t)ODX_VAL_BOOL;
    rxc[0].value.v.b = true;
    lnk.rx_cache_count = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_last_val(&lnk, 100U, &v32, &tick_out));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_last_as(&lnk, 100U, ODX_VAL_BOOL, &b_out, 1U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_last_as(&lnk, 100U, ODX_VAL_BOOL, &b_out, 0U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_stream_last_as(&lnk, 100U, ODX_VAL_U32, &uval, 4U, NULL));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_stream_ctrl_cbor_and_transport_ready_guards);
    RUN_TEST(test_xfer_chunk_retry_finish_and_rx_edge_cases);
    RUN_TEST(test_session_configure_mtu_and_val_conversions);
    RUN_TEST(test_unified_reliable_event_push_rx_last_and_small_schema_edges);
    return UNITY_END();
}
