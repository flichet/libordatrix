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

static uint32_t cg_tick(void *c) { return ((core_g_ctx_t *)c)->now_ms; }

typedef struct {
    odx_session_t *sess;
    odx_session_cfg_t *scfg;
    bool reinit_on_cb;
    uint16_t schema_out_len;
    odx_status_t schema_rc;
    odx_status_t blob_fin_rc;
} cg_reent_t;

static void cg_reent_dgram(void *c, const uint8_t *f, uint16_t l, uint32_t ms) {
    (void)f;
    (void)l;
    (void)ms;
    cg_reent_t *r = (cg_reent_t *)c;
    if (r->reinit_on_cb) {
        r->reinit_on_cb = false;
        (void)odx_session_init(r->sess, r->scfg);
    }
}

static void cg_reent_err(void *c, odx_status_t st, const odx_hdr_t *h) {
    (void)st;
    (void)h;
    cg_reent_t *r = (cg_reent_t *)c;
    if (r->reinit_on_cb) {
        r->reinit_on_cb = false;
        (void)odx_session_init(r->sess, r->scfg);
    }
}

static void cg_reent_boot(void *c, uint16_t n, uint32_t b, uint32_t ms) {
    (void)n;
    (void)b;
    (void)ms;
    cg_reent_t *r = (cg_reent_t *)c;
    if (r->reinit_on_cb) {
        r->reinit_on_cb = false;
        (void)odx_session_init(r->sess, r->scfg);
    }
}

static odx_status_t cg_schema_cb(void *c, uint16_t id, uint8_t *out, uint16_t *inout_len) {
    (void)id;
    (void)out;
    cg_reent_t *r = (cg_reent_t *)c;
    *inout_len = r->schema_out_len;
    return r->schema_rc;
}

static odx_status_t cg_blob_fin_cb(void *c, uint16_t id, uint32_t sz, uint32_t crc) {
    (void)id;
    (void)sz;
    (void)crc;
    return ((cg_reent_t *)c)->blob_fin_rc;
}

void test_session_rx_wrap_and_cbor_errors(void) {
    core_g_ctx_t ctx = {0};
    const odx_pipe_io_t pio = {cg_pipe_send, cg_tick, NULL};
    odx_session_t sess;
    odx_session_cfg_t scfg = {0};
    uint8_t srx[128], stx[128], f40[64], f64[80], mix[128], fbad[64];

    scfg.node_id = 1U;
    scfg.expected_node_id = 2U;
    scfg.boot_id = 1U;
    scfg.io = &pio;
    scfg.io_ctx = &ctx;
    scfg.rx_buf = srx;
    scfg.rx_buf_cap = sizeof(srx);
    scfg.tx_buf = stx;
    scfg.tx_buf_cap = sizeof(stx);
    scfg.max_frame_size = 64U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&sess, &scfg));

    odx_hdr_t h40, h64, hbad;
    memset(&h40, 0, sizeof(h40));
    h40.magic = ODX_FRAME_MAGIC;
    h40.proto_ver = ODX_PROTO_VERSION;
    h40.msg_type = ODX_MSG_HEARTBEAT;
    h40.node_id = 2U;
    h40.boot_id = 2U;
    h40.payload_len = 12U;
    h64 = h40;
    h64.payload_len = 36U;
    hbad = h40;
    hbad.node_id = 99U;
    uint8_t pld[36];
    memset(pld, 0x33, sizeof(pld));
    uint16_t l40 = 0U, l64 = 0U, lbad = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_UNIFIED, 64U, &h40, pld, f40, sizeof(f40), &l40, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_UNIFIED, 64U, &h64, pld, f64, sizeof(f64), &l64, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_UNIFIED, 64U, &hbad, pld, fbad, sizeof(fbad), &lbad, NULL));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&sess, f40, l40));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&sess, f40, l40));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&sess, f64, 48U));
    memcpy(mix, f64 + 48U, (size_t)(l64 - 48U));
    memcpy(mix + (l64 - 48U), f40, l40);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&sess, mix, (size_t)(l64 - 48U) + l40));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&sess, fbad, lbad));
    TEST_ASSERT_TRUE(sess.stats.frames_bad_node >= 1U);
}

void test_session_reentrant_rx_tx_reserve_dispatch_and_blob_errors(void) {
    core_g_ctx_t tx_ctx = {0};
    cg_reent_t rctx = {0};
    const odx_pipe_io_t pio_no_clk = {cg_pipe_send, NULL, NULL};
    odx_app_callbacks_t cbs = {0};
    cbs.on_comm_error = cg_reent_err;
    cbs.on_peer_reboot = cg_reent_boot;
    cbs.on_schema_read = cg_schema_cb;
    cbs.on_blob_finish = cg_blob_fin_cb;

    odx_session_t s;
    odx_session_cfg_t scfg = {0};
    uint8_t srx[128] = {0}, stx[128] = {0}, pl_buf[16] = {0}, fr[96] = {0};
    scfg.node_id = 1U;
    scfg.expected_node_id = 2U;
    scfg.boot_id = 1U;
    scfg.io = &pio_no_clk;
    scfg.io_ctx = &tx_ctx;
    scfg.rx_buf = srx;
    scfg.rx_buf_cap = sizeof(srx);
    scfg.tx_buf = stx;
    scfg.tx_buf_cap = sizeof(stx);
    scfg.max_frame_size = 64U;
    scfg.callbacks = &cbs;
    scfg.app_ctx = &rctx;
    scfg.on_dgram_frame = cg_reent_dgram;
    rctx.sess = &s;
    rctx.scfg = &scfg;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&s, &scfg));

    /* tx_flushing partial grant + send_frame invalid args via public odx_session_send_frame */
    s.tx_flushing = true;
    s.tx_off = 10U;
    s.tx_count = 105U; /* tail_free = 13 < 28 -> TX_BUSY */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_session_send_frame(&s, ODX_MSG_HEARTBEAT, 0U, 1U, 0U, 0U, NULL, 0U));
    s.tx_flushing = false;
    s.tx_off = 0U;
    s.tx_count = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED,
                            odx_session_send_frame(&s, ODX_MSG_HEARTBEAT, 0U, 1U, 0U, 0U, fr, 90U));

    /* Reentrant init inside on_dgram_frame, on_peer_reboot, on_comm_error(bad_node & dst==0) */
    odx_hdr_t h = {0};
    uint16_t fl = 0U;
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = ODX_PROTO_VERSION;
    h.node_id = 2U;
    h.boot_id = 5U;
    h.msg_type = ODX_MSG_TELEMETRY_BATCH;
    h.payload_len = 4U;
    rctx.reinit_on_cb = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, 64U, &h, pl_buf, fr, sizeof(fr), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, fr, fl));

    h.msg_type = ODX_MSG_HEARTBEAT;
    h.boot_id = 6U;
    h.payload_len = 0U;
    rctx.reinit_on_cb = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, 64U, &h, NULL, fr, sizeof(fr), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, fr, fl));

    h.node_id = 99U;
    rctx.reinit_on_cb = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, 64U, &h, NULL, fr, sizeof(fr), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, fr, fl));

    h.node_id = 2U;
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_encode_addressed(ODX_CHANNEL_UNIFIED, 64U, &h, 0U, NULL, fr, sizeof(fr), &fl, NULL));
    rctx.reinit_on_cb = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, fr, fl));

    /* Feed unparseable partial bytes filling rx_buf + recursive rx_parsing overflow */
    uint8_t full_hdr[160];
    memset(full_hdr, 0x41, sizeof(full_hdr));
    h.msg_type = ODX_MSG_HEARTBEAT;
    h.payload_len = 12U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_UNIFIED, 64U, &h, full_hdr, fr, sizeof(fr), &fl, NULL));
    memcpy(full_hdr, fr, 24U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, full_hdr, sizeof(full_hdr)));
    s.rx_parsing = true;
    s.rx_count = sizeof(srx);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_session_feed(&s, fr, 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&s, &scfg));

    /* SCHEMA_REQ 0xFF00 staged CRC commit without callbacks, with failing cb, and truncated_tx +
     * default msg_type */
    s.crc_neg_staged = true;
    s.crc_neg_profile = (uint8_t)ODX_CRC32C;
    h.msg_type = ODX_MSG_SCHEMA_REQ;
    h.schema_or_cmd = 0xFF00U;
    h.payload_len = 0U;
    h.node_id = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, 64U, &h, NULL, fr, sizeof(fr), &fl, NULL));
    s.cfg.callbacks = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, fr, fl));
    s.cfg.callbacks = &cbs;
    s.crc_neg_staged = true;
    rctx.schema_rc = ODX_ERR_SCHEMA_UNKNOWN;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, fr, fl));
    s.tx_flushing = true;
    s.tx_off = 0U;
    s.tx_count = 90U; /* granted = 38 < 64 */
    rctx.schema_rc = ODX_OK;
    rctx.schema_out_len = 20U; /* 20 + 28 <= 64 -> truncated_tx */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, fr, fl));
    s.tx_flushing = false;
    s.tx_count = 0U;

    /* Feed BLOB_ABORT bad length + BLOB_START/CHUNK/FINISH with on_blob_finish returning TX_BUSY */
    h.msg_type = ODX_MSG_BLOB_ABORT;
    h.payload_len = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, 64U, &h, pl_buf, fr, sizeof(fr), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, fr, fl));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&s, &scfg));
    uint8_t b1[1] = {0x55U};
    uint8_t bs[8];
    odx_le_write_u32(&bs[0], 1U);
    odx_le_write_u32(&bs[4], odx_crc32c(b1, 1U));
    h.msg_type = ODX_MSG_BLOB_START;
    h.schema_or_cmd = 100U;
    h.payload_len = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, 64U, &h, bs, fr, sizeof(fr), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, fr, fl));
    uint8_t bc[9] = {0};
    bc[4] = 1U;
    bc[8] = 0x55U;
    h.msg_type = ODX_MSG_BLOB_CHUNK;
    h.payload_len = 9U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, 64U, &h, bc, fr, sizeof(fr), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, fr, fl));
    rctx.blob_fin_rc = ODX_ERR_TX_BUSY;
    h.msg_type = ODX_MSG_BLOB_FINISH;
    h.payload_len = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, 64U, &h, bs, fr, sizeof(fr), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, fr, fl));

    /* Bad ACK length during active txn, bad CMD_COMMIT length & NULL on_cmd_commit, reboot NULL
     * cbs, tx_cancel(NULL) */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&s, &scfg));
    s.client_txn.state = (uint8_t)ODX_TXN_WAIT_EXEC_ACK;
    s.client_txn.active_req_id = 77U;
    uint8_t bad_ack[2] = {0};
    h.msg_type = ODX_MSG_ACK;
    h.flags = ODX_FLAG_IS_RESPONSE;
    h.seq_or_req_id = 77U;
    h.payload_len = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, 64U, &h, bad_ack, fr, sizeof(fr), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, fr, fl));
    s.sbo_armed = true;
    s.sbo_armed_ms = 0U;
    s.sbo_cmd_id = 1U;
    s.sbo_token = 0x1234ULL;
    h.msg_type = ODX_MSG_CMD_COMMIT;
    h.flags = 0U;
    h.schema_or_cmd = 1U;
    h.payload_len = 2U;
    h.seq_or_req_id = 78U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, 64U, &h, bad_ack, fr, sizeof(fr), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, fr, fl));
    uint8_t tok[8];
    odx_le_write_u64(tok, 0x1234ULL);
    s.cfg.callbacks = NULL;
    h.payload_len = 8U;
    h.seq_or_req_id = 79U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, 64U, &h, tok, fr, sizeof(fr), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, fr, fl));
    s.blob_rx.active = true;
    s.pending_req.active = true;
    s.pending_req.req_id = 123U;
    s.client_txn.state = (uint8_t)ODX_TXN_WAIT_EXEC_ACK;
    s.client_txn.active_req_id = 0U;
    h.msg_type = ODX_MSG_ACK;
    h.flags = ODX_FLAG_IS_RESPONSE;
    h.seq_or_req_id = 0U;
    h.payload_len = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, 64U, &h, NULL, fr, sizeof(fr), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, fr, fl)); /* active_req_id == 0U */
    s.client_txn.active_req_id = 77U;
    h.msg_type = ODX_MSG_HEARTBEAT;
    h.flags = 0U;
    h.boot_id = 99U;
    h.payload_len = 0U;
    h.seq_or_req_id = 80U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, 64U, &h, NULL, fr, sizeof(fr), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, fr, fl)); /* client_txn_on_reboot & pending_req mismatch */

    /* Schema: BITMASK invalid size 3 & CBOR text fname empty / embedded NUL */
    odx_field_desc_t bad_bm;
    memset(&bad_bm, 0, sizeof(bad_bm));
    bad_bm.field_id = 1U;
    bad_bm.type = (uint8_t)ODX_FIELD_BITMASK;
    bad_bm.size = 3U;
    memcpy(bad_bm.name, "bm", 3U);
    odx_schema_desc_t bsd;
    uint8_t scb[128];
    size_t slen = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_init(&bsd, 4U, &bad_bm, 1U));
    odx_cbor_enc_t ce;
    odx_cbor_enc_init(&ce, scb, sizeof(scb));
    (void)odx_cbor_enc_map(&ce, 3U);
    (void)odx_cbor_enc_cstr(&ce, "id");
    (void)odx_cbor_enc_uint(&ce, 1U);
    (void)odx_cbor_enc_cstr(&ce, "rsz");
    (void)odx_cbor_enc_uint(&ce, 4U);
    (void)odx_cbor_enc_cstr(&ce, "f");
    (void)odx_cbor_enc_array(&ce, 1U);
    (void)odx_cbor_enc_array(&ce, 5U);
    (void)odx_cbor_enc_uint(&ce, 1U);
    (void)odx_cbor_enc_uint(&ce, ODX_FIELD_U32);
    (void)odx_cbor_enc_uint(&ce, 0U);
    (void)odx_cbor_enc_uint(&ce, 4U);
    (void)odx_cbor_enc_text(&ce, "", 0U);
    slen = odx_cbor_enc_size(&ce);
    odx_field_desc_t dflds[2];
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_decode_cbor(scb, slen, dflds, 2U, &bsd));
    static const char nul_name[3] = {'a', '\0', 'b'};
    odx_cbor_enc_init(&ce, scb, sizeof(scb));
    (void)odx_cbor_enc_map(&ce, 3U);
    (void)odx_cbor_enc_cstr(&ce, "id");
    (void)odx_cbor_enc_uint(&ce, 1U);
    (void)odx_cbor_enc_cstr(&ce, "rsz");
    (void)odx_cbor_enc_uint(&ce, 4U);
    (void)odx_cbor_enc_cstr(&ce, "f");
    (void)odx_cbor_enc_array(&ce, 1U);
    (void)odx_cbor_enc_array(&ce, 5U);
    (void)odx_cbor_enc_uint(&ce, 1U);
    (void)odx_cbor_enc_uint(&ce, ODX_FIELD_U32);
    (void)odx_cbor_enc_uint(&ce, 0U);
    (void)odx_cbor_enc_uint(&ce, 4U);
    (void)odx_cbor_enc_text(&ce, nul_name, 3U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID,
                            odx_schema_decode_cbor(scb, odx_cbor_enc_size(&ce), dflds, 2U, &bsd));
    odx_field_desc_t full_fn;
    memset(&full_fn, 0, sizeof(full_fn));
    full_fn.field_id = 1U;
    full_fn.type = (uint8_t)ODX_FIELD_U32;
    full_fn.size = 4U;
    memset(full_fn.name, 'x', ODX_SCHEMA_NAME_MAX);
    (void)odx_schema_compute_id(4U, &full_fn, 1U);
}

void test_session_poll_clock_resync_timeout_and_dst_edges(void) {
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_poll(NULL, 0U));
    TEST_ASSERT_EQUAL_UINT16(0U, odx_session_get_dst_node_id(NULL));
    odx_session_set_dst_node_id(NULL, 1U);

    core_g_ctx_t tx_ctx = {0};
    const odx_pipe_io_t pio = {cg_pipe_send, NULL, NULL};
    uint8_t srx[256] = {0}, stx[128] = {0};
    odx_session_t s;
    memset(&s, 0, sizeof(s));
    odx_session_set_dst_node_id(&s, 5U);

    odx_session_cfg_t scfg = {0};
    scfg.node_id = 1U;
    scfg.boot_id = 1U;
    scfg.io = &pio;
    scfg.io_ctx = &tx_ctx;
    scfg.rx_buf = srx;
    scfg.rx_buf_cap = sizeof(srx);
    scfg.tx_buf = stx;
    scfg.tx_buf_cap = sizeof(stx);
    scfg.max_frame_size = 64U;
    scfg.rx_assembly_timeout_ms = 20U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&s, &scfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_configure_mtu(NULL, 64U, ODX_CRC32C, false));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_configure_mtu(&s, 10U, ODX_CRC32C, false));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_configure_mtu(&s, 64U, (odx_crc_profile_t)99, false));

    /* First clockless poll re-anchors stalled/pending/rx timestamps, then drops garbage prefix on timeout */
    uint8_t partial[3] = {0x4FU, 0x58U, 0x01U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, partial, sizeof(partial)));
    s.tx_flush_stalled = true;
    s.client_txn.state = (uint8_t)ODX_TXN_WAIT_EXEC_ACK;
    s.client_txn.timeout_ms = 50U;
    s.pending_req.active = true;
    s.cfg.req_timeout_ms = 50U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&s, 100U));
    TEST_ASSERT_EQUAL_UINT32(100U, s.rx_last_byte_ms);
    TEST_ASSERT_EQUAL_UINT32(100U, s.tx_flush_stalled_ms);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&s, 125U));
    TEST_ASSERT_TRUE(s.stats.resync_bytes >= 1U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_session_poll(&s, 160U));
    TEST_ASSERT_FALSE(s.pending_req.active);
}

static void test_peer_epoch_locked_after_boot_change(void) {
    uint8_t srx[256], stx[256], fr[128];
    uint16_t fl = 0U;
    core_g_ctx_t tx_ctx = {0};
    const odx_pipe_io_t pio = {cg_pipe_send, NULL, NULL};
    odx_session_t s;
    memset(&s, 0, sizeof(s));
    odx_session_cfg_t scfg = {0};
    scfg.node_id = 1U;
    scfg.boot_id = 1U;
    scfg.io = &pio;
    scfg.io_ctx = &tx_ctx;
    scfg.rx_buf = srx;
    scfg.rx_buf_cap = sizeof(srx);
    scfg.tx_buf = stx;
    scfg.tx_buf_cap = sizeof(stx);
    scfg.max_frame_size = 64U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&s, &scfg));

    odx_hdr_t h = {0};
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = ODX_PROTO_VERSION;
    h.msg_type = ODX_MSG_CMD_EXEC;
    h.node_id = 2U;
    h.boot_id = 10U;
    h.seq_or_req_id = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 64U, &h, NULL, fr, sizeof(fr), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, fr, fl));
    TEST_ASSERT_EQUAL_UINT32(10U, s.peer_boot_id);
    TEST_ASSERT_TRUE(s.peer_epoch_locked);

    h.boot_id = 20U;
    h.seq_or_req_id = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 64U, &h, NULL, fr, sizeof(fr), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, fr, fl));
    TEST_ASSERT_EQUAL_UINT32(20U, s.peer_boot_id);
    TEST_ASSERT_TRUE(s.peer_epoch_locked);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_session_rx_wrap_and_cbor_errors);
    RUN_TEST(test_session_reentrant_rx_tx_reserve_dispatch_and_blob_errors);
    RUN_TEST(test_session_poll_clock_resync_timeout_and_dst_edges);
    RUN_TEST(test_peer_epoch_locked_after_boot_change);
    return UNITY_END();
}
