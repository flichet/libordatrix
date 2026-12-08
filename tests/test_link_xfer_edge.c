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

static void fc_done(void *c, const odx_cmd_result_t *r) {
    fc_ctx_t *x = (fc_ctx_t *)c;
    x->done_cnt++;
    x->done_st = r->status;
    x->nack_code = (uint8_t)r->nack_reason;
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

static int32_t tp_ok_send(void *c, const uint8_t *d, uint16_t l) {
    (void)c;
    (void)d;
    return (int32_t)l;
}

static int32_t tp_fail_send(void *c, const uint8_t *d, uint16_t l) {
    (void)c;
    (void)d;
    (void)l;
    return (int32_t)ODX_ERR_IO;
}

static int32_t tp_bad_rdr(void *c, uint32_t o, uint8_t *d, uint16_t l) {
    (void)c;
    (void)o;
    (void)d;
    (void)l;
    return (int32_t)ODX_ERR_IO;
}

static int32_t tp_short_rdr(void *c, uint32_t o, uint8_t *d, uint16_t l) {
    (void)o;
    (void)d;
    (void)l;
    return (*(int32_t *)c > 0) ? 1 : (int32_t)l;
}

static odx_status_t tp_blob_err(void *c, uint16_t id, uint32_t o, const uint8_t *d, uint16_t l) {
    (void)c;
    (void)id;
    (void)o;
    (void)d;
    (void)l;
    return ODX_ERR_IO;
}

static odx_status_t tp_blob_fin_err(void *c, uint16_t id, uint32_t sz, uint32_t crc) {
    (void)c;
    (void)id;
    (void)sz;
    (void)crc;
    return ODX_ERR_IO;
}

static odx_status_t fc_chunk_ok(void *c, uint16_t id, uint32_t off, const uint8_t *d, uint16_t l) {
    (void)c;
    (void)id;
    (void)off;
    (void)d;
    (void)l;
    return ODX_OK;
}

void test_xfer_reader_errors_busy_slots_and_rx_guards(void) {
    fc_ctx_t ctx = {0};
    const odx_pipe_io_t pio = {tp_ok_send, NULL, NULL};
    const odx_pipe_io_t bad_pio = {tp_fail_send, NULL, NULL};
    const odx_transport_t tx_only = {NULL, NULL, NULL, NULL, NULL, NULL, ODX_TRANSPORT_CAP_NONE};
    odx_link_t lnk;
    odx_link_cfg_t cfg;
    odx_link_entry_t ents[4];
    uint8_t prx[256] = {0}, ptx[128] = {0}, rxbuf[32] = {0}, pay[80] = {0}, fr[128] = {0};

    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.pipe_io = &pio;
    cfg.pipe_io_ctx = &ctx;
    cfg.pipe_max_frame = 64U;
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.entries = ents;
    cfg.entries_cap = 4U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_buf_bind(&lnk, 100U, "b", rxbuf, sizeof(rxbuf), ODX_RW, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_blob_bind_sink(&lnk, 101U, "sk", ODX_RW, tp_blob_err, tp_blob_fin_err, NULL, &ctx));
    float pv = 0.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_f32(&lnk, 102U, "p", &pv, ODX_RW));

    /* odx_send_buf & odx_send_buf_reader parameter & busy slot guards */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_send_buf(NULL, 100U, pay, 4U, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_send_buf(&lnk, 0U, pay, 4U, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED,
                            odx_send_buf(&lnk, 100U, pay, ODX_MAX_BLOB_SIZE + 1U, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_send_buf_reader(NULL, 100U, 4U, tp_bad_rdr, NULL, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_send_buf_reader(&lnk, 100U, 4U, NULL, NULL, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED,
                            odx_send_buf_reader(&lnk, 100U, ODX_MAX_BLOB_SIZE + 1U, tp_bad_rdr, NULL, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf_reader(&lnk, 100U, 0U, tp_bad_rdr, NULL, 0U, fc_done, &ctx));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_send_buf_reader(&lnk, 100U, 4U, tp_bad_rdr, NULL, 0U, fc_done, &ctx));
    int short_mode = 1;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INCOMPLETE,
                            odx_send_buf_reader(&lnk, 100U, 4U, tp_short_rdr, &short_mode, 0U, NULL, NULL));
    /* Fill remaining pending_singles slots -> TX_BUSY, then abort via disconnect */
    for (int i = 0; i < (int)ODX_LINK_MAX_PENDING_SINGLE; ++i) {
        (void)odx_send_buf_reader(&lnk, 100U, 4U, tp_short_rdr, &(int){0}, 0U, fc_done, &ctx);
    }
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_send_buf_reader(&lnk, 100U, 4U, tp_bad_rdr, NULL, 0U, fc_done, &ctx));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_send_buf(&lnk, 100U, pay, 4U, 0U, fc_done, &ctx));
    odx_link_on_disconnect(&lnk);
    lnk.circuit_tripped = false;

    /* xfer poll while session tx_count > 0, then BLOB_FINISH send fail */
    lnk.session.tx_count = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&lnk, 100U, pay, sizeof(pay), 0U, fc_done, &ctx));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 10U));
    lnk.session.tx_count = 0U;
    lnk.tx_xfer.wait_start_ack = false;
    lnk.tx_xfer.offset = lnk.tx_xfer.total_len;
    lnk.tx_xfer.total_crc = odx_crc32c(pay, sizeof(pay));
    lnk.session.cfg.io = &bad_pio;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 20U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, ctx.done_st);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_send_buf(&lnk, 100U, pay, 4U, 0U, fc_done, &ctx));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_send_buf(&lnk, 100U, pay, sizeof(pay), 0U, fc_done, &ctx));
    lnk.session.cfg.io = &pio;

    /* Drive BUF_SINGLE on PARAM (NOT_SUPPORTED) and BLOB sink (IO error on chunk & empty) via wire
     * frames */
    uint16_t fl = mk_raw(ODX_MSG_BUF_SINGLE, ODX_FLAG_NONE, 102U, 30U, pay, 4U, fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));
    fl = mk_raw(ODX_MSG_BUF_SINGLE, ODX_FLAG_NONE, 101U, 31U, pay, 4U, fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));
    fl = mk_raw(ODX_MSG_BUF_SINGLE, ODX_FLAG_NONE, 101U, 32U, NULL, 0U, fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));

    /* Transport bridge NULL/unready inline helpers */
    TEST_ASSERT_EQUAL_UINT32(0U, odx_transport_now_ms(NULL, NULL));
    TEST_ASSERT_FALSE(odx_transport_is_ready(NULL, NULL));
    TEST_ASSERT_FALSE(odx_transport_is_ready(&tx_only, NULL));
    (void)odx_transport_crc(NULL, ODX_CRC32C, pay, 4U);
}

void test_xfer_chunk_tx_fail_rollback_and_val_edge_paths(void) {
    fc_ctx_t ctx = {0};
    const odx_pipe_io_t pio = {fc_send_a, NULL, NULL};
    odx_link_t lnk;
    odx_link_cfg_t cfg;
    odx_link_entry_t ents[3];
    uint8_t prx[256], ptx[128], pay[90], fr[128];

    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.pipe_io = &pio;
    cfg.pipe_io_ctx = &ctx;
    cfg.pipe_max_frame = 64U;
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.entries = ents;
    cfg.entries_cap = 3U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    memset(pay, 0x7A, sizeof(pay));

    /* Multi-chunk xfer: tx_count > 0 skip, small tx_buf_cap skip, chunk TX_BUSY rollback, chunk IO
     * fail, chunk ACK err */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&lnk, 100U, pay, sizeof(pay), 0U, fc_done, &ctx));
    lnk.tx_xfer.wait_start_ack = false;
    ctx.rc_a = ODX_ERR_TX_BUSY;
    lnk.session.tx_count = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_link_poll(&lnk, 10U));
    lnk.session.tx_count = 0U;
    ctx.rc_a = 0;
    lnk.session.cfg.tx_buf_cap = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 15U));
    lnk.session.cfg.tx_buf_cap = sizeof(ptx);
    ctx.rc_a = ODX_ERR_TX_BUSY; /* triggers chunk TX_BUSY rollback! */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 20U));
    TEST_ASSERT_EQUAL_UINT32(0U, lnk.tx_xfer.offset);
    ctx.rc_a = ODX_ERR_IO; /* triggers chunk IO abort! */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 25U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, ctx.done_st);
    ctx.rc_a = 0;

    /* Chunk ACK with error status payload (r_st != ODX_OK inside wait_chunk_ack!) */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&lnk, 100U, pay, sizeof(pay), 0U, fc_done, &ctx));
    lnk.tx_xfer.wait_start_ack = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 30U)); /* sends chunk 0 -> wait_chunk_ack = true */
    TEST_ASSERT_TRUE(lnk.tx_xfer.active && lnk.tx_xfer.wait_chunk_ack);
    uint8_t ack_err[4];
    odx_le_write_i32(ack_err, ODX_ERR_REJECTED);
    uint16_t fa = mk_raw(ODX_MSG_ACK, ODX_FLAG_IS_RESPONSE, 100U, lnk.tx_xfer.req_id, ack_err, 4U, fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fa));
    TEST_ASSERT_EQUAL_UINT64(1ULL, lnk.session.stats.frames_rx_ok);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, ctx.done_st);

    /* odx_link_val invalid type branches on local entry encode/read & val_convert & set_val */
    float f32 = 1.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_f32(&lnk, 100U, "p", &f32, ODX_RW));
    ents[0].val_type = 99U;
    odx_link_val_t v = {0};
    v.type = ODX_VAL_F32;
    v.v.f32 = 2.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_val(&lnk, 100U, &v, false, 100U, NULL, NULL));
    v.type = 99U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_val_convert(&v, ODX_VAL_I32, &v));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_set_val(&lnk, 100U, &v, false, 100U, NULL, NULL));
}

static void test_link_ctrl_proto_stream_val_dgram_edges(void) {
    fc_ctx_t ctx = {0};
    static uint8_t rx[1024], tx[1024], dtx[256];
    odx_link_entry_t ents[4];
    odx_link_rx_sample_t rxc[4];
    odx_link_t lnk;
    odx_pipe_io_t pio = {fc_send_a, NULL, NULL};
    odx_dgram_io_t dio = {fc_send_a, NULL, NULL};
    odx_link_cfg_t cfg;
    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.pipe_io = &pio;
    cfg.pipe_io_ctx = &ctx;
    cfg.dgram_io = &dio;
    cfg.dgram_io_ctx = &ctx;
    cfg.pipe_rx_buf = rx;
    cfg.pipe_rx_buf_cap = sizeof(rx);
    cfg.pipe_tx_buf = tx;
    cfg.pipe_tx_buf_cap = sizeof(tx);
    cfg.dgram_tx_buf = dtx;
    cfg.dgram_tx_buf_cap = sizeof(dtx);
    cfg.pipe_max_frame = 256U;
    cfg.dgram_max_frame = 256U;
    cfg.entries = ents;
    cfg.entries_cap = 4U;
    cfg.rx_cache = rxc;
    cfg.rx_cache_cap = 4U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));

    /* set_kind_unit invalid guards + BOOL param schema_read + stream old timestamp & NONE/default
     */
    bool bv = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_bool(&lnk, 1U, "bv", &bv, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_set_kind_unit(NULL, 1U, ODX_LINK_KIND_PARAM, ODX_UNIT_VOLT, 0));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_set_kind_unit(&lnk, 1U, ODX_LINK_KIND_PARAM, ODX_UNIT_VOLT, 99));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_set_kind_unit(&lnk, 1U, ODX_LINK_KIND_PARAM, ODX_UNIT_NONE, -3));
    uint8_t sb[128];
    uint16_t slen = sizeof(sb);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_on_schema_read(&lnk, 1U, sb, &slen));
    bv = false;
    slen = sizeof(sb);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_on_schema_read(&lnk, 1U, sb, &slen));

    odx_link_val_t sv = {0};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_val(&lnk, 1U, &sv, 100U));
    sv.type = ODX_VAL_U32;
    sv.v.u32 = 10U;
    odx_hdr_t sh = {0};
    sh.msg_type = ODX_MSG_TELEMETRY_BATCH;
    sh.tick_ms = 500U;
    uint8_t srec[12];
    odx_le_write_u16(&srec[0], 2U);
    srec[2] = ODX_VAL_U32;
    srec[3] = 0U;
    odx_le_write_u64(&srec[4], 10ULL);
    odx_link_on_dgram_telemetry(&lnk, &sh, srec, sizeof(srec));
    sh.tick_ms = 100U;
    odx_link_on_dgram_telemetry(&lnk, &sh, srec, sizeof(srec));
    uint8_t out_none[4] = {0};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_last_as(&lnk, 2U, ODX_VAL_NONE, out_none, 4U, NULL));

    /* on_disconnect active blob_sink with on_blob_abort == NULL + next_wait zero timers + dgram
     * frag & dst batch flush */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_bind_sink(&lnk, 5U, "s", ODX_RW, fc_chunk_ok, NULL, NULL, NULL));
    lnk.rx_xfer.active = true;
    lnk.rx_xfer.is_blob_sink = true;
    lnk.rx_xfer.entry_id = 5U;
    lnk.dgram_rx.has_peer = true;
    lnk.dgram_rx.watchdog_reported = true;
    lnk.session.pending_req.active = true;
    lnk.session.cfg.req_timeout_ms = 0U;
    lnk.session.client_txn.state = (uint8_t)ODX_TXN_WAIT_EXEC_ACK;
    lnk.session.client_txn.timeout_ms = 0U;
    lnk.pending_schema_kind = 1U;
    lnk.pending_schema_timeout_ms = 0U;
    (void)odx_link_next_wait(&lnk, 100U);
    odx_link_on_disconnect(&lnk);

    uint8_t rec8[8] = {0};
    odx_dgram_tx_set_dst_node_id(&lnk.dgram_tx, 2U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_push_record(&lnk.dgram_tx, 1U, 100U, rec8, 8U));
    odx_dgram_tx_set_dst_node_id(&lnk.dgram_tx, 1U);
    static uint8_t huge[60000];
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED, odx_dgram_push_record(&lnk.dgram_tx, 1U, 100U, huge, sizeof(huge)));
}

static void test_xfer_blob_tx_failures_and_rel_slots_full_wait(void) {
    fc_ctx_t ctx = {0};
    const odx_pipe_io_t pio = {fc_send_a, NULL, NULL};
    odx_link_t lnk;
    odx_link_cfg_t cfg;
    odx_link_entry_t ents[6];
    uint8_t prx[512], ptx[512], pay[90];
    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.pipe_io = &pio;
    cfg.pipe_io_ctx = &ctx;
    cfg.pipe_max_frame = 64U;
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.entries = ents;
    cfg.entries_cap = 6U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    memset(pay, 0x5A, sizeof(pay));

    /* Single-record TX failure when session TX is full and flush fails */
    uint8_t s4[4] = {1U, 2U, 3U, 4U};
    lnk.session.tx_count = sizeof(ptx);
    ctx.rc_a = ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_send_buf(&lnk, 100U, s4, sizeof(s4), 0U, fc_done, &ctx));
    lnk.session.tx_count = 0U;
    lnk.session.pending_req.active = false;
    ctx.rc_a = 0;

    /* Blob TX finish IO error aborts tx_xfer */
    ctx.rc_a = 0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&lnk, 100U, pay, sizeof(pay), 0U, fc_done, &ctx));
    lnk.tx_xfer.wait_start_ack = false;
    lnk.tx_xfer.offset = (uint32_t)sizeof(pay);
    ctx.rc_a = ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 20U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, ctx.done_st);
    ctx.rc_a = 0;

    /* Fill all pending_events + add periodic reliable stream -> hits rel_slots_full in next_wait & poll_streams */
    int32_t s1 = 1, s2 = 2;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream(&lnk, &s1, "rs1", 10U, ODX_MODE_RELIABLE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream(&lnk, &s2, "rs2", 10U, ODX_MODE_RELIABLE));
    odx_link_val_t iv = {.type = ODX_VAL_I32, .v.i32 = 3};
    for (int i = 0; i < (int)ODX_LINK_MAX_PENDING_EVENTS; ++i) {
        (void)odx_link_stream_push_name(&lnk, "rs1", &iv, (uint32_t)(i + 1), ODX_QOS_RELIABLE);
    }
    (void)odx_link_next_wait(&lnk, 30U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_link_poll(&lnk, 40U));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_xfer_reader_errors_busy_slots_and_rx_guards);
    RUN_TEST(test_xfer_chunk_tx_fail_rollback_and_val_edge_paths);
    RUN_TEST(test_link_ctrl_proto_stream_val_dgram_edges);
    RUN_TEST(test_xfer_blob_tx_failures_and_rel_slots_full_wait);
    return UNITY_END();
}
