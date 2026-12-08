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

static bool g_fail_pipe5 = false;

static int32_t pipe5_fail_switch(void *c, const uint8_t *d, uint16_t l) {
    (void)c;
    (void)d;
    return g_fail_pipe5 ? (int32_t)ODX_ERR_IO : (int32_t)l;
}

typedef struct {
    odx_link_t *lnk;
    odx_link_cfg_t *cfg;
    uint32_t calls;
    int32_t send_rc;
    int fail_after;
    bool relaunch_single;
    bool relaunch_long;
} lm5_re_t;

static int32_t pipe5_lm(void *c, const uint8_t *d, uint16_t l) {
    (void)d;
    lm5_re_t *r = (lm5_re_t *)c;
    if (r->fail_after >= 0) {
        if (r->fail_after == 0) { return r->send_rc; }
        r->fail_after--;
    }
    return (int32_t)l;
}

static uint32_t tick5_lm(void *c) {
    (void)c;
    return g_now5;
}

static void done5_re(void *c, const odx_cmd_result_t *res) {
    (void)res;
    lm5_re_t *r = (lm5_re_t *)c;
    r->calls++;
    static const uint8_t p2[2] = {1U, 2U};
    if (r->relaunch_single) {
        r->relaunch_single = false;
        (void)odx_link_init(r->lnk, r->cfg);
        r->lnk->session.next_req_id += 10U;
        (void)odx_send_buf(r->lnk, 1U, p2, 2U, ODX_QOS_BULK, done5_re, r);
        (void)odx_send_buf(r->lnk, 1U, p2, 2U, ODX_QOS_BULK, done5_re, r);
    } else if (r->relaunch_long) {
        r->relaunch_long = false;
        (void)odx_link_init(r->lnk, r->cfg);
        r->lnk->next_xfer_id += 10U;
        static uint8_t big400[400];
        (void)odx_send_buf(r->lnk, 1U, big400, sizeof(big400), ODX_QOS_BULK, done5_re, r);
    }
}

static int32_t rdr5_lm(void *c, uint32_t off, uint8_t *dst, uint16_t len) {
    (void)c;
    (void)off;
    memset(dst, 0x33, len);
    return (int32_t)len;
}

static void abort5_sink(void *c, uint16_t id, odx_status_t st) {
    (void)c;
    (void)id;
    (void)st;
}

static odx_status_t chunk5_sink(void *c, uint16_t id, uint32_t off, const uint8_t *d, uint16_t l) {
    (void)c;
    (void)id;
    (void)off;
    (void)d;
    (void)l;
    return ODX_OK;
}

static bool lm5_not_ready(void *c) {
    (void)c;
    return false;
}

static void test_limits_rx_cache_eviction_and_poll_timeout(void) {
    static uint8_t utx[ODX_DEFAULT_FRAME_SIZE], trx[4096], ttx[4096];
    static odx_link_entry_t ent[4];
    static odx_link_rx_sample_t rxc[2];
    odx_dgram_io_t uio = {dgram5, tick5, NULL};
    odx_pipe_io_t tio = {pipe5_fail_switch, tick5, NULL};
    odx_link_t l;
    odx_link_val_t dummy;
    dummy.type = ODX_VAL_I32;
    dummy.v.i32 = 1;

    /* 1. rx_cache non-NULL with rx_cache_cap == 0 + NULL/bad-id/old-tick rx stream */
    g_now5 = 10U;
    g_fail_pipe5 = false;
    odx_link_cfg_t c0 = {&uio, NULL, &tio, NULL, utx, sizeof(utx), trx,  sizeof(trx), ttx,   sizeof(ttx), ent,  4U,
                         rxc,  0U,   NULL, NULL, 1U,  0x301U,      2U,   0U,          0U,    0U,          500U, 0U,
                         0U,   200U, 500U, 0U,   0U,  NULL,        NULL, ODX_CRC32C,  false, 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&l, &c0));
    int32_t rxv = 0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_val(&l, 10U, "srx", ODX_VAL_I32, &rxv, 0U, true));
    odx_hdr_t h;
    uint8_t srec[12];
    memset(srec, 0, sizeof(srec));
    hdr5(&h, ODX_MSG_TELEMETRY_BATCH, 1U, ODX_LINK_SCHEMA_STREAM, 12U);
    l.dgram_cbs.on_telemetry(&l, &h, NULL, 12U); /* rec == NULL */
    odx_le_write_u16(&srec[0], 0x8000U);
    srec[2] = (uint8_t)ODX_VAL_I32;
    l.dgram_cbs.on_telemetry(&l, &h, srec, 12U); /* id > ODX_LINK_MAX_USER_ID */
    odx_le_write_u16(&srec[0], 10U);
    odx_le_write_i64(&srec[4], 111LL);
    h.tick_ms = 200U;
    l.dgram_cbs.on_telemetry(&l, &h, srec, 12U);
    TEST_ASSERT_EQUAL_INT32(111, rxv);
    odx_le_write_i64(&srec[4], 222LL);
    h.tick_ms = 100U; /* older than last_tx_ms (200U) while rx_cache_cap == 0 */
    l.dgram_cbs.on_telemetry(&l, &h, srec, 12U);
    TEST_ASSERT_EQUAL_INT32(111, rxv);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_val(&l, 10U, NULL, 1U));
    (void)dummy;

    /* 2. rx_cache eviction when slot_idx tick_ms is already older than sibling */
    c0.rx_cache_cap = 2U;
    c0.pipe_hb_interval_ms = 40U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&l, &c0));
    int32_t p1 = 1;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i32(&l, 1U, "p1", &p1, ODX_ACCESS_RW));
    odx_le_write_u16(&srec[0], 10U);
    h.tick_ms = 100U;
    l.dgram_cbs.on_telemetry(&l, &h, srec, 12U);
    odx_le_write_u16(&srec[0], 11U);
    h.tick_ms = 200U;
    l.dgram_cbs.on_telemetry(&l, &h, srec, 12U);
    odx_le_write_u16(&srec[0], 12U);
    h.tick_ms = 300U;
    l.dgram_cbs.on_telemetry(&l, &h, srec, 12U);

    /* 3. EOF after "val" key triggers odx_cbor_dec_peek_type failure inside decode_cbor */
    uint8_t trunc_param[] = {0xA2U, 0x62U, 'i', 'd', 0x01U, 0x63U, 'v', 'a', 'l'};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_SYNTAX, l.pipe_cbs.on_cmd_exec(&l, ODX_LINK_SYS_PARAM_WRITE, trunc_param,
                                                                        (uint16_t)sizeof(trunc_param)));

    /* 4. Simultaneous txn timeout + heartbeat tx failure -> hits session_poll (ret != ODX_OK) ? ret
     * : st */
    uint32_t req_id = 0U;
    g_now5 = 10U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&l.session, 10U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec(&l.session, 1U, NULL, 0U, 30U, NULL, NULL, &req_id));
    g_fail_pipe5 = true;
    g_now5 = 100U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_session_poll(&l.session, 100U));
    g_fail_pipe5 = false;
}

static void test_xfer_ctrl_and_session_edge_clauses(void) {
    static uint8_t trx[512], ttx[512];
    static odx_link_entry_t ent[4];
    odx_link_t l;
    odx_link_cfg_t c;
    lm5_re_t rctx = {&l, &c, 0U, (int32_t)ODX_ERR_IO, -1, false, false};
    odx_pipe_io_t pio = {pipe5_lm, tick5_lm, NULL};
    odx_link_cfg_init(&c, 1U, 10U);
    c.pipe_io = &pio;
    c.pipe_io_ctx = &rctx;
    c.pipe_rx_buf = trx;
    c.pipe_rx_buf_cap = sizeof(trx);
    c.pipe_tx_buf = ttx;
    c.pipe_tx_buf_cap = sizeof(ttx);
    c.pipe_max_frame = 256U;
    c.entries = ent;
    c.entries_cap = 4U;
    c.pipe_req_timeout_ms = 50U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&l, &c));

    /* Multi-slot expiration where slot 0 re-inits & refills slots (covers pending_singles req_id !=
     * snap_req) */
    g_now5 = 10U;
    static const uint8_t p4[4] = {1U, 2U, 3U, 4U};
    static uint8_t big400[400];
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&l, 1U, p4, 4U, ODX_QOS_BULK, done5_re, &rctx));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&l, 1U, p4, 4U, ODX_QOS_BULK, done5_re, &rctx));
    rctx.relaunch_single = true;
    g_now5 = 200U;
    (void)odx_link_poll(&l, 200U);
    rctx.relaunch_single = true;
    odx_link_on_disconnect(&l);

    /* Xfer poll chunk/finish IO failure & req_id mismatch on abort + active blob_sink abort
     * callback */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&l, &c));
    l.circuit_tripped = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf_reader(&l, 1U, 400U, rdr5_lm, NULL, ODX_QOS_BULK, done5_re, &rctx));
    l.tx_xfer.wait_start_ack = false;
    rctx.fail_after = 0;
    rctx.send_rc = (int32_t)ODX_ERR_IO;
    (void)odx_link_poll(&l, 210U); /* BLOB_CHUNK IO failure aborts tx_xfer */
    rctx.fail_after = -1;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf_reader(&l, 1U, 400U, rdr5_lm, NULL, ODX_QOS_BULK, done5_re, &rctx));
    l.tx_xfer.wait_start_ack = false;
    l.tx_xfer.offset = 400U;
    rctx.fail_after = 0;
    (void)odx_link_poll(&l, 220U); /* BLOB_FINISH IO failure aborts tx_xfer */
    rctx.fail_after = -1;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&l, 1U, big400, sizeof(big400), ODX_QOS_BULK, done5_re, &rctx));
    odx_hdr_t ah = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_ACK, 2U, ODX_FLAG_IS_RESPONSE, 10U, l.tx_xfer.req_id, 0U, 1U, 0U};
    uint8_t afr[64];
    uint16_t afl = 0U;
    l.tx_xfer.wait_start_ack = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 256U, &ah, NULL, afr, sizeof(afr), &afl, NULL));
    (void)odx_link_feed_bytes(&l, afr, afl); /* !wait_finish_ack */

    /* Ctrl: deadband + STREAM_CFG CBOR missing fields & min_period clamp + on_blob_abort +
     * next_wait rx_count */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&l, &c));
    double dv = 10.0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex_f64(&l, 20U, "dv", &dv, 60U, 50U, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_set_deadband(&l, 20U, 2.0, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_set_period(&l, 20U, 60U, 50U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_bind_sink(&l, 21U, "sk", ODX_RW, chunk5_sink, NULL, abort5_sink, NULL));
    l.rx_xfer.active = true;
    l.rx_xfer.is_blob_sink = true;
    l.rx_xfer.entry_id = 21U;
    uint8_t scb[48];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, scb, sizeof(scb));
    (void)odx_cbor_enc_map(&enc, 2U);
    (void)odx_cbor_enc_cstr(&enc, "id");
    (void)odx_cbor_enc_uint(&enc, 20U);
    (void)odx_cbor_enc_cstr(&enc, "period");
    (void)odx_cbor_enc_uint(&enc, 5U);
    (void)l.pipe_cbs.on_cmd_exec(&l, ODX_LINK_SYS_STREAM_CFG, scb, (uint16_t)odx_cbor_enc_size(&enc));
    odx_cbor_enc_init(&enc, scb, sizeof(scb));
    (void)odx_cbor_enc_map(&enc, 2U);
    (void)odx_cbor_enc_cstr(&enc, "id");
    (void)odx_cbor_enc_uint(&enc, 20U);
    (void)odx_cbor_enc_cstr(&enc, "rx_lost");
    (void)odx_cbor_enc_uint(&enc, 1U);
    (void)l.pipe_cbs.on_cmd_exec(&l, ODX_LINK_SYS_STREAM_CFG, scb, (uint16_t)odx_cbor_enc_size(&enc));
    l.session.rx_count = 3U;
    l.session.rx_assembly_timeout_ms = 50U;
    (void)odx_link_next_wait(&l, 250U);
    odx_link_on_disconnect(&l);

    /* Session: HB ACK TX failure (tx_buf full) + reserve tail_free < min_len wrap */
    l.session.tx_flushing = true;
    l.session.tx_off = 0U;
    l.session.tx_count = sizeof(ttx);
    uint8_t hb[32];
    uint16_t hbl = 0U;
    odx_hdr_t hh = {ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_HEARTBEAT, 2U, 0U, 10U, 1U, 0U, 0U, 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 256U, &hh, NULL, hb, sizeof(hb), &hbl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&l.session, hb, hbl));
    l.session.tx_flushing = false;
    l.session.tx_off = sizeof(ttx) - 10U;
    l.session.tx_count = 4U;
    (void)odx_session_send_cmd_exec(&l.session, 1U, p4, 4U, NULL);

    /* Xfer clock fallback (has_poll_clock=false, session.has_clock=true), tx_count/txn_busy poll
     * skip, deadband poll + next_wait */
    static uint8_t utx2[512];
    odx_dgram_io_t uio_nc = {dgram5, NULL, NULL};
    odx_pipe_io_t pio_nc = {pipe5_lm, NULL, NULL};
    c.dgram_io = &uio_nc;
    c.dgram_tx_buf = utx2;
    c.dgram_tx_buf_cap = sizeof(utx2);
    c.pipe_io = &pio_nc;
    rctx.fail_after = -1;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&l, &c));
    l.has_poll_clock = false;
    l.session.has_clock = true;
    l.session.last_poll_ms = 55U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&l, 1U, p4, 4U, ODX_QOS_BULK, done5_re, &rctx));
    double dv2 = 10.0;
    bool b2 = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex_f64(&l, 20U, "dv2", &dv2, 10U, 10U, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex_bool(&l, 22U, "b2", &b2, 10U, 10U, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_set_deadband(&l, 20U, 2.0, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_set_deadband(&l, 22U, 2.0, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&l, 20U));
    dv2 = 10.5;
    b2 = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&l, 40U)); /* deadband delta < 2.0 & bool !val_to_f64 */
    l.tx_xfer.active = true;
    l.tx_xfer.wait_start_ack = false;
    l.tx_xfer.wait_chunk_ack = false;
    l.tx_xfer.wait_finish_ack = false;
    l.tx_xfer.sent_ms = 40U;
    l.tx_xfer.timeout_ms = 1000U;
    l.circuit_tripped = false;
    l.session.tx_count = 1U;
    (void)odx_link_next_wait(&l, 50U); /* tx_count > 0 in next_wait */
    (void)odx_link_poll(&l, 50U);      /* tx_count > 0 skip */
    l.session.tx_count = 0U;
    l.session.client_txn.state = (uint8_t)ODX_TXN_WAIT_EXEC_ACK;
    l.session.client_txn.started_ms = 55U;
    l.session.client_txn.timeout_ms = 100U;
    (void)odx_link_next_wait(&l, 55U);
    (void)odx_link_poll(&l, 60U); /* txn_busy skip */
    l.session.rx_count = 1U;
    l.session.rx_assembly_timeout_ms = 0U;
    (void)odx_link_next_wait(&l, 65U);
    rctx.fail_after = 0;
    rctx.send_rc = (int32_t)ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_send_buf_reader(&l, 1U, 4U, rdr5_lm, NULL, ODX_QOS_BULK, done5_re, &rctx));
    c.dgram_io = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&l, &c));
    (void)l.unified_dgram_io.send_dgram(NULL, p4, 4U);
    /* transport->is_ready == false during next_wait */
    odx_transport_t tr_down;
    memset(&tr_down, 0, sizeof(tr_down));
    tr_down.send_reliable = pipe5_lm;
    tr_down.is_ready = lm5_not_ready;
    odx_link_cfg_t c_tr;
    odx_link_cfg_init(&c_tr, 1U, 10U);
    c_tr.transport = &tr_down;
    c_tr.pipe_rx_buf = trx;
    c_tr.pipe_rx_buf_cap = sizeof(trx);
    c_tr.pipe_tx_buf = ttx;
    c_tr.pipe_tx_buf_cap = sizeof(ttx);
    c_tr.pipe_max_frame = 256U;
    c_tr.dgram_max_frame = 256U;
    c_tr.entries = ent;
    c_tr.entries_cap = 4U;
    odx_link_t l_tr;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&l_tr, &c_tr));
    (void)odx_link_next_wait(&l_tr, 10U);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_limits_rx_cache_eviction_and_poll_timeout);
    RUN_TEST(test_xfer_ctrl_and_session_edge_clauses);
    return UNITY_END();
}
