/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include <math.h>
#include <string.h>
#include "ordatrix/odx_blob.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_dgram.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_link.h"
#include "ordatrix/odx_session.h"
#include "ordatrix/odx_xfer.h"

void setUp(void) {}

void tearDown(void) {}

typedef struct {
    uint32_t now_ms;
    int32_t force_tx_rc;
    uint32_t xfer_done_cnt;
    odx_status_t xfer_done_st;
    uint32_t abort_cnt;
    uint32_t ready_cnt;
    uint8_t wire[2048];
    size_t wire_len;
} core_g_ctx_t;

static int32_t cg_pipe_send(void *c, const uint8_t *d, uint16_t len) {
    core_g_ctx_t *ctx = (core_g_ctx_t *)c;
    if (ctx->force_tx_rc < 0) { return ctx->force_tx_rc; }
    if ((ctx->wire_len + len) <= sizeof(ctx->wire)) {
        memcpy(ctx->wire + ctx->wire_len, d, len);
        ctx->wire_len += len;
    }
    return (int32_t)len;
}

static int32_t cg_dgram_send(void *c, const uint8_t *d, uint16_t len) {
    (void)d;
    core_g_ctx_t *ctx = (core_g_ctx_t *)c;
    if (ctx->force_tx_rc < 0) { return ctx->force_tx_rc; }
    return (int32_t)len;
}

static uint32_t cg_tick(void *c) { return ((core_g_ctx_t *)c)->now_ms; }

static void cg_done(void *c, const odx_cmd_result_t *res) {
    core_g_ctx_t *ctx = (core_g_ctx_t *)c;
    ctx->xfer_done_cnt++;
    ctx->xfer_done_st = res->status;
}

static odx_status_t cg_chunk(void *c, uint16_t id, uint32_t off, const uint8_t *d, uint16_t len) {
    (void)c;
    (void)id;
    (void)off;
    (void)d;
    (void)len;
    return ODX_OK;
}

static odx_status_t cg_commit(void *c, uint16_t id, uint32_t sz, uint32_t crc) {
    (void)c;
    (void)id;
    (void)sz;
    (void)crc;
    return ODX_OK;
}

static void cg_abort(void *c, uint16_t id, odx_status_t reason) {
    (void)id;
    (void)reason;
    ((core_g_ctx_t *)c)->abort_cnt++;
}

static void cg_ready(void *c, uint16_t id, const uint8_t *d, size_t len, odx_status_t st) {
    (void)id;
    (void)d;
    (void)len;
    (void)st;
    ((core_g_ctx_t *)c)->ready_cnt++;
}

static int32_t cg_reader(void *c, uint32_t off, uint8_t *dst, uint16_t len) {
    (void)c;
    (void)off;
    memset(dst, 0xAB, len);
    return (int32_t)len;
}

void test_ctrl_deadband_throttle_and_cbor_errors(void) {
    core_g_ctx_t ctx = {0};
    const odx_pipe_io_t pio = {cg_pipe_send, cg_tick, NULL};
    const odx_dgram_io_t dio = {cg_dgram_send, cg_tick, NULL};
    odx_link_t lnk;
    odx_link_cfg_t cfg;
    odx_link_entry_t ents[4];
    uint8_t ptx[256], prx[256], dtx[128];
    double s_f64 = 10.0;
    int32_t s_i32 = 5;

    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.pipe_max_frame = 128U;
    cfg.dgram_max_frame = 128U;
    cfg.pipe_io = &pio;
    cfg.pipe_io_ctx = &ctx;
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.dgram_io = &dio;
    cfg.dgram_io_ctx = &ctx;
    cfg.dgram_tx_buf = dtx;
    cfg.dgram_tx_buf_cap = sizeof(dtx);
    cfg.entries = ents;
    cfg.entries_cap = 4U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));

    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_link_stream_bind_ex(&lnk, 100U, "sf64", 100U, 20U, ODX_RW, ODX_VAL_F64, &s_f64));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex(&lnk, 101U, "si32", 100U, 0U, ODX_RO, ODX_VAL_I32, &s_i32));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_set_deadband(&lnk, 100U, 2.5, 50U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_set_deadband(&lnk, 101U, 2.0, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_set_deadband(NULL, 100U, 1.0, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_set_deadband(&lnk, 100U, NAN, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_set_deadband(&lnk, 100U, -1.0, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_set_period(NULL, 100U, 10U, 10U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_set_period(&lnk, 0U, 10U, 10U, NULL, NULL));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 100U));
    s_f64 = 9.0;
    s_i32 = 6;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 200U));
    s_f64 = 5.0;
    ctx.force_tx_rc = ODX_ERR_TX_BUSY;
    (void)odx_link_poll(&lnk, 300U);
    (void)odx_link_poll(&lnk, 400U);
    (void)odx_link_poll(&lnk, 500U);
    TEST_ASSERT_TRUE(odx_link_throttle_div(&lnk) >= 2U);
    ctx.force_tx_rc = 0;
    TEST_ASSERT_TRUE(odx_link_next_wait(&lnk, 510U) != ODX_WAIT_FOREVER);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_bind_sink(&lnk, 102U, "blb", ODX_RW, cg_chunk, cg_commit, cg_abort, &ctx));
    lnk.rx_xfer.active = true;
    lnk.rx_xfer.is_blob_sink = true;
    lnk.rx_xfer.entry_id = 102U;
    odx_link_on_disconnect(&lnk);
    TEST_ASSERT_EQUAL_UINT32(1U, ctx.abort_cnt);
    TEST_ASSERT_TRUE(odx_link_throttle_div(&lnk) == 1U);

    uint8_t rb[16];
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_buf_bind(&lnk, 103U, "buf", rb, sizeof(rb), 0U, cg_ready, &ctx));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL,
                            odx_buf_bind(&lnk, 104U, "buf2", rb, sizeof(rb), ODX_RW, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL,
                            odx_buf_bind(&lnk, 103U, "dup", rb, sizeof(rb), ODX_RW, NULL, NULL));
}

void test_xfer_blob_tx_failures_and_rx_guards(void) {
    core_g_ctx_t ctx = {0};
    const odx_pipe_io_t pio = {cg_pipe_send, cg_tick, NULL};
    odx_link_t lnk;
    odx_link_cfg_t cfg;
    odx_link_entry_t ents[4];
    uint8_t ptx[256], prx[256], rxbuf[32], txdata[128];

    odx_link_cfg_init(&cfg, 2U, 20U);
    cfg.pipe_max_frame = 128U;
    cfg.pipe_io = &pio;
    cfg.pipe_io_ctx = &ctx;
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.entries = ents;
    cfg.entries_cap = 4U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_buf_bind(&lnk, 100U, "rwbuf", rxbuf, sizeof(rxbuf), ODX_RW, cg_ready, &ctx));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_buf_bind(&lnk, 101U, "robuf", rxbuf, sizeof(rxbuf), ODX_RO, cg_ready, &ctx));
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_blob_bind_sink(&lnk, 102U, "sink", ODX_RW, cg_chunk, cg_commit, cg_abort, &ctx));
    uint32_t param = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_u32(&lnk, 103U, "par", &param, ODX_RW));

    memset(txdata, 0x5A, sizeof(txdata));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_send_buf(NULL, 100U, txdata, 10U, 0U, cg_done, &ctx));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_send_buf_reader(NULL, 100U, 10U, cg_reader, &ctx, 0U, cg_done, &ctx));

    ctx.force_tx_rc = ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_send_buf_reader(&lnk, 100U, 96U, cg_reader, &ctx, 0U, cg_done, &ctx));

    ctx.force_tx_rc = 0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&lnk, 100U, txdata, sizeof(txdata), 0U, cg_done, &ctx));
    uint8_t af[96], bad_ack[2] = {0, 1};
    odx_hdr_t ah;
    memset(&ah, 0, sizeof(ah));
    ah.magic = ODX_FRAME_MAGIC;
    ah.proto_ver = ODX_PROTO_VERSION;
    ah.msg_type = ODX_MSG_ACK;
    ah.flags = ODX_FLAG_IS_RESPONSE;
    ah.node_id = 3U;
    ah.boot_id = 99U;
    ah.seq_or_req_id = lnk.tx_xfer.req_id;
    ah.payload_len = 2U;
    uint16_t alen = 0U;
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, sizeof(af), &ah, bad_ack, af, sizeof(af), &alen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, af, alen));
    odx_link_on_disconnect(&lnk);
}

static void cg_on_stream_cb(void *c, uint16_t id, uint32_t tick, const odx_link_val_t *v) {
    (void)id;
    (void)tick;
    (void)v;
    ((core_g_ctx_t *)c)->ready_cnt++;
}
static void cg_on_log_cb(void *c, odx_log_level_t lvl, uint32_t tick, const char *msg) {
    (void)lvl;
    (void)tick;
    (void)msg;
    ((core_g_ctx_t *)c)->abort_cnt++;
}

static uint32_t cg_dgram_seq = 1U;

static void cg_feed_dgram_batch(odx_link_t *dst, uint16_t schema, uint32_t tick, uint16_t rec_sz, const uint8_t *rec) {
    uint8_t pl[96];
    odx_le_write_u16(&pl[0], rec_sz);
    odx_le_write_u16(&pl[2], 1U);
    odx_le_write_u16(&pl[4], 0U);
    odx_le_write_u16(&pl[6], 0U);
    odx_le_write_u32(&pl[8], tick);
    if ((rec != NULL) && (rec_sz > 0U) && (rec_sz <= 64U)) { memcpy(&pl[12], rec, rec_sz); }
    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = ODX_PROTO_VERSION;
    h.msg_type = ODX_MSG_TELEMETRY_BATCH;
    h.node_id = 7U;
    h.boot_id = 11U;
    h.seq_or_req_id = cg_dgram_seq++;
    h.tick_ms = tick;
    h.schema_or_cmd = schema;
    h.payload_len = (uint16_t)(12U + rec_sz);
    uint8_t wire[160];
    uint16_t wlen = 0U;
    if (odx_frame_encode(ODX_CHANNEL_DGRAM, sizeof(wire), &h, pl, wire, sizeof(wire), &wlen, NULL) == ODX_OK) {
        (void)odx_link_feed_dgram(dst, wire, wlen, tick);
    }
}

static void test_stream_cache_logs_and_rx_guards(void) {
    core_g_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    uint8_t dtx[128], prx[256], ptx[256];
    odx_link_entry_t ents[6];
    odx_link_rx_sample_t rxc[3];
    odx_pipe_io_t pio = {cg_pipe_send, cg_tick, NULL};
    odx_dgram_io_t dio = {cg_dgram_send, cg_tick, NULL};
    odx_link_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_stream = cg_on_stream_cb;
    cbs.on_log = cg_on_log_cb;

    odx_link_cfg_t cfg;
    odx_link_cfg_init(&cfg, 1U, 5U);
    cfg.pipe_max_frame = 128U;
    cfg.dgram_max_frame = 128U;
    cfg.pipe_io = &pio;
    cfg.pipe_io_ctx = &ctx;
    cfg.dgram_io = &dio;
    cfg.dgram_io_ctx = &ctx;
    cfg.dgram_tx_buf = dtx;
    cfg.dgram_tx_buf_cap = sizeof(dtx);
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.entries = ents;
    cfg.entries_cap = 6U;
    cfg.rx_cache = rxc;
    cfg.rx_cache_cap = 3U;
    cfg.callbacks = &cbs;
    cfg.app_ctx = &ctx;
    cfg.transport_caps = ODX_TRANSPORT_CAP_RELIABLE_PIPE;

    odx_link_t lnk;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    float rx_f = 0.0F;
    uint32_t rx_u = 0U;
    uint32_t tx_u = 9U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_f32(&lnk, 20U, "rxf", &rx_f));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_u32(&lnk, 21U, "rxu", &rx_u));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex_u32(&lnk, 22U, "txr", &tx_u, 0U, 0U, ODX_LINK_RELIABLE));

    /* LRU cache eviction (3 slots) + stale sample + incompatible type + signed-to-unsigned fail/ok */
    uint8_t srec[12];
    memset(srec, 0, sizeof(srec));
    odx_le_write_u16(&srec[0], 10U);
    srec[2] = (uint8_t)ODX_VAL_I32;
    odx_le_write_i64(&srec[4], 1);
    cg_feed_dgram_batch(&lnk, ODX_LINK_SCHEMA_STREAM, 30U, 12U, srec);
    odx_le_write_u16(&srec[0], 11U);
    cg_feed_dgram_batch(&lnk, ODX_LINK_SCHEMA_STREAM, 10U, 12U, srec);
    odx_le_write_u16(&srec[0], 12U);
    cg_feed_dgram_batch(&lnk, ODX_LINK_SCHEMA_STREAM, 20U, 12U, srec);
    odx_le_write_u16(&srec[0], 13U);
    cg_feed_dgram_batch(&lnk, ODX_LINK_SCHEMA_STREAM, 40U, 12U, srec);
    odx_le_write_u16(&srec[0], 10U);
    cg_feed_dgram_batch(&lnk, ODX_LINK_SCHEMA_STREAM, 5U, 12U, srec);
    odx_le_write_u16(&srec[0], 20U);
    cg_feed_dgram_batch(&lnk, ODX_LINK_SCHEMA_STREAM, 45U, 12U, srec);
    odx_le_write_u16(&srec[0], 21U);
    odx_le_write_i64(&srec[4], -5);
    cg_feed_dgram_batch(&lnk, ODX_LINK_SCHEMA_STREAM, 46U, 12U, srec);
    odx_le_write_i64(&srec[4], 42);
    cg_feed_dgram_batch(&lnk, ODX_LINK_SCHEMA_STREAM, 47U, 12U, srec);
    TEST_ASSERT_EQUAL_UINT32(42U, rx_u);

    /* Malformed stream records: bad id, bad bool, i32 overflow, u32 overflow, f32 NaN, f64 NaN, unknown schema */
    odx_le_write_u16(&srec[0], 0U);
    cg_feed_dgram_batch(&lnk, ODX_LINK_SCHEMA_STREAM, 50U, 12U, srec);
    odx_le_write_u16(&srec[0], 30U);
    srec[2] = (uint8_t)ODX_VAL_BOOL;
    srec[4] = 2U;
    cg_feed_dgram_batch(&lnk, ODX_LINK_SCHEMA_STREAM, 51U, 12U, srec);
    srec[2] = (uint8_t)ODX_VAL_I32;
    odx_le_write_i64(&srec[4], (int64_t)INT32_MAX + 5LL);
    cg_feed_dgram_batch(&lnk, ODX_LINK_SCHEMA_STREAM, 52U, 12U, srec);
    srec[2] = (uint8_t)ODX_VAL_U32;
    odx_le_write_u64(&srec[4], (uint64_t)UINT32_MAX + 5ULL);
    cg_feed_dgram_batch(&lnk, ODX_LINK_SCHEMA_STREAM, 53U, 12U, srec);
    srec[2] = (uint8_t)ODX_VAL_F32;
    odx_le_write_u32(&srec[4], 0x7FC00000U);
    cg_feed_dgram_batch(&lnk, ODX_LINK_SCHEMA_STREAM, 54U, 12U, srec);
    srec[2] = (uint8_t)ODX_VAL_F64;
    odx_le_write_u64(&srec[4], 0x7FF8000000000000ULL);
    cg_feed_dgram_batch(&lnk, ODX_LINK_SCHEMA_STREAM, 55U, 12U, srec);
    cg_feed_dgram_batch(&lnk, 9999U, 56U, 4U, srec);

    /* Malformed logs + good log + reliable log send failure */
    uint8_t badlog1[1] = {0U};
    uint8_t badlog2[4] = {9U, 2U, 'o', 'k'};
    uint8_t badlog3[4] = {0U, 1U, 'o', 'k'};
    uint8_t badlog4[4] = {0U, 2U, 'a', 0U};
    uint8_t oklog[4] = {0U, 2U, 'h', 'i'};
    cg_feed_dgram_batch(&lnk, ODX_LINK_SCHEMA_LOG, 60U, sizeof(badlog1), badlog1);
    cg_feed_dgram_batch(&lnk, ODX_LINK_SCHEMA_LOG, 61U, sizeof(badlog2), badlog2);
    cg_feed_dgram_batch(&lnk, ODX_LINK_SCHEMA_LOG, 62U, sizeof(badlog3), badlog3);
    cg_feed_dgram_batch(&lnk, ODX_LINK_SCHEMA_LOG, 63U, sizeof(badlog4), badlog4);
    cg_feed_dgram_batch(&lnk, ODX_LINK_SCHEMA_LOG, 64U, sizeof(oklog), oklog);
    TEST_ASSERT_EQUAL_UINT32(1U, ctx.abort_cnt);

    /* Stream & log public guards + clockless + rx_cache==NULL stale test */
    odx_link_val_t v32 = {.type = (uint8_t)ODX_VAL_U32, .v.u32 = 7U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_val(&lnk, 22U, &v32, 70U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_val(&lnk, 999U, &v32, 71U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_flush(NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_log_at_n_qos(&lnk, (odx_log_level_t)9U, 0U, "x", 1U, 0));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_log_at_n_qos(&lnk, ODX_LOG_INFO, 0U, NULL, 1U, 0));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_log_at_n_qos(&lnk, ODX_LOG_INFO, 0U, "a\0b", 3U, 0));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_log_n_qos(&lnk, ODX_LOG_INFO, "a", 1U, ODX_QOS_RELIABLE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_log_n(&lnk, ODX_LOG_INFO, "", 0U));
    ctx.force_tx_rc = (int32_t)ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_link_log_n_qos(&lnk, ODX_LOG_WARN, "b", 1U, ODX_QOS_BEST_EFFORT));
    ctx.force_tx_rc = 0;
    lnk.cfg.rx_cache = NULL;
    lnk.cfg.rx_cache_cap = 0U;
    odx_le_write_u16(&srec[0], 21U);
    srec[2] = (uint8_t)ODX_VAL_I32;
    odx_le_write_i64(&srec[4], 12);
    cg_feed_dgram_batch(&lnk, ODX_LINK_SCHEMA_STREAM, 10U, 12U, srec);
}

static int32_t cg_reader_neg(void *c, uint32_t off, uint8_t *dst, uint16_t len) {
    (void)c;
    (void)off;
    (void)dst;
    (void)len;
    return (int32_t)ODX_ERR_IO;
}

static int32_t cg_reader_short(void *c, uint32_t off, uint8_t *dst, uint16_t len) {
    (void)c;
    (void)off;
    if (len > 0U) { dst[0] = 0x11U; }
    return (len > 1U) ? 1 : 0;
}

static bool cg_ready_false(void *c) {
    (void)c;
    return false;
}

static int32_t cg_tr_ok(void *c, const uint8_t *d, uint16_t n) {
    (void)c;
    (void)d;
    return (int32_t)n;
}

static void test_unified_clockless_select_peer_and_xfer_reader_errs(void) {
    core_g_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    uint8_t dtx[128], prx[256], ptx[256];
    odx_link_entry_t ents[4];
    odx_pipe_io_t pio = {cg_pipe_send, NULL, NULL};

    /* Unified mode invalid args: missing pipe_io, and bad dgram_max_frame */
    odx_link_cfg_t ucfg;
    odx_link_cfg_init(&ucfg, 1U, 2U);
    ucfg.pipe_max_frame = 128U;
    ucfg.dgram_max_frame = 128U;
    ucfg.pipe_rx_buf = prx;
    ucfg.pipe_rx_buf_cap = sizeof(prx);
    ucfg.pipe_tx_buf = ptx;
    ucfg.pipe_tx_buf_cap = sizeof(ptx);
    ucfg.dgram_tx_buf = dtx;
    ucfg.dgram_tx_buf_cap = sizeof(dtx);
    odx_link_t ulnk;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_init(&ulnk, &ucfg));
    ucfg.pipe_io = &pio;
    ucfg.pipe_io_ctx = &ctx;
    ucfg.dgram_max_frame = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_init(&ulnk, &ucfg));

    /* Clockless pipe + queued schema_req + single-frame reader errors + multi-chunk reader error */
    odx_link_cfg_init(&ucfg, 1U, 2U);
    ucfg.pipe_io = &pio;
    ucfg.pipe_io_ctx = &ctx;
    ucfg.pipe_max_frame = 96U;
    ucfg.dgram_max_frame = 96U;
    ucfg.pipe_rx_buf = prx;
    ucfg.pipe_rx_buf_cap = sizeof(prx);
    ucfg.pipe_tx_buf = ptx;
    ucfg.pipe_tx_buf_cap = sizeof(ptx);
    ucfg.dgram_tx_buf = dtx;
    ucfg.dgram_tx_buf_cap = sizeof(dtx);
    ucfg.entries = ents;
    ucfg.entries_cap = 4U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&ulnk, &ucfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_log_n_qos(&ulnk, ODX_LOG_INFO, "p", 1U, ODX_QOS_BEST_EFFORT));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_send_buf_reader(&ulnk, 1U, 10U, cg_reader_neg, &ctx, 0U, cg_done, &ctx));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INCOMPLETE,
                            odx_send_buf_reader(&ulnk, 1U, 10U, cg_reader_short, &ctx, 0U, cg_done, &ctx));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_hello_req_async(&ulnk, 50U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&ulnk, 100U));

    /* Long xfer chunk reader short fail */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf_reader(&ulnk, 1U, 140U, cg_reader_short, &ctx, 0U, cg_done, &ctx));
    odx_hdr_t ah;
    memset(&ah, 0, sizeof(ah));
    ah.magic = ODX_FRAME_MAGIC;
    ah.proto_ver = ODX_PROTO_VERSION;
    ah.msg_type = ODX_MSG_ACK;
    ah.flags = ODX_FLAG_IS_RESPONSE;
    ah.node_id = 3U;
    ah.boot_id = 9U;
    ah.seq_or_req_id = ulnk.tx_xfer.req_id;
    ah.payload_len = 4U;
    uint8_t ack4[4] = {0}, af[64];
    uint16_t alen = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_UNIFIED, sizeof(af), &ah, ack4, af, sizeof(af), &alen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&ulnk, af, alen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&ulnk, 101U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INCOMPLETE, ctx.xfer_done_st);

    /* select_peer dgram flush + dgram peer_changed + not-ready transport */
    odx_transport_t tr;
    memset(&tr, 0, sizeof(tr));
    tr.caps = ODX_TRANSPORT_CAP_RELIABLE_PIPE;
    tr.send_fast = cg_tr_ok;
    tr.send_reliable = cg_tr_ok;
    tr.is_ready = cg_ready_false;
    ucfg.transport = &tr;
    ucfg.transport_ctx = &ctx;
    ucfg.pipe_io = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&ulnk, &ucfg));
    odx_link_val_t v32 = {.type = (uint8_t)ODX_VAL_U32, .v.u32 = 1U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_val_qos(&ulnk, 5U, &v32, 10U, ODX_QOS_BEST_EFFORT));
    uint8_t srec[12] = {0};
    odx_le_write_u16(&srec[0], 5U);
    srec[2] = (uint8_t)ODX_VAL_U32;
    cg_feed_dgram_batch(&ulnk, ODX_LINK_SCHEMA_STREAM, 20U, 12U, srec);
    odx_link_select_peer(&ulnk, 9U);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_ctrl_deadband_throttle_and_cbor_errors);
    RUN_TEST(test_xfer_blob_tx_failures_and_rx_guards);
    RUN_TEST(test_stream_cache_logs_and_rx_guards);
    RUN_TEST(test_unified_clockless_select_peer_and_xfer_reader_errs);
    return UNITY_END();
}
