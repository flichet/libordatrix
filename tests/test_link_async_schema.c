/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "mock_io.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/ordatrix.h"

void setUp(void) {}

void tearDown(void) {}

static uint32_t g_now;

static int32_t g_dgram_rc;

static int32_t g_pipe_rc;

static uint32_t custom_tick(void *c) {
    (void)c;
    return g_now;
}

static int32_t custom_dgram(void *c, const uint8_t *f, uint16_t l) {
    (void)c;
    (void)f;
    return (g_dgram_rc < 0) ? g_dgram_rc : (int32_t)l;
}

static int32_t custom_pipe(void *c, const uint8_t *d, uint16_t l) {
    (void)c;
    (void)d;
    return (g_pipe_rc < 0) ? g_pipe_rc : (int32_t)l;
}

static void make_hdr(odx_hdr_t *h, uint8_t mt, uint32_t req, uint16_t sc, uint16_t len) {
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

static void test_async_poll_stream_proto_and_val_limits(void) {
    static uint8_t utx[ODX_DEFAULT_FRAME_SIZE], trx[4096], ttx[4096];
    static odx_link_entry_t ent[8];
    static odx_link_rx_sample_t rxc[4];
    odx_cbor_enc_t enc;
    g_now = 10U;
    g_dgram_rc = 0;
    g_pipe_rc = 0;
    /* DGRAM-RX-only link (send_dgram == NULL, pipe_io == NULL) + empty name + stream_bind_val
     * invalid args */
    odx_dgram_io_t urx_only_io = {NULL, NULL, NULL};
    odx_link_t l_rx;
    odx_link_cfg_t crx = {&urx_only_io, NULL, NULL, NULL, NULL, 0U,      NULL, 0U,         NULL,  0U, ent,  8U,
                          rxc,          4U,   NULL, NULL, 1U,   0x3333U, 2U,   0U,         0U,    0U, 500U, 0U,
                          0U,           0U,   0U,   0U,   0U,   NULL,    NULL, ODX_CRC32C, false, 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&l_rx, &crx));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&l_rx, 10U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_log_at(&l_rx, ODX_LOG_INFO, 10U, "x") == ODX_ERR_INVALID_ARG ? ODX_OK : 1);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_log(&l_rx, ODX_LOG_INFO, "x") == ODX_ERR_INVALID_ARG ? ODX_OK : 1);
    int32_t dummy = 0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i32(&l_rx, 2U, "", &dummy, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_val(&l_rx, 1U, "s", ODX_VAL_I32, NULL, 0U, true));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_bind_rx_i32(&l_rx, 1U, "s1", &dummy));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_i32(&l_rx, 2U, "s2", &dummy));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, odx_link_stream_last_i32(&l_rx, 2U, &dummy, NULL));
    rxc[0].valid = true;
    rxc[0].id = 9U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, odx_link_stream_last_i32(&l_rx, 2U, &dummy, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_stream_bind_val(&l_rx, 2U, "s2", ODX_VAL_I32, &dummy, 0U, true));
    /* Invalid DGRAM log/stream record shapes */
    odx_hdr_t uh_log;
    make_hdr(&uh_log, ODX_MSG_TELEMETRY_BATCH, 1U, ODX_LINK_SCHEMA_LOG, 1U);
    uint8_t bad_l[3] = {99U, 0U, 0U};
    l_rx.dgram_cbs.on_telemetry(&l_rx, &uh_log, NULL, 2U);
    l_rx.dgram_cbs.on_telemetry(&l_rx, &uh_log, bad_l, 1U);
    l_rx.dgram_cbs.on_telemetry(&l_rx, &uh_log, bad_l, 2U);
    odx_hdr_t uh_st;
    make_hdr(&uh_st, ODX_MSG_TELEMETRY_BATCH, 2U, ODX_LINK_SCHEMA_STREAM, 12U);
    uint8_t bad_st[12];
    memset(bad_st, 0, sizeof(bad_st));
    bad_st[2] = 99U;
    l_rx.dgram_cbs.on_telemetry(&l_rx, &uh_st, bad_st, 12U);
    /* Full link for poll errors, proto browse cursor/NAN/write-only, val limits & CBOR errors */
    odx_dgram_io_t uio_no_tick = {custom_dgram, NULL, NULL};
    odx_pipe_io_t tio = {custom_pipe, custom_tick, NULL};
    odx_link_t lp;
    odx_link_cfg_t cp = {&uio_no_tick, NULL, &tio, NULL, utx,        sizeof(utx), trx,  sizeof(trx), ttx,
                         sizeof(ttx),  ent,  12U,  rxc,  4U,         NULL,        NULL, 1U,          0x4444U,
                         2U,           0U,   0U,   0U,   500U,       0U,          20U,  200U,        500U,
                         10U,          30U,  NULL, NULL, ODX_CRC32C, false,       0U};
    static odx_link_entry_t ent12[12];
    cp.entries = ent12;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lp, &cp));
    int32_t pi32 = 10;
    uint32_t pu32 = 10U;
    int64_t pi64 = 10;
    uint64_t pu64 = 10U;
    float pf32 = 1.0f;
    double pf64 = 1.0;
    int32_t wo = 0;
    float nan_st = NAN;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_rx_i32(&lp, 1U, "rx1", &pi32));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i32(&lp, 1U, "wo1", &wo, ODX_LINK_WRITE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_f32(&lp, 2U, "st_nan", &nan_st, 10U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_i32(&lp, 3U, "pi32", &pi32, 0, 100, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_u32(&lp, 4U, "pu32", &pu32, 10U, 100U, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_i64(&lp, 5U, "pi64", &pi64, 0, 100, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_u64(&lp, 6U, "pu64", &pu64, 10U, 100U, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f32(&lp, 7U, "pf32", &pf32, 0.0f, 10.0f, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f64(&lp, 8U, "pf64", &pf64, 0.0, 10.0, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_f32(&lp, 9U, "p_nan", &nan_st, ODX_LINK_READ));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_i32(&lp, 10U, "st_p2", &pi32, 10U));

    TEST_ASSERT_NOT_NULL(odx_link_find_entry(&lp, 1U, ODX_LINK_KIND_PARAM));
    TEST_ASSERT_NULL(odx_link_find_entry(&lp, 1U, ODX_LINK_KIND_STREAM));

    /* log_at "" + log without get_tick_ms + stream_bool(false) + log send_dgram fail */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_log_at(&lp, ODX_LOG_WARN, 10U, ""));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_log(&lp, ODX_LOG_INFO, "a"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bool(&lp, 2U, false, 10U));
    g_dgram_rc = ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_link_log_at(&lp, ODX_LOG_ERROR, 10U, "x"));
    g_dgram_rc = 0;

    /* Proto browse: small cap, cursor > pub_count, write-only & NAN item, unknown schema 0 */
    uint8_t pb[512];
    uint16_t pbl = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL,
                            lp.pipe_cbs.on_schema_read(&lp, ODX_LINK_SYS_BROWSE_MASK, pb, &pbl));
    pbl = sizeof(pb);
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            lp.pipe_cbs.on_schema_read(&lp, (uint16_t)(ODX_LINK_SYS_BROWSE_MASK | 100U), pb, &pbl));
    pbl = sizeof(pb);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, lp.pipe_cbs.on_schema_read(&lp, ODX_LINK_SYS_BROWSE_MASK, pb, &pbl));
    pbl = sizeof(pb);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, lp.pipe_cbs.on_schema_read(&lp, 0U, pb, &pbl));

    /* Val convert + limits (< min & > max) + invalid CBOR float/unsupported */
    odx_link_val_t vsrc = {0}, vdst = {0};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_val_convert(&vsrc, ODX_VAL_NONE, &vdst));
    vsrc.type = ODX_VAL_F64;
    vsrc.v.f64 = NAN;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_link_val_convert(&vsrc, ODX_VAL_I32, &vdst));

    const uint16_t lim_ids[6] = {3U, 4U, 5U, 6U, 7U, 8U};
    const int64_t lo_v[4] = {-1, 5, -1, 5};
    const int64_t hi_v[4] = {101, 101, 101, 101};
    for (int k = 0; k < 4; ++k) {
        odx_cbor_enc_t e2;
        uint8_t b2[32];
        odx_cbor_enc_init(&e2, b2, sizeof(b2));
        odx_cbor_enc_map(&e2, 2U);
        odx_cbor_enc_cstr(&e2, "id");
        odx_cbor_enc_uint(&e2, lim_ids[k]);
        odx_cbor_enc_cstr(&e2, "val");
        if (lo_v[k] < 0) {
            odx_cbor_enc_int(&e2, lo_v[k]);
        } else {
            odx_cbor_enc_uint(&e2, (uint64_t)lo_v[k]);
        }
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, lp.pipe_cbs.on_cmd_exec(&lp, ODX_LINK_SYS_PARAM_WRITE, b2,
                                                                              (uint16_t)odx_cbor_enc_size(&e2)));
        odx_cbor_enc_init(&e2, b2, sizeof(b2));
        odx_cbor_enc_map(&e2, 2U);
        odx_cbor_enc_cstr(&e2, "id");
        odx_cbor_enc_uint(&e2, lim_ids[k]);
        odx_cbor_enc_cstr(&e2, "val");
        odx_cbor_enc_uint(&e2, (uint64_t)hi_v[k]);
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, lp.pipe_cbs.on_cmd_exec(&lp, ODX_LINK_SYS_PARAM_WRITE, b2,
                                                                              (uint16_t)odx_cbor_enc_size(&e2)));
    }
    const double fl_bad[4] = {-1.0, 11.0, -1.0, 11.0};
    for (int k = 0; k < 4; ++k) {
        odx_cbor_enc_t e2;
        uint8_t b2[32];
        odx_cbor_enc_init(&e2, b2, sizeof(b2));
        odx_cbor_enc_map(&e2, 2U);
        odx_cbor_enc_cstr(&e2, "id");
        odx_cbor_enc_uint(&e2, lim_ids[4 + (k / 2)]);
        odx_cbor_enc_cstr(&e2, "val");
        if (k < 2) {
            odx_cbor_enc_f32(&e2, (float)fl_bad[k]);
        } else {
            odx_cbor_enc_f64(&e2, fl_bad[k]);
        }
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, lp.pipe_cbs.on_cmd_exec(&lp, ODX_LINK_SYS_PARAM_WRITE, b2,
                                                                              (uint16_t)odx_cbor_enc_size(&e2)));
    }
    /* Bad float/bool CBOR into PARAM_WRITE & schema_read NAN param 9 */
    pbl = sizeof(pb);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, lp.pipe_cbs.on_schema_read(&lp, 9U, pb, &pbl));
    odx_cbor_enc_init(&enc, pb, sizeof(pb));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 7U);
    odx_cbor_enc_cstr(&enc, "val");
    odx_cbor_enc_cstr(&enc, "badf");
    TEST_ASSERT_NOT_EQUAL_INT32(
        ODX_OK, lp.pipe_cbs.on_cmd_exec(&lp, ODX_LINK_SYS_PARAM_WRITE, pb, (uint16_t)odx_cbor_enc_size(&enc)));

    /* Combined poll error accumulation: NAN periodic + batch overflow mid-loop + watchdog + PIPE IO
     * + pending schema timeout */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lp, 10U)); /* nan_st is NAN during periodic read */
    nan_st = 2.0f;
    for (int k = 0; k < 87; ++k) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_f32(&lp, 2U, 1.0f, 10U));
    }
    uint8_t uf[ODX_DEFAULT_FRAME_SIZE];
    uint16_t ufl = 0U;
    uint8_t pl24[24];
    odx_le_write_u16(&pl24[0], 12U);
    odx_le_write_u16(&pl24[2], 1U);
    odx_le_write_u32(&pl24[4], 0U);
    odx_le_write_u32(&pl24[8], 10U);
    odx_le_write_u16(&pl24[12], 1U);
    pl24[14] = ODX_VAL_I32;
    pl24[15] = 0U;
    odx_le_write_i64(&pl24[16], 3);
    odx_hdr_t uh2;
    make_hdr(&uh2, ODX_MSG_TELEMETRY_BATCH, 1U, ODX_LINK_SCHEMA_STREAM, 24U);
    uh2.tick_ms = 10U;
    odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &uh2, pl24, uf, sizeof(uf), &ufl, NULL);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_dgram(&lp, uf, ufl, 10U));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_hello_req_async(&lp, 10U, NULL, NULL));
    lp.session.pending_req.req_id ^= 1U;
    g_dgram_rc = ODX_ERR_IO;
    g_pipe_rc = ODX_ERR_IO;
    g_now = 50U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_link_poll(&lp, 50U));
    /* Also check dgram_flush_interval_ms > 0 with periodic stream + dgram_tx_poll error while res
     * == ODX_OK */
    cp.dgram_flush_interval_ms = 5U;
    g_dgram_rc = 0;
    g_pipe_rc = 0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lp, &cp));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_i32(&lp, 10U, "st_p2", &pi32, 10U));
    g_dgram_rc = ODX_ERR_IO;
    g_now = 100U;
    lp.dgram_tx.batch_start_ms = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_link_poll(&lp, 100U));
}

static void on_pg_noop(void *c, odx_status_t st, uint16_t id, const odx_link_val_t *v) {
    (void)c;
    (void)st;
    (void)id;
    (void)v;
}
static void on_hl_noop(void *c, odx_status_t st, const odx_link_hello_info_t *info) {
    (void)c;
    (void)st;
    (void)info;
}
static void on_br_noop(void *c, odx_status_t st, uint16_t tot, uint16_t nxt) {
    (void)c;
    (void)st;
    (void)tot;
    (void)nxt;
}
static void on_en_noop(void *c, odx_status_t st, uint16_t eid, const char *tn, size_t cnt, uint8_t trunc) {
    (void)c;
    (void)st;
    (void)eid;
    (void)tn;
    (void)cnt;
    (void)trunc;
}

static void test_proto_cbor_budget_client_resp_and_event_retry_exhaust(void) {
    static uint8_t utx[256], trx[1024], ttx[1024];
    static odx_link_entry_t ent[6];
    g_now = 10U;
    g_dgram_rc = 0;
    g_pipe_rc = 0;
    odx_dgram_io_t dio_noclk = {custom_dgram, NULL, NULL};
    odx_pipe_io_t pio_clk = {custom_pipe, custom_tick, NULL};
    odx_link_cfg_t cp;
    odx_link_cfg_init(&cp, 1U, 0x10U);
    cp.dgram_io = &dio_noclk;
    cp.dgram_tx_buf = utx;
    cp.dgram_tx_buf_cap = sizeof(utx);
    cp.pipe_io = &pio_clk;
    cp.pipe_rx_buf = trx;
    cp.pipe_rx_buf_cap = sizeof(trx);
    cp.pipe_tx_buf = ttx;
    cp.pipe_tx_buf_cap = sizeof(ttx);
    cp.pipe_max_frame = 256U;
    cp.dgram_max_frame = 256U;
    cp.pipe_req_timeout_ms = 5U;
    cp.entries = ent;
    cp.entries_cap = 6U;

    odx_link_t lp;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lp, &cp));
    uint32_t uval = 7U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_u32(&lp, 100U, "pname", &uval, 0U, 999U, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_u32(&lp, 101U, "wo", &uval, ODX_LINK_WRITE));
    static const odx_enum_item_t ei[2] = {{1, "ONE"}, {2, "TWO"}};
    static const odx_enum_desc_t ed = {"MyEnum", ei, 2U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_set_enum(&lp, 100U, ODX_LINK_KIND_PARAM, &ed, 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_set_unit(&lp, 100U, ODX_UNIT_VOLT, -3));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex_u32(&lp, 102U, "s_ro", &uval, 0U, 50U, ODX_RO));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex_u32(&lp, 103U, "s_rw", &uval, 50U, 50U, ODX_RW));

    /* Sweep small output buffer lengths on schema reads -> covers mid-encode CBOR overflow checks */
    uint8_t sb[128];
    uint16_t slen;
    for (uint16_t sz = 0U; sz <= 96U; sz += 2U) {
        slen = sz;
        (void)lp.pipe_cbs.on_schema_read(&lp, ODX_LINK_SYS_HELLO, sb, &slen);
        slen = sz;
        (void)lp.pipe_cbs.on_schema_read(&lp, ODX_LINK_SYS_BROWSE_MASK, sb, &slen);
        slen = sz;
        (void)lp.pipe_cbs.on_schema_read(&lp, (uint16_t)(ODX_LINK_SYS_ENUM_BASE + 1U), sb, &slen);
        slen = sz;
        (void)lp.pipe_cbs.on_schema_read(&lp, 100U, sb, &slen);
    }
    slen = sizeof(sb);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, lp.pipe_cbs.on_schema_read(&lp, 101U, sb, &slen));
    slen = sizeof(sb);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, lp.pipe_cbs.on_schema_read(&lp, 0x4001U, sb, &slen));

    /* Clocked pipe fallback in log_n_qos (dio has no clock, pio has clock) + reliable retry exhaustion */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_log_n_qos(&lp, ODX_LOG_WARN, "k", 1U, ODX_QOS_BEST_EFFORT));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_log_n_qos(&lp, ODX_LOG_WARN, "r", 1U, ODX_QOS_RELIABLE));
    for (uint32_t k = 0U; k <= (uint32_t)ODX_LINK_EVENT_MAX_RETRIES + 1U; ++k) {
        g_now += 10U;
        if (k == 1U) { g_pipe_rc = ODX_ERR_TX_BUSY; }
        (void)odx_link_poll(&lp, g_now);
        g_pipe_rc = 0;
    }

    /* odx_link_client schema/response guards & NACK status decoding + param_get errors */
    odx_hdr_t rh;
    make_hdr(&rh, ODX_MSG_SCHEMA_RESP, 1U, 100U, 0U);
    lp.pipe_cbs.on_schema_resp(NULL, &rh, NULL, 0U);
    lp.pipe_cbs.on_response(NULL, &rh, NULL, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&lp, 100U, 0U, on_pg_noop, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_link_param_get_async(&lp, 100U, 0U, on_pg_noop, NULL));
    uint32_t rq = lp.pending_schema_req_id;
    /* Feed bogus PARAM_GET payloads: bad schema, bad map, duplicate id, missing keys, wrong id */
    make_hdr(&rh, ODX_MSG_SCHEMA_RESP, rq, 101U, 0U);
    lp.pipe_cbs.on_schema_resp(&lp, &rh, sb, 0U);
    lp.session.pending_req.active = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&lp, 100U, 0U, NULL, NULL));
    rq = lp.pending_schema_req_id;
    uint8_t pg_dup[16] = {0xA2U, 0x62U, 'i', 'd', 0x18U, 100U, 0x62U, 'i', 'd', 0x18U, 100U};
    make_hdr(&rh, ODX_MSG_SCHEMA_RESP, rq, 100U, sizeof(pg_dup));
    lp.pipe_cbs.on_schema_resp(&lp, &rh, pg_dup, sizeof(pg_dup));
    lp.session.pending_req.active = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&lp, 100U, 0U, on_pg_noop, NULL));
    rq = lp.pending_schema_req_id;
    uint8_t pg_wrong[16] = {0xA2U, 0x62U, 'i', 'd', 0x18U, 99U, 0x63U, 'v', 'a', 'l', 0x01U};
    make_hdr(&rh, ODX_MSG_SCHEMA_RESP, rq, 100U, 11U);
    lp.pipe_cbs.on_schema_resp(&lp, &rh, pg_wrong, 11U);
    lp.session.pending_req.active = false;

    /* NACK response codes (raw > 0, raw < 0, raw == 0) and non-NACK */
    int32_t ncodes[3] = {5, (int32_t)ODX_ERR_SCHEMA_UNKNOWN, 0};
    for (int k = 0; k < 3; ++k) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_enum_get_async(&lp, 1U, 0U, NULL, on_en_noop, NULL));
        uint8_t np[8];
        odx_le_write_u32(&np[0], 1U);
        odx_le_write_i32(&np[4], ncodes[k]);
        make_hdr(&rh, ODX_MSG_NACK, lp.pending_schema_req_id, 0U, sizeof(np));
        lp.pipe_cbs.on_response(&lp, &rh, np, sizeof(np));
        lp.session.pending_req.active = false;
    }
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&lp, 0U, 0U, NULL, on_br_noop, NULL));
    make_hdr(&rh, ODX_MSG_ACK, lp.pending_schema_req_id, 0U, 0U);
    lp.pipe_cbs.on_response(&lp, &rh, NULL, 0U);
    lp.session.pending_req.active = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_hello_req_async(&lp, 0U, on_hl_noop, NULL));
    uint8_t bad_hl[4] = {0xFFU, 0xFFU, 0x00U, 0x00U};
    make_hdr(&rh, ODX_MSG_SCHEMA_RESP, lp.pending_schema_req_id, ODX_LINK_SYS_HELLO, sizeof(bad_hl));
    lp.pipe_cbs.on_schema_resp(&lp, &rh, bad_hl, sizeof(bad_hl));
    lp.session.pending_req.active = false;

    /* STREAM_CFG errors: RO stream, period < min_period_ms, duplicate rx_lost, trailing CBOR */
    uint8_t c1[20];
    odx_cbor_enc_t e;
    odx_cbor_enc_init(&e, c1, sizeof(c1));
    (void)odx_cbor_enc_map(&e, 2U);
    (void)odx_cbor_enc_cstr(&e, "id");
    (void)odx_cbor_enc_uint(&e, 102U);
    (void)odx_cbor_enc_cstr(&e, "period");
    (void)odx_cbor_enc_uint(&e, 60U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_READ_ONLY,
                            lp.pipe_cbs.on_cmd_exec(&lp, ODX_LINK_SYS_STREAM_CFG, c1, (uint16_t)odx_cbor_enc_size(&e)));
    odx_cbor_enc_init(&e, c1, sizeof(c1));
    (void)odx_cbor_enc_map(&e, 2U);
    (void)odx_cbor_enc_cstr(&e, "id");
    (void)odx_cbor_enc_uint(&e, 103U);
    (void)odx_cbor_enc_cstr(&e, "period");
    (void)odx_cbor_enc_uint(&e, 10U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE,
                            lp.pipe_cbs.on_cmd_exec(&lp, ODX_LINK_SYS_STREAM_CFG, c1, (uint16_t)odx_cbor_enc_size(&e)));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_async_poll_stream_proto_and_val_limits);
    RUN_TEST(test_proto_cbor_budget_client_resp_and_event_retry_exhaust);
    return UNITY_END();
}
