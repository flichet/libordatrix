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
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_dgram.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_link.h"
#include "ordatrix/odx_persist.h"
#include "ordatrix/odx_session.h"

#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

typedef struct {
    uint8_t slots[2][512];
} pm_nv_t;

static odx_status_t pm_nv_read(void *c, uint8_t s, uint32_t off, uint8_t *dst, size_t len) {
    memcpy(dst, &((pm_nv_t *)c)->slots[s][off], len);
    return ODX_OK;
}
static odx_status_t pm_nv_write(void *c, uint8_t s, const uint8_t *src, size_t len) {
    memcpy(&((pm_nv_t *)c)->slots[s][0], src, len);
    return ODX_OK;
}

typedef struct {
    int32_t io_rc;
    odx_status_t blob_rc;
    odx_status_t single_rc;
    uint32_t tick;
} sb_ctx_t;

static int32_t sb_send_pi(void *c, const uint8_t *d, uint16_t n) {
    (void)d;
    sb_ctx_t *s = (sb_ctx_t *)c;
    return (s->io_rc < 0) ? s->io_rc : (int32_t)n;
}
static int32_t sb_send_dg(void *c, const uint8_t *f, uint16_t n) {
    (void)f;
    sb_ctx_t *s = (sb_ctx_t *)c;
    return (s->io_rc < 0) ? s->io_rc : (int32_t)n;
}
static uint32_t sb_tick(void *c) { return ((sb_ctx_t *)c)->tick; }
static odx_status_t sb_blob_start(void *c, uint16_t t, uint32_t sz, uint32_t crc) {
    (void)t;
    (void)sz;
    (void)crc;
    return ((sb_ctx_t *)c)->blob_rc;
}
static odx_status_t sb_blob_chunk(void *c, uint32_t off, const uint8_t *d, uint16_t n) {
    (void)c;
    (void)off;
    (void)d;
    (void)n;
    return ODX_OK;
}
static odx_status_t sb_buf_single(void *c, const odx_hdr_t *h, const uint8_t *d, uint16_t n) {
    (void)h;
    (void)d;
    (void)n;
    return ((sb_ctx_t *)c)->single_rc;
}
static odx_status_t pm_dummy_cmd(void *c, int64_t arg) {
    (void)c;
    (void)arg;
    return ODX_OK;
}

static void test_persist_limits_and_corruption(void) {
    pm_nv_t nv;
    memset(&nv, 0xFF, sizeof(nv));
    uint8_t scratch[512];
    const odx_persist_nv_io_t nvio = {pm_nv_read, pm_nv_write, NULL};
    odx_persist_cfg_t pcfg = {&nvio, &nv, scratch, sizeof(scratch), 0U};
    odx_persist_t pst;
    TEST_ASSERT(odx_persist_init(&pst, &pcfg) == ODX_OK);

    odx_link_t lnk;
    odx_link_cfg_t lcfg;
    odx_link_entry_t ents[9];
    odx_link_cfg_init(&lcfg, 1U, 2U);
    lcfg.entries = ents;
    lcfg.entries_cap = 9U;
    TEST_ASSERT(odx_link_init(&lnk, &lcfg) == ODX_OK);

    bool vb = true;
    int32_t vi32 = 5;
    uint32_t vu32 = 50U;
    int64_t vi64 = 100;
    uint64_t vu64 = 200U;
    float vf32 = 1.5f;
    double vf64 = 2.5;
    TEST_ASSERT(odx_link_param_reg_bool(&lnk, 100U, "b", &vb, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_bind_i32(&lnk, 101U, "i32", &vi32, -10, 10, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_bind_u32(&lnk, 102U, "u32", &vu32, 10U, 100U, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_bind_i64(&lnk, 103U, "i64", &vi64, -200, 200, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_bind_u64(&lnk, 104U, "u64", &vu64, 50U, 500U, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_bind_f32(&lnk, 105U, "f32", &vf32, -5.0f, 5.0f, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_bind_f64(&lnk, 106U, "f64", &vf64, -5.0, 5.0, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_cmd_bind(&lnk, 107U, "c", pm_dummy_cmd, NULL, 0U) == ODX_OK);

    /* Save cleanly first (also tests skipping ODX_VAL_STRING with vsz == 0) */
    TEST_ASSERT(odx_persist_save(&pst, &lnk) == ODX_OK);

    /* Load cleanly with bound pointers and in-range scalar limits */
    odx_persist_report_t rep;
    TEST_ASSERT(odx_persist_load(&pst, &lnk, &rep) == ODX_OK);
    TEST_ASSERT(rep.restored_count == 7U);

    /* Now force out-of-range in-memory during save for each scalar type */
    vi32 = 99;
    TEST_ASSERT(odx_persist_save(&pst, &lnk) == ODX_ERR_OUT_OF_RANGE);
    vi32 = 5;
    vu32 = 999U;
    TEST_ASSERT(odx_persist_save(&pst, &lnk) == ODX_ERR_OUT_OF_RANGE);
    vu32 = 50U;
    vi64 = -999;
    TEST_ASSERT(odx_persist_save(&pst, &lnk) == ODX_ERR_OUT_OF_RANGE);
    vi64 = 100;
    vu64 = 999U;
    TEST_ASSERT(odx_persist_save(&pst, &lnk) == ODX_ERR_OUT_OF_RANGE);
    vu64 = 200U;
    vf32 = 99.0f;
    TEST_ASSERT(odx_persist_save(&pst, &lnk) == ODX_ERR_OUT_OF_RANGE);
    vf32 = 1.5f;
    vf64 = -99.0;
    TEST_ASSERT(odx_persist_save(&pst, &lnk) == ODX_ERR_OUT_OF_RANGE);
    vf64 = 2.5;
    ents[0].flags |= ODX_LINK_LIMITS;
    ents[0].min_val.v.b = false;
    ents[0].max_val.v.b = false;
    TEST_ASSERT(odx_persist_save(&pst, &lnk) == ODX_ERR_OUT_OF_RANGE);
    ents[0].flags &= (uint8_t)((~(uint32_t)ODX_LINK_LIMITS) & 0xFFU);

    /* Out-of-range on load for bool & f64 (<min, >max) + NaN f64 */
    ents[0].flags |= ODX_LINK_LIMITS;
    ents[6].min_val.v.f64 = 10.0;
    TEST_ASSERT(odx_persist_load(&pst, &lnk, &rep) == ODX_OK);
    TEST_ASSERT(rep.skipped_count >= 2U);
    ents[0].flags &= (uint8_t)((~(uint32_t)ODX_LINK_LIMITS) & 0xFFU);

    /* Invalid handle checks */
    odx_persist_t uninit;
    memset(&uninit, 0, sizeof(uninit));
    TEST_ASSERT(odx_persist_save(&uninit, &lnk) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_persist_load(&uninit, &lnk, &rep) == ODX_ERR_INVALID_ARG);

    /* Corrupt stored version / generation == 0 / record vtype on slot 0 */
    odx_le_write_u32(&nv.slots[0][8], 0U);
    TEST_ASSERT(odx_persist_load(&pst, &lnk, &rep) == ODX_ERR_NOT_FOUND);
    odx_le_write_u16(&nv.slots[0][4], 2U);
    TEST_ASSERT(odx_persist_load(&pst, &lnk, &rep) == ODX_ERR_NOT_FOUND);
}

static void test_sbo_blob_and_dgram_edges(void) {
    sb_ctx_t ctx = {0, ODX_OK, ODX_OK, 10U};
    odx_pipe_io_t pio = {sb_send_pi, sb_tick, NULL};
    odx_app_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_blob_start = sb_blob_start;
    cbs.on_blob_chunk = sb_blob_chunk;
    cbs.on_buf_single = sb_buf_single;
    uint8_t rxb[256], txb[256];
    odx_session_t s;
    odx_session_cfg_t sc;
    memset(&sc, 0, sizeof(sc));
    sc.io = &pio;
    sc.io_ctx = &ctx;
    sc.callbacks = &cbs;
    sc.app_ctx = &ctx;
    sc.rx_buf = rxb;
    sc.rx_buf_cap = sizeof(rxb);
    sc.tx_buf = txb;
    sc.tx_buf_cap = sizeof(txb);
    sc.node_id = 1U;
    sc.boot_id = 1U;
    sc.max_frame_size = 128U;
    TEST_ASSERT(odx_session_init(&s, &sc) == ODX_OK);

    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    uint8_t p12[16] = {0};
    /* Blob start non-zero total_size triggering on_blob_start TX_BUSY & OUT_OF_RANGE, then OK &
     * abort */
    odx_le_write_u32(&p12[0], 4U);
    odx_le_write_u32(&p12[4], odx_crc32c("abcd", 4U));
    h.msg_type = ODX_MSG_BLOB_START;
    h.schema_or_cmd = 1U;
    h.seq_or_req_id = 1U;
    h.payload_len = ODX_BLOB_START_HDR_SIZE;
    ctx.blob_rc = ODX_ERR_TX_BUSY;
    TEST_ASSERT(odx_blob_handle_frame(&s, &h, p12) == ODX_ERR_TX_BUSY);
    ctx.blob_rc = ODX_ERR_OUT_OF_RANGE;
    TEST_ASSERT(odx_blob_handle_frame(&s, &h, p12) == ODX_ERR_OUT_OF_RANGE);
    ctx.blob_rc = ODX_OK;
    TEST_ASSERT(odx_blob_handle_frame(&s, &h, p12) == ODX_OK);
    TEST_ASSERT(odx_blob_handle_frame(&s, &h, NULL) == ODX_ERR_BAD_LENGTH);
    /* Chunk + Finish CRC mismatch (while active), then NULL payloads */
    h.msg_type = ODX_MSG_BLOB_CHUNK;
    h.payload_len = ODX_BLOB_CHUNK_HDR_SIZE + 4U;
    odx_le_write_u32(&p12[0], 0U);
    odx_le_write_u16(&p12[4], 4U);
    const uint8_t chunk[4] = {'w', 'x', 'y', 'z'};
    memcpy(&p12[8], chunk, sizeof(chunk));
    TEST_ASSERT(odx_blob_handle_frame(&s, &h, p12) == ODX_OK);
    h.msg_type = ODX_MSG_BLOB_FINISH;
    h.payload_len = ODX_BLOB_FINISH_HDR_SIZE;
    odx_le_write_u32(&p12[0], 4U);
    odx_le_write_u32(&p12[4], odx_crc32c(chunk, sizeof(chunk)));
    TEST_ASSERT(odx_blob_handle_frame(&s, &h, p12) == ODX_ERR_BLOB_CRC);
    odx_le_write_u32(&p12[0], 4U);
    h.msg_type = ODX_MSG_BLOB_START;
    h.payload_len = ODX_BLOB_START_HDR_SIZE;
    TEST_ASSERT(odx_blob_handle_frame(&s, &h, p12) == ODX_OK);
    h.msg_type = ODX_MSG_BLOB_CHUNK;
    h.payload_len = ODX_BLOB_CHUNK_HDR_SIZE + 4U;
    TEST_ASSERT(odx_blob_handle_frame(&s, &h, NULL) == ODX_ERR_BAD_LENGTH);
    odx_le_write_u32(&p12[0], 4U);
    h.msg_type = ODX_MSG_BLOB_START;
    h.payload_len = ODX_BLOB_START_HDR_SIZE;
    TEST_ASSERT(odx_blob_handle_frame(&s, &h, p12) == ODX_OK);
    h.msg_type = ODX_MSG_BLOB_FINISH;
    h.payload_len = ODX_BLOB_FINISH_HDR_SIZE;
    TEST_ASSERT(odx_blob_handle_frame(&s, &h, NULL) == ODX_ERR_BAD_LENGTH);
    h.msg_type = ODX_MSG_BLOB_ABORT;
    h.payload_len = ODX_BLOB_ABORT_HDR_SIZE;
    TEST_ASSERT(odx_blob_handle_frame(&s, &h, NULL) == ODX_ERR_BAD_LENGTH);

    /* SBO: buf_single TX_BUSY, idempotent replay, NULL callbacks */
    h.msg_type = ODX_MSG_BUF_SINGLE;
    h.seq_or_req_id = 42U;
    h.schema_or_cmd = 1U;
    h.payload_len = 4U;
    ctx.single_rc = ODX_ERR_TX_BUSY;
    odx_session_handle_buf_single(&s, &h, p12, 10U);
    odx_session_handle_buf_single(&s, &h, p12, 10U); /* idempotent hit */
    s.cfg.callbacks = NULL;
    h.seq_or_req_id = 43U;
    odx_session_handle_buf_single(&s, &h, p12, 10U);
    h.msg_type = ODX_MSG_CMD_COMMIT;
    h.seq_or_req_id = 44U;
    odx_session_handle_cmd_commit(&s, &h, NULL, 10U);

    /* Dgram TX/RX edge branches */
    TEST_ASSERT(odx_dgram_tx_get_dst_node_id(NULL) == 0U);
    odx_dgram_io_t dio = {sb_send_dg, sb_tick, NULL};
    uint8_t dtxb[128], frbuf[128];
    odx_dgram_tx_t tx;
    odx_dgram_tx_cfg_t dtc = {0};
    dtc.io = &dio;
    dtc.io_ctx = &ctx;
    dtc.tx_buf = dtxb;
    dtc.tx_buf_cap = sizeof(dtxb);
    dtc.node_id = 1U;
    dtc.boot_id = 1U;
    dtc.flush_interval_ms = 50U;
    dtc.max_frame_size = 128U;
    TEST_ASSERT(odx_dgram_tx_init(&tx, &dtc) == ODX_OK);
    TEST_ASSERT(odx_dgram_tx_configure_mtu(&tx, 32U, ODX_CRC32C, false) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_dgram_tx_configure_mtu(&tx, 8192U, ODX_CRC32C, false) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_dgram_push_record(&tx, 10U, 10U, p12, 4U) == ODX_OK);
    ctx.io_rc = ODX_ERR_IO;
    TEST_ASSERT(odx_dgram_push_record(&tx, 11U, 10U, p12, 4U) == ODX_ERR_IO);

    odx_dgram_rx_t rx;
    odx_dgram_rx_cfg_t drc = {0};
    drc.io = &dio;
    drc.app_ctx = &ctx;
    drc.reasm_buf = frbuf;
    drc.reasm_buf_cap = sizeof(frbuf);
    drc.expected_node_id = 2U;
    drc.max_frame_size = 128U;
    TEST_ASSERT(odx_dgram_rx_init(&rx, &drc) == ODX_OK);
    odx_dgram_rx_set_local_node_id(&rx, 5U);
    uint8_t fwire[160];
    uint16_t flen = 0U;
    odx_hdr_t dh = {0};
    dh.magic = ODX_FRAME_MAGIC;
    dh.proto_ver = ODX_PROTO_VERSION;
    dh.msg_type = ODX_MSG_TELEMETRY_FRAG;
    dh.node_id = 2U;
    dh.boot_id = 1U;
    dh.flags = odx_flags_with_crc_profile(0U, ODX_CRC32C);
    dh.payload_len = ODX_DGRAM_FRAG_HDR_SIZE + 4U;
    uint8_t fpl[ODX_DGRAM_FRAG_HDR_SIZE + 100U] = {0};
    TEST_ASSERT(odx_frame_encode(ODX_CHANNEL_UNIFIED, 128U, &dh, fpl, fwire, sizeof(fwire), &flen, NULL) == ODX_OK);
    TEST_ASSERT(odx_dgram_feed(&rx, fwire, flen, 10U) == ODX_ERR_BAD_LENGTH);
    dh.node_id = 99U;
    TEST_ASSERT(odx_frame_encode(ODX_CHANNEL_UNIFIED, 128U, &dh, fpl, fwire, sizeof(fwire), &flen, NULL) == ODX_OK);
    TEST_ASSERT(odx_dgram_feed(&rx, fwire, flen, 10U) == ODX_ERR_BAD_NODE_ID);
    dh.node_id = 2U;
    dh.msg_type = ODX_MSG_TELEMETRY_BATCH;
    dh.payload_len = 8U;
    TEST_ASSERT(odx_frame_encode_addressed(ODX_CHANNEL_UNIFIED, 128U, &dh, 9U, fpl, fwire, sizeof(fwire), &flen,
                                           NULL) == ODX_OK);
    TEST_ASSERT(odx_dgram_feed(&rx, fwire, flen, 10U) == ODX_OK);

    /* Dgram overlapping incomplete frag mismatch & frag reset */
    uint16_t md = rx.effective_frag_max_data;
    dh.msg_type = ODX_MSG_TELEMETRY_FRAG;
    dh.seq_or_req_id = 10U;
    dh.payload_len = (uint16_t)(ODX_DGRAM_FRAG_HDR_SIZE + md);
    odx_le_write_u32(&fpl[0], 1U);
    odx_le_write_u16(&fpl[4], (uint16_t)(md + 4U));
    odx_le_write_u16(&fpl[6], 0U);
    odx_le_write_u16(&fpl[8], 2U);
    odx_le_write_u16(&fpl[10], 10U);
    TEST_ASSERT(odx_frame_encode(ODX_CHANNEL_UNIFIED, 128U, &dh, fpl, fwire, sizeof(fwire), &flen, NULL) == ODX_OK);
    TEST_ASSERT(odx_dgram_feed(&rx, fwire, flen, 11U) == ODX_OK);
    dh.seq_or_req_id = 11U;
    dh.payload_len = (uint16_t)(ODX_DGRAM_FRAG_HDR_SIZE + 5U);
    odx_le_write_u16(&fpl[4], (uint16_t)(md + 5U));
    odx_le_write_u16(&fpl[6], 1U);
    TEST_ASSERT(odx_frame_encode(ODX_CHANNEL_UNIFIED, 128U, &dh, fpl, fwire, sizeof(fwire), &flen, NULL) == ODX_OK);
    TEST_ASSERT(odx_dgram_feed(&rx, fwire, flen, 12U) == ODX_ERR_BAD_LENGTH);
    TEST_ASSERT(rx.stats.frames_dropped_frag >= 1U);
    dh.seq_or_req_id = 12U;
    dh.payload_len = (uint16_t)(ODX_DGRAM_FRAG_HDR_SIZE + 4U);
    odx_le_write_u32(&fpl[0], 2U);
    odx_le_write_u16(&fpl[4], 4U);
    odx_le_write_u16(&fpl[6], 0U);
    odx_le_write_u16(&fpl[8], 1U);
    TEST_ASSERT(odx_frame_encode(ODX_CHANNEL_UNIFIED, 128U, &dh, fpl, fwire, sizeof(fwire), &flen, NULL) == ODX_OK);
    TEST_ASSERT(odx_dgram_feed(&rx, fwire, flen, 13U) == ODX_OK);
    TEST_ASSERT(rx.stats.frames_dropped_frag >= 2U);
}

static void pm_done(void *c, const odx_cmd_result_t *res) {
    (void)res;
    ((sb_ctx_t *)c)->tick++;
}
static int32_t pm_ok_rdr(void *c, uint32_t off, uint8_t *dst, uint16_t len) {
    (void)c;
    (void)off;
    memset(dst, 0x55, len);
    return (int32_t)len;
}
static odx_status_t pm_fill_small(void *c, uint8_t *out, uint16_t cap, uint16_t *out_len) {
    (void)c;
    (void)cap;
    out[0] = 0xA0U;
    *out_len = 1U;
    return ODX_OK;
}

static void test_xfer_client_link_edges(void) {
    sb_ctx_t ctx = {0, ODX_OK, ODX_OK, 10U};
    odx_pipe_io_t pio = {sb_send_pi, NULL, NULL};
    odx_dgram_io_t dio = {sb_send_dg, NULL, NULL};
    uint8_t dtx[128], prx[256], ptx[256];
    odx_link_entry_t ents[4];
    odx_link_t lnk;
    odx_link_cfg_t lc;
    odx_link_cfg_init(&lc, 1U, 10U);
    lc.dgram_io = &dio;
    lc.dgram_io_ctx = &ctx;
    lc.pipe_io = &pio;
    lc.pipe_io_ctx = &ctx;
    lc.dgram_tx_buf = dtx;
    lc.dgram_tx_buf_cap = sizeof(dtx);
    lc.pipe_rx_buf = prx;
    lc.pipe_rx_buf_cap = sizeof(prx);
    lc.pipe_tx_buf = ptx;
    lc.pipe_tx_buf_cap = sizeof(ptx);
    lc.entries = ents;
    lc.entries_cap = 4U;
    lc.dgram_max_frame = 128U;
    lc.pipe_max_frame = 128U;
    TEST_ASSERT(odx_link_init(&lnk, &lc) == ODX_OK);

    /* Clockless xfer_now_ms (before & after poll), slot failure cleanup, reader TX_BUSY & ERR_IO */
    const uint8_t b4[4] = {1, 2, 3, 4};
    ctx.io_rc = ODX_ERR_IO;
    TEST_ASSERT(odx_send_buf(&lnk, 1U, b4, 4U, ODX_QOS_BULK, pm_done, &ctx) == ODX_ERR_IO);
    ctx.io_rc = 0;
    TEST_ASSERT(odx_link_poll(&lnk, 50U) == ODX_OK);
    TEST_ASSERT(odx_send_buf_reader(&lnk, 1U, 120U, pm_ok_rdr, NULL, ODX_QOS_BULK, pm_done, &ctx) == ODX_OK);
    /* Complete START ACK, then hit TX_BUSY & ERR_IO on chunk + finish */
    odx_hdr_t ah = {0};
    ah.msg_type = ODX_MSG_ACK;
    ah.flags = ODX_FLAG_IS_RESPONSE;
    ah.seq_or_req_id = lnk.tx_xfer.req_id;
    TEST_ASSERT(odx_link_xfer_on_response(&lnk, &ah, NULL, 0U));
    lnk.session.tx_flushing = true;
    lnk.session.tx_count = lnk.session.cfg.tx_buf_cap;
    odx_link_xfer_poll(&lnk, 60U); /* tx_begin != OK (TX_BUSY) */
    lnk.session.tx_flushing = false;
    lnk.session.tx_count = 0U;
    ctx.io_rc = ODX_ERR_TX_BUSY;
    odx_link_xfer_poll(&lnk, 61U); /* chunk tx_finish TX_BUSY restores offset */
    ctx.io_rc = 0;
    odx_link_xfer_poll(&lnk, 62U); /* chunk 0 succeeds -> wait_chunk_ack */
    ah.seq_or_req_id = lnk.tx_xfer.req_id;
    TEST_ASSERT(odx_link_xfer_on_response(&lnk, &ah, NULL, 0U));
    odx_link_xfer_poll(&lnk, 63U); /* chunk 1 succeeds -> wait_chunk_ack */
    ah.seq_or_req_id = lnk.tx_xfer.req_id;
    TEST_ASSERT(odx_link_xfer_on_response(&lnk, &ah, NULL, 0U));
    ctx.io_rc = ODX_ERR_IO;
    odx_link_xfer_poll(&lnk, 64U); /* finish frame fails ERR_IO -> aborts xfer & calls pm_done */
    TEST_ASSERT(!lnk.tx_xfer.active);
    ctx.io_rc = 0;

    /* NACK response terminating active xfer */
    TEST_ASSERT(odx_send_buf_reader(&lnk, 1U, 120U, pm_ok_rdr, NULL, ODX_QOS_BULK, NULL, NULL) == ODX_OK);
    ah.msg_type = ODX_MSG_NACK;
    ah.seq_or_req_id = lnk.tx_xfer.req_id;
    TEST_ASSERT(odx_link_xfer_on_response(&lnk, &ah, NULL, 0U));

    /* Session exec_fill non-empty payload + out_req_id + send fail cleanup + bad ACK payload */
    uint32_t out_rid = 0U;
    TEST_ASSERT(odx_session_exec_fill(&lnk.session, false, 1U, pm_fill_small, NULL, 100U, NULL, NULL, &out_rid) ==
                ODX_OK);
    TEST_ASSERT(out_rid != 0U);
    ah.msg_type = ODX_MSG_ACK;
    ah.seq_or_req_id = lnk.session.pending_req.req_id;
    uint8_t bad_ack[2] = {0};
    odx_session_dispatch_frame(&lnk.session, &ah, bad_ack, 70U, ODX_CRC32C);
    odx_session_cancel_txn(&lnk.session);
    ctx.io_rc = ODX_ERR_IO;
    TEST_ASSERT(odx_session_exec_fill(&lnk.session, false, 1U, pm_fill_small, NULL, 100U, NULL, NULL, &out_rid) ==
                ODX_ERR_IO);
    ctx.io_rc = 0;

    /* Unified TELEMETRY_FRAG tx_count > 0 overflow -> TX_BUSY + first_poll rx/txn/stalled clock
     * init */
    odx_link_t ulnk;
    odx_link_cfg_t uc;
    odx_link_cfg_init(&uc, 1U, 10U);
    uc.pipe_io = &pio;
    uc.pipe_io_ctx = &ctx;
    uc.dgram_tx_buf = dtx;
    uc.dgram_tx_buf_cap = sizeof(dtx);
    uc.pipe_rx_buf = prx;
    uc.pipe_rx_buf_cap = sizeof(prx);
    uc.pipe_tx_buf = ptx;
    uc.pipe_tx_buf_cap = sizeof(ptx);
    uc.dgram_max_frame = 128U;
    uc.pipe_max_frame = 128U;
    TEST_ASSERT(odx_link_init(&ulnk, &uc) == ODX_OK);
    ulnk.session.rx_count = 1U;
    ulnk.session.tx_flush_stalled = true;
    ulnk.session.pending_req.active = true;
    ulnk.session.client_txn.state = (uint8_t)ODX_TXN_WAIT_EXEC_ACK;
    TEST_ASSERT(odx_session_poll(&ulnk.session, 100U) == ODX_OK);
    uint8_t fg[64] = {0};
    odx_hdr_t fgh = {0};
    fgh.magic = ODX_FRAME_MAGIC;
    fgh.proto_ver = ODX_PROTO_VERSION;
    fgh.msg_type = ODX_MSG_TELEMETRY_FRAG;
    fgh.node_id = 1U;
    fgh.boot_id = 10U;
    fgh.flags = odx_flags_with_crc_profile(0U, ODX_CRC32C);
    fgh.payload_len = ODX_DGRAM_FRAG_HDR_SIZE + 8U;
    uint8_t fgp[ODX_DGRAM_FRAG_HDR_SIZE + 8U] = {0};
    odx_le_write_u16(&fgp[4], 400U);
    odx_le_write_u16(&fgp[6], 0U);
    odx_le_write_u16(&fgp[8], 4U);
    uint16_t fglen = 0U;
    TEST_ASSERT(odx_frame_encode(ODX_CHANNEL_UNIFIED, 128U, &fgh, fgp, fg, sizeof(fg), &fglen, NULL) == ODX_OK);
    ulnk.session.tx_count = 10U;
    TEST_ASSERT(ulnk.unified_dgram_io.send_dgram(&ulnk, fg, fglen) == (int32_t)ODX_ERR_TX_BUSY);

    /* Hello schema read edges: NULL, dst_node_id != 0, tiny MTU */
    uint8_t hb[128];
    uint16_t hlen = sizeof(hb);
    TEST_ASSERT(odx_link_on_schema_read(NULL, ODX_LINK_SYS_HELLO, hb, &hlen) == ODX_ERR_INVALID_ARG);
    odx_session_set_dst_node_id(&lnk.session, 5U);
    hlen = sizeof(hb);
    TEST_ASSERT(odx_link_on_schema_read(&lnk, ODX_LINK_SYS_HELLO, hb, &hlen) == ODX_OK);
    lnk.session.effective_max_frame = 16U;
    hlen = 16U;
    TEST_ASSERT(odx_link_on_schema_read(&lnk, ODX_LINK_SYS_HELLO, hb, &hlen) != ODX_OK);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_persist_limits_and_corruption);
    RUN_TEST(test_sbo_blob_and_dgram_edges);
    RUN_TEST(test_xfer_client_link_edges);
    return UNITY_END();
}
