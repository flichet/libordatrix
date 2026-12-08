/* SPDX-License-Identifier: Apache-2.0 */
#include <stdlib.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../src/odx_link_internal.h"
#include "../src/odx_session_internal.h"
#include "ordatrix/odx_blob.h"
#include "ordatrix/odx_dgram.h"
#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_link.h"
#include "ordatrix/odx_schema.h"
#include "ordatrix/odx_session.h"

#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

typedef struct {
    int32_t dg_rc;
    int32_t pi_rc;
    uint32_t tick;
    odx_status_t start_rc;
} ds_ctx_t;

static int32_t ds_send_dg(void *ctx, const uint8_t *f, uint16_t n) {
    (void)f;
    ds_ctx_t *c = (ds_ctx_t *)ctx;
    return (c->dg_rc < 0) ? c->dg_rc : (int32_t)n;
}
static int32_t ds_send_pi(void *ctx, const uint8_t *d, uint16_t n) {
    (void)d;
    ds_ctx_t *c = (ds_ctx_t *)ctx;
    return (c->pi_rc < 0) ? c->pi_rc : (int32_t)n;
}
static uint32_t ds_tick(void *ctx) { return ((ds_ctx_t *)ctx)->tick; }
static odx_status_t ds_blob_start(void *ctx, uint16_t t, uint32_t sz, uint32_t crc) {
    (void)t;
    (void)sz;
    (void)crc;
    return ((ds_ctx_t *)ctx)->start_rc;
}
static odx_status_t ds_cmd_fn(void *ctx, int64_t arg) {
    (void)ctx;
    (void)arg;
    return ODX_OK;
}

static void test_dgram_frame_edges(void) {
    ds_ctx_t ctx = {0, 0, 100U, ODX_OK};
    odx_dgram_io_t dio = {ds_send_dg, ds_tick, NULL};
    uint8_t dtx_buf[128];
    odx_dgram_tx_t tx;
    odx_dgram_tx_cfg_t tcfg;
    memset(&tcfg, 0, sizeof(tcfg));
    tcfg.io = &dio;
    tcfg.io_ctx = &ctx;
    tcfg.tx_buf = dtx_buf;
    tcfg.tx_buf_cap = sizeof(dtx_buf);
    tcfg.node_id = 1U;
    tcfg.boot_id = 10U;
    tcfg.flush_interval_ms = 10U;
    tcfg.max_frame_size = 128U;
    TEST_ASSERT(odx_dgram_tx_init(&tx, &tcfg) == ODX_OK);
    const uint8_t rec[4] = {1U, 2U, 3U, 4U};
    odx_dgram_tx_set_dst_node_id(&tx, 2U);
    TEST_ASSERT(odx_dgram_push_record(&tx, 10U, 100U, rec, sizeof(rec)) == ODX_OK);
    /* Change dst_node_id while pending_rec_count > 0 auto-flushes queued batch */
    odx_dgram_tx_set_dst_node_id(&tx, 3U);
    TEST_ASSERT(tx.pending_rec_count == 0U);
    TEST_ASSERT(odx_dgram_tx_configure_mtu(&tx, 10U, ODX_CRC32C, false) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_dgram_tx_configure_mtu(&tx, 128U, (odx_crc_profile_t)99, false) == ODX_ERR_INVALID_ARG);
    /* Poll flush failure returns error */
    TEST_ASSERT(odx_dgram_push_record(&tx, 10U, 100U, rec, sizeof(rec)) == ODX_OK);
    ctx.dg_rc = ODX_ERR_IO;
    TEST_ASSERT(odx_dgram_tx_poll(&tx, 120U) == ODX_ERR_IO);

    /* Frame helper edge clauses */
    TEST_ASSERT(odx_channel_effective_max_frame((odx_channel_mode_t)99, 128U) == 0U);
    TEST_ASSERT(odx_frame_overhead((odx_crc_profile_t)99) == 0U);
    odx_hdr_t fh;
    memset(&fh, 0, sizeof(fh));
    fh.magic = ODX_FRAME_MAGIC;
    fh.proto_ver = ODX_PROTO_VERSION;
    fh.msg_type = ODX_MSG_CMD_EXEC;
    fh.node_id = 1U;
    fh.boot_id = 1U;
    fh.payload_len = 0x1000U;
    uint16_t olen = 0U;
    uint8_t fbuf[64];
    TEST_ASSERT(odx_frame_seal_addressed(ODX_CHANNEL_UNIFIED, 128U, &fh, 0U, fbuf, 64U, &olen, NULL) ==
                ODX_ERR_MTU_EXCEEDED);
    fh.payload_len = 4U;
    TEST_ASSERT(odx_frame_seal_addressed(ODX_CHANNEL_UNIFIED, 128U, NULL, 0U, fbuf, 64U, &olen, NULL) ==
                ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_frame_seal_addressed(ODX_CHANNEL_UNIFIED, 128U, &fh, 0U, NULL, 64U, &olen, NULL) ==
                ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_frame_seal_addressed(ODX_CHANNEL_UNIFIED, 128U, &fh, 0U, fbuf, 64U, NULL, NULL) ==
                ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_frame_seal_addressed(ODX_CHANNEL_UNIFIED, 128U, &fh, 0U, fbuf, 10U, &olen, NULL) ==
                ODX_ERR_BUFFER_TOO_SMALL);
}

static void test_session_blob_proto_edges(void) {
    ds_ctx_t ctx = {0, 0, 10U, ODX_OK};
    odx_pipe_io_t pio = {ds_send_pi, ds_tick, NULL};
    odx_dgram_io_t dio = {ds_send_dg, ds_tick, NULL};
    odx_app_callbacks_t scbs;
    memset(&scbs, 0, sizeof(scbs));
    scbs.on_blob_start = ds_blob_start;
    uint8_t srx[256], stx[256];
    odx_session_t s;
    odx_session_cfg_t scfg;
    memset(&scfg, 0, sizeof(scfg));
    scfg.io = &pio;
    scfg.io_ctx = &ctx;
    scfg.callbacks = &scbs;
    scfg.app_ctx = &ctx;
    scfg.rx_buf = srx;
    scfg.rx_buf_cap = sizeof(srx);
    scfg.tx_buf = stx;
    scfg.tx_buf_cap = sizeof(stx);
    scfg.node_id = 1U;
    scfg.boot_id = 1U;
    scfg.max_frame_size = 128U;
    TEST_ASSERT(odx_session_init(&s, &scfg) == ODX_OK);

    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    h.msg_type = 0x55U;
    uint8_t p12[12] = {0};
    /* Unknown msg type dispatch + CMD_COMMIT bad length + BLOB errors */
    odx_session_dispatch_frame(&s, &h, p12, 10U, ODX_CRC32C);
    h.msg_type = ODX_MSG_CMD_COMMIT;
    h.payload_len = 2U;
    odx_session_dispatch_frame(&s, &h, p12, 10U, ODX_CRC32C);
    h.msg_type = ODX_MSG_ACK;
    h.flags = ODX_FLAG_IS_RESPONSE;
    h.payload_len = 2U;
    odx_session_dispatch_frame(&s, &h, p12, 10U, ODX_CRC32C);

    TEST_ASSERT(odx_blob_handle_frame(NULL, &h, p12) == ODX_ERR_INVALID_ARG);
    h.flags = 0U;
    h.msg_type = 0x55U;
    TEST_ASSERT(odx_blob_handle_frame(&s, &h, p12) == ODX_ERR_BAD_MSG_TYPE);
    h.msg_type = ODX_MSG_BLOB_START;
    h.payload_len = 2U;
    (void)odx_blob_handle_frame(&s, &h, p12);
    h.payload_len = ODX_BLOB_START_HDR_SIZE;
    ctx.start_rc = ODX_ERR_TX_BUSY;
    (void)odx_blob_handle_frame(&s, &h, p12);
    ctx.start_rc = ODX_ERR_OUT_OF_RANGE;
    (void)odx_blob_handle_frame(&s, &h, p12);
    h.msg_type = ODX_MSG_BLOB_CHUNK;
    h.payload_len = 2U;
    (void)odx_blob_handle_frame(&s, &h, p12);
    h.msg_type = ODX_MSG_BLOB_FINISH;
    h.payload_len = 2U;
    (void)odx_blob_handle_frame(&s, &h, p12);
    h.msg_type = ODX_MSG_BLOB_ABORT;
    h.payload_len = 1U;
    (void)odx_blob_handle_frame(&s, &h, p12);

    /* Link manifest with ODX_VAL_BOOL + short HELLO (<90B) + set_kind_unit invalid args */
    odx_link_t lnk;
    odx_link_entry_t ents[4];
    uint8_t dtx[128], prx[256], ptx[256];
    odx_link_cfg_t lcfg;
    odx_link_cfg_init(&lcfg, 1U, 100U);
    lcfg.dgram_io = &dio;
    lcfg.dgram_io_ctx = &ctx;
    lcfg.pipe_io = &pio;
    lcfg.pipe_io_ctx = &ctx;
    lcfg.dgram_tx_buf = dtx;
    lcfg.dgram_tx_buf_cap = sizeof(dtx);
    lcfg.pipe_rx_buf = prx;
    lcfg.pipe_rx_buf_cap = sizeof(prx);
    lcfg.pipe_tx_buf = ptx;
    lcfg.pipe_tx_buf_cap = sizeof(ptx);
    lcfg.entries = ents;
    lcfg.entries_cap = 4U;
    lcfg.dgram_max_frame = 128U;
    lcfg.pipe_max_frame = 128U;
    TEST_ASSERT(odx_link_init(&lnk, &lcfg) == ODX_OK);
    bool btrue = true, bfalse = false;
    TEST_ASSERT(odx_link_param_reg_bool(&lnk, 1U, "bt", &btrue, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_reg_bool(&lnk, 2U, "bf", &bfalse, ODX_RW) == ODX_OK);
    uint8_t mout[256];
    uint16_t mlen = sizeof(mout);
    TEST_ASSERT(odx_link_on_schema_read(&lnk, 1U, mout, &mlen) == ODX_OK);
    mlen = sizeof(mout);
    TEST_ASSERT(odx_link_on_schema_read(&lnk, 2U, mout, &mlen) == ODX_OK);
    lnk.session.effective_max_frame = 64U;
    mlen = 64U;
    TEST_ASSERT(odx_link_on_schema_read(&lnk, ODX_LINK_SYS_HELLO, mout, &mlen) == ODX_OK);
    TEST_ASSERT(odx_link_on_schema_read(NULL, ODX_LINK_SYS_HELLO, mout, &mlen) == ODX_ERR_INVALID_ARG);

    /* Units & proto CBOR hash & browse malformed branches */
    TEST_ASSERT(odx_link_set_unit(&lnk, 1U, ODX_UNIT_VOLT, -3) == ODX_OK);
    mlen = sizeof(mout);
    TEST_ASSERT(odx_link_on_schema_read(&lnk, 1U, mout, &mlen) == ODX_OK);
    TEST_ASSERT(!odx_link_hello_matches_hash(NULL, 1U, 1U, 1ULL));
    odx_link_hello_info_t rinfo;
    memset(&rinfo, 0, sizeof(rinfo));
    TEST_ASSERT(!odx_link_hello_matches_hash(&rinfo, 1U, 1U, 1ULL));

    /* Hello negotiation edges: tiny peer MTU, dgram-only link, connect_async tiny budget, >K6 crc
     * uint */
    TEST_ASSERT(odx_link_apply_negotiation(&lnk, 8U, 64U, ODX_CRC32C, false, true) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_apply_negotiation(&lnk, 64U, 8U, ODX_CRC32C, false, true) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_apply_negotiation(&lnk, 256U, 256U, ODX_CRC32_K6, true, false) == ODX_OK);
    TEST_ASSERT(odx_link_connect_async(NULL, 100U, NULL, NULL) == ODX_ERR_INVALID_ARG);

    lcfg.local_dgram_ep = 99U;
    TEST_ASSERT(odx_link_init(&lnk, &lcfg) == ODX_OK);
    lnk.session.effective_max_frame = 28U;
    ctx.pi_rc = ODX_ERR_IO;
    TEST_ASSERT(odx_link_connect_async(&lnk, 100U, NULL, NULL) != ODX_OK);
    ctx.pi_rc = 0;

    /* Peer reboot while pending HELLO & pending_req active */
    TEST_ASSERT(odx_link_init(&lnk, &lcfg) == ODX_OK);
    lnk.pending_schema_kind = ODX_LINK_PEND_HELLO;
    lnk.pending_schema_req_id = 77U;
    lnk.session.pending_req.active = true;
    lnk.session.pending_req.req_id = 77U;
    odx_link_on_peer_reboot(&lnk, 2U, 10U, 11U);
    TEST_ASSERT(lnk.session.pending_req.active);

    /* Hello cmd/resp CRC uint > K6 */
    uint8_t cbuf[64];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
    (void)odx_cbor_enc_map(&enc, 1U);
    (void)odx_cbor_enc_cstr(&enc, "crc");
    (void)odx_cbor_enc_uint(&enc, 99U);
    TEST_ASSERT(odx_link_handle_hello_cmd(&lnk, cbuf, (uint16_t)odx_cbor_enc_size(&enc)) != ODX_OK);
    TEST_ASSERT(odx_link_decode_hello_fields(cbuf, (uint16_t)odx_cbor_enc_size(&enc), 2U, &rinfo) != ODX_OK);

    /* Dgram-only link in apply_negotiation & xfer_poll */
    lcfg.pipe_io = NULL;
    lcfg.pipe_rx_buf = NULL;
    lcfg.pipe_rx_buf_cap = 0U;
    lcfg.pipe_tx_buf = NULL;
    lcfg.pipe_tx_buf_cap = 0U;
    TEST_ASSERT(odx_link_init(&lnk, &lcfg) == ODX_OK);
    TEST_ASSERT(odx_link_apply_negotiation(&lnk, 64U, 0U, ODX_CRC32C, false, true) == ODX_OK);
    odx_link_xfer_poll(&lnk, 10U);
    odx_link_xfer_poll(NULL, 10U);

    /* Link stream control, deadband, throttle_div overflow & next_wait */
    lcfg.pipe_io = &pio;
    lcfg.pipe_rx_buf = prx;
    lcfg.pipe_rx_buf_cap = sizeof(prx);
    lcfg.pipe_tx_buf = ptx;
    lcfg.pipe_tx_buf_cap = sizeof(ptx);
    TEST_ASSERT(odx_link_init(&lnk, &lcfg) == ODX_OK);
    float fvar = 1.0F;
    TEST_ASSERT(odx_link_stream_bind_ex(&lnk, 10U, "fv", 1000000000U, 0U, ODX_RW, ODX_VAL_F32, &fvar) == ODX_OK);
    TEST_ASSERT(odx_link_stream_set_deadband(&lnk, 10U, 0.5, 0U) == ODX_OK);
    lnk.throttle_div = 8U;
    lnk.cfg.entries[0].has_last_tx = true;
    lnk.cfg.entries[0].has_last_sent_val = true;
    lnk.cfg.entries[0].last_sent_val.type = (uint8_t)ODX_VAL_F32;
    lnk.cfg.entries[0].last_sent_val.v.f32 = 1.1F;
    (void)odx_link_next_wait(&lnk, 20U);
    TEST_ASSERT(!odx_link_val_exceeds_deadband(&lnk.cfg.entries[0], &lnk.cfg.entries[0].last_sent_val));
    lnk.session.tx_count = 1U;
    lnk.session.tx_flush_stalled = false;
    TEST_ASSERT(odx_link_next_wait(&lnk, 20U) == 0U);
    lnk.session.tx_flush_stalled = true;
    lnk.session.tx_count = 0U;
    lnk.tx_xfer.active = true;
    lnk.tx_xfer.timeout_ms = 50U;
    TEST_ASSERT(odx_link_next_wait(&lnk, 20U) == 0U);
    lnk.session.rx_count = 1U;
    lnk.pending_singles[0].active = true;
    lnk.pending_singles[0].timeout_ms = 10U;
    lnk.dgram_rx.has_peer = true;
    lnk.dgram_rx.cfg.watchdog_timeout_ms = 50U;
    lnk.session.cfg.heartbeat_interval_ms = 50U;
    lnk.session.hb_waiting_ack = true;
    lnk.session.pending_req.active = true;
    lnk.session.cfg.req_timeout_ms = 50U;
    lnk.session.client_txn.state = (uint8_t)ODX_TXN_WAIT_PREPARE_ACK;
    lnk.session.client_txn.timeout_ms = 50U;
    lnk.pending_schema_kind = ODX_LINK_PEND_HELLO;
    lnk.pending_schema_timeout_ms = 50U;
    (void)odx_link_next_wait(&lnk, 20U);
    lnk.session.cfg.heartbeat_interval_ms = 0U;
    lnk.session.hb_waiting_ack = false;
    lnk.session.pending_req.active = false;
    lnk.session.client_txn.state = (uint8_t)ODX_TXN_IDLE;
    lnk.pending_schema_kind = ODX_LINK_PEND_NONE;
    lnk.pending_singles[0].req_id = 11U;
    lnk.tx_xfer.xfer_id = 22U;
    lnk.session.rx_count = 0U;

    /* Session send_raw_frame with frame_len (25) < prof_overhead CRC32C (27) */
    uint8_t short_raw[26];
    memset(short_raw, 0, sizeof(short_raw));
    odx_hdr_t sh = {0};
    sh.magic = ODX_FRAME_MAGIC;
    sh.proto_ver = ODX_PROTO_VERSION;
    sh.msg_type = ODX_MSG_ACK;
    sh.node_id = 1U;
    sh.boot_id = 1U;
    sh.flags = odx_flags_with_crc_profile(0U, ODX_CRC32C);
    TEST_ASSERT(odx_hdr_encode(short_raw, &sh) == ODX_OK);
    TEST_ASSERT(odx_session_send_raw_frame(&s, short_raw, 25U) == ODX_ERR_BAD_LENGTH);

    /* Client txn timeout & poll_tx_timeouts / pending_singles expiry */
    ctx.pi_rc = 0;
    s.pending_req.active = true;
    s.pending_req.req_id = 123U;
    s.client_txn.active_req_id = 123U;
    s.client_txn.initial_req_id = 122U;
    s.client_txn.state = (uint8_t)ODX_TXN_WAIT_EXEC_ACK;
    s.client_txn.timeout_ms = 5U;
    (void)odx_session_poll(&s, 1000U);
    TEST_ASSERT(s.client_txn.state == (uint8_t)ODX_TXN_IDLE);

    /* Single buf & long xfer failure cleanup + poll timeout */
    ctx.pi_rc = ODX_ERR_IO;
    const uint8_t buf4[4] = {1, 2, 3, 4};
    TEST_ASSERT(odx_send_buf(&lnk, 1U, buf4, 4U, ODX_QOS_BULK, NULL, NULL) != ODX_OK);
    ctx.pi_rc = 0;
    (void)odx_link_poll(&lnk, 5000U);
    TEST_ASSERT(!lnk.tx_xfer.active && !lnk.pending_singles[0].active);

    /* odx_buf_bind / odx_blob_bind_sink error clauses in odx_link_transport.c */
    uint8_t rx_b[16];
    char long_nm[ODX_LINK_NAME_MAX + 8U];
    memset(long_nm, 'a', sizeof(long_nm) - 1U);
    long_nm[sizeof(long_nm) - 1U] = '\0';
    TEST_ASSERT(odx_buf_bind(NULL, 1U, "x", rx_b, sizeof(rx_b), ODX_RW, NULL, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_buf_bind(&lnk, 0U, "x", rx_b, sizeof(rx_b), ODX_RW, NULL, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_buf_bind(&lnk, 0xFFFFU, "x", rx_b, sizeof(rx_b), ODX_RW, NULL, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_buf_bind(&lnk, 11U, long_nm, rx_b, sizeof(rx_b), ODX_RW, NULL, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_buf_bind(&lnk, 11U, "b1", NULL, 8U, ODX_RW, NULL, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_buf_bind(&lnk, 11U, "b1", rx_b, 0U, ODX_RW, NULL, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_blob_bind_sink(&lnk, 12U, "bl", ODX_RW, NULL, NULL, NULL, NULL) == ODX_ERR_INVALID_ARG);

    /* odx_link_poll_streams congestion, packet loss reporting, non-congested errors &
     * transport_ready */
    TEST_ASSERT(odx_link_init(&lnk, &lcfg) == ODX_OK);
    TEST_ASSERT(odx_link_stream_bind_ex(&lnk, 10U, "fv", 10U, 0U, ODX_RW, ODX_VAL_F32, &fvar) == ODX_OK);
    lnk.dgram_rx.stats.packets_lost = 2U;
    lnk.circuit_tripped = true;
    TEST_ASSERT(odx_link_poll_streams(&lnk, 10U) == ODX_OK);
    lnk.circuit_tripped = false;
    ctx.pi_rc = ODX_ERR_IO;
    TEST_ASSERT(odx_link_poll_streams(&lnk, 10U) == ODX_OK);
    ctx.pi_rc = 0;
    ctx.dg_rc = ODX_ERR_TX_BUSY;
    TEST_ASSERT(odx_link_poll_streams(&lnk, 20U) == ODX_ERR_TX_BUSY);
    fvar = 2.0F;
    ctx.dg_rc = ODX_ERR_INVALID_ARG;
    TEST_ASSERT(odx_link_poll_streams(&lnk, 40U) == ODX_ERR_INVALID_ARG);
    ctx.dg_rc = 0;

    /* odx_link_ops: wrong kind & NULL callbacks for PARAM_WRITE and CMD_PREPARE/COMMIT/EXEC */
    TEST_ASSERT(odx_link_param_reg_f32(&lnk, 15U, "p", &fvar, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_cmd_bind(&lnk, 20U, "c", ds_cmd_fn, NULL, 0U) == ODX_OK);
    mlen = sizeof(mout);
    TEST_ASSERT(odx_link_on_schema_read(&lnk, 15U, mout, &mlen) == ODX_OK);
    lnk.cfg.callbacks = NULL;
    uint8_t pcbor[32];
    odx_cbor_enc_t penc;
    odx_cbor_enc_init(&penc, pcbor, sizeof(pcbor));
    (void)odx_cbor_enc_map(&penc, 2U);
    (void)odx_cbor_enc_cstr(&penc, "id");
    (void)odx_cbor_enc_uint(&penc, 20U);
    (void)odx_cbor_enc_cstr(&penc, "val");
    (void)odx_cbor_enc_f32(&penc, 1.0F);
    TEST_ASSERT(odx_link_on_cmd_exec(&lnk, ODX_LINK_SYS_PARAM_WRITE, pcbor, (uint16_t)odx_cbor_enc_size(&penc)) ==
                ODX_ERR_SCHEMA_UNKNOWN);
    TEST_ASSERT(odx_link_on_cmd_prepare(&lnk, 999U, NULL, 0U) == ODX_ERR_NOT_SUPPORTED);
    TEST_ASSERT(odx_link_on_cmd_prepare(&lnk, 15U, NULL, 0U) == ODX_ERR_NOT_SUPPORTED);
    TEST_ASSERT(odx_link_on_cmd_prepare(&lnk, 20U, NULL, 0U) == ODX_OK);
    lnk.staged_param_valid = true;
    lnk.staged_param_id = 20U;
    TEST_ASSERT(odx_link_on_cmd_commit(&lnk, ODX_LINK_SYS_PARAM_WRITE) == ODX_ERR_SCHEMA_UNKNOWN);
    lnk.staged_param_valid = true;
    lnk.staged_param_id = 15U;
    lnk.staged_param_val.type = (uint8_t)ODX_VAL_F32;
    lnk.staged_param_val.v.f32 = 3.0F;
    TEST_ASSERT(odx_link_on_cmd_commit(&lnk, ODX_LINK_SYS_PARAM_WRITE) == ODX_OK);
    lnk.staged_cmd_valid = true;
    lnk.staged_cmd_id = 999U;
    TEST_ASSERT(odx_link_on_cmd_commit(&lnk, 999U) == ODX_ERR_NOT_SUPPORTED);
    lnk.staged_cmd_valid = true;
    lnk.staged_cmd_id = 15U;
    TEST_ASSERT(odx_link_on_cmd_commit(&lnk, 15U) == ODX_ERR_NOT_SUPPORTED);
    lnk.staged_cmd_valid = true;
    lnk.staged_cmd_id = 20U;
    TEST_ASSERT(odx_link_on_cmd_commit(&lnk, 20U) == ODX_OK);
    TEST_ASSERT(odx_link_on_cmd_exec(&lnk, 999U, NULL, 0U) == ODX_ERR_NOT_SUPPORTED);
    TEST_ASSERT(odx_link_on_cmd_exec(&lnk, 15U, NULL, 0U) == ODX_ERR_NOT_SUPPORTED);
    TEST_ASSERT(odx_link_on_cmd_exec(&lnk, 20U, NULL, 0U) == ODX_OK);

    /* odx_link_init failure in dgram_tx_init + no-clock poll */
    odx_link_cfg_t bad_lcfg = lcfg;
    bad_lcfg.dgram_max_frame = 8U;
    TEST_ASSERT(odx_link_init(&lnk, &bad_lcfg) != ODX_OK);
    pio.get_tick_ms = NULL;
    TEST_ASSERT(odx_link_init(&lnk, &lcfg) == ODX_OK);
    TEST_ASSERT(odx_link_poll(&lnk, 100U) == ODX_OK);

    /* odx_session_dispatch_frame: SCHEMA_REQ with staged CRC + NULL callbacks */
    s.crc_neg_staged = true;
    s.crc_neg_profile = (uint8_t)ODX_CRC32_K6;
    odx_hdr_t srh = {0};
    srh.msg_type = ODX_MSG_SCHEMA_REQ;
    srh.schema_or_cmd = 0xFF00U;
    s.cfg.callbacks = NULL;
    odx_session_dispatch_frame(&s, &srh, NULL, 10U, ODX_CRC32C);

    /* Clockless link xfer + handle_stream_cfg invalid/unchanged rx_lost + abort_txn(NULL) +
     * auto-flush on dst change */
    pio.get_tick_ms = NULL;
    TEST_ASSERT(odx_link_init(&lnk, &lcfg) == ODX_OK);
    uint8_t p4[4] = {1U, 2U, 3U, 4U};
    TEST_ASSERT(odx_send_buf(&lnk, 1U, p4, 4U, ODX_QOS_BULK, NULL, NULL) == ODX_OK);
    TEST_ASSERT(odx_link_stream_set_period(NULL, 1U, 10U, 50U, NULL, NULL) == ODX_ERR_INVALID_ARG);
    lnk.last_peer_dgram_lost = 5U;
    uint8_t cpl[64];
    odx_cbor_enc_t ce;
    odx_cbor_enc_init(&ce, cpl, sizeof(cpl));
    (void)odx_cbor_enc_map(&ce, 1U);
    (void)odx_cbor_enc_cstr(&ce, "rx_lost");
    (void)odx_cbor_enc_uint(&ce, 3U);
    TEST_ASSERT(odx_link_handle_stream_cfg(&lnk, cpl, (uint16_t)odx_cbor_enc_size(&ce)) == ODX_OK);
    odx_cbor_enc_init(&ce, cpl, sizeof(cpl));
    (void)odx_cbor_enc_map(&ce, 1U);
    (void)odx_cbor_enc_cstr(&ce, "period");
    (void)odx_cbor_enc_uint(&ce, 10U);
    TEST_ASSERT(odx_link_handle_stream_cfg(&lnk, cpl, (uint16_t)odx_cbor_enc_size(&ce)) == ODX_ERR_CBOR_MISSING);
    odx_session_abort_txn(NULL, ODX_ERR_IO);

    /* Re-entrant init inside send_bytes & timeout callbacks
     * (odx_link_xfer.c:52,101,183,219,250,272,341) + f64->f32 overflow */
    odx_link_val_t v64, v32;
    v64.type = ODX_VAL_F64;
    v64.v.f64 = 1e50;
    TEST_ASSERT(odx_link_val_convert(&v64, ODX_VAL_F32, &v32) == ODX_ERR_NOT_FINITE);
    ctx.pi_rc = ODX_ERR_IO;
    lcfg.pipe_io = &pio;
    TEST_ASSERT(odx_link_init(&lnk, &lcfg) == ODX_OK);
    TEST_ASSERT(odx_send_buf(&lnk, 1U, p4, 4U, ODX_QOS_BULK, NULL, NULL) == ODX_ERR_IO);
    TEST_ASSERT(odx_send_buf_reader(&lnk, 1U, 600U, NULL, NULL, ODX_QOS_BULK, NULL, NULL) == ODX_ERR_INVALID_ARG);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_dgram_frame_edges);
    RUN_TEST(test_session_blob_proto_edges);
    return UNITY_END();
}
