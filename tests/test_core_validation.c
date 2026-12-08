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
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_dgram.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_io.h"
#include "ordatrix/odx_link.h"
#include "ordatrix/odx_schema.h"
#include "ordatrix/odx_session.h"
#include "ordatrix/odx_xfer.h"

#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

typedef struct {
    uint32_t tick;
    int32_t dgram_rc;
    int32_t pipe_rc;
    int tr_ready;
    int done_cnt;
    odx_status_t last_done;
} core_ctx_t;

static int32_t c_send_dg(void *ctx, const uint8_t *f, uint16_t n) {
    (void)f;
    core_ctx_t *c = (core_ctx_t *)ctx;
    return (c->dgram_rc < 0) ? c->dgram_rc : (int32_t)n;
}
static int32_t c_send_pi(void *ctx, const uint8_t *d, uint16_t n) {
    (void)d;
    core_ctx_t *c = (core_ctx_t *)ctx;
    return (c->pipe_rc < 0) ? c->pipe_rc : (int32_t)n;
}
static uint32_t c_tick(void *ctx) { return ((core_ctx_t *)ctx)->tick; }
static bool c_ready(void *ctx) { return ((core_ctx_t *)ctx)->tr_ready != 0; }
static uint32_t c_crc(odx_crc_profile_t p, const void *d, size_t n) { return odx_crc_compute(p, d, n); }
static void c_done(void *ctx, const odx_cmd_result_t *res) {
    core_ctx_t *c = (core_ctx_t *)ctx;
    c->done_cnt++;
    c->last_done = res->status;
}
static int32_t c_reader_err(void *ctx, uint32_t off, uint8_t *dst, uint16_t len) {
    (void)ctx;
    (void)off;
    (void)dst;
    (void)len;
    return (int32_t)ODX_ERR_IO;
}
static odx_status_t c_blob_commit(void *ctx, uint16_t id, uint32_t sz, uint32_t crc) {
    (void)ctx;
    (void)id;
    (void)sz;
    (void)crc;
    return ODX_OK;
}
static odx_status_t c_blob_chunk_ok(void *ctx, uint16_t id, uint32_t off, const uint8_t *d, uint16_t n) {
    (void)ctx;
    (void)id;
    (void)off;
    (void)d;
    (void)n;
    return ODX_OK;
}
static odx_status_t c_fill_fail(void *ctx, uint8_t *out, uint16_t cap, uint16_t *out_len) {
    (void)ctx;
    (void)out;
    (void)cap;
    (void)out_len;
    return ODX_ERR_REJECTED;
}
static odx_status_t c_fill_empty(void *ctx, uint8_t *out, uint16_t cap, uint16_t *out_len) {
    (void)ctx;
    (void)out;
    (void)cap;
    *out_len = 0U;
    return ODX_OK;
}

static void init_full_link(odx_link_t *lnk, core_ctx_t *ctx, odx_dgram_io_t *dio, odx_pipe_io_t *pio, uint8_t *dtx,
                           uint8_t *prx, uint8_t *ptx, odx_link_entry_t *ents, bool no_clock) {
    dio->send_dgram = c_send_dg;
    dio->get_tick_ms = no_clock ? NULL : c_tick;
    dio->crc = NULL;
    pio->send_bytes = c_send_pi;
    pio->get_tick_ms = no_clock ? NULL : c_tick;
    pio->crc = NULL;
    odx_link_cfg_t cfg;
    odx_link_cfg_init(&cfg, 1U, 100U);
    cfg.dgram_io = dio;
    cfg.dgram_io_ctx = ctx;
    cfg.pipe_io = pio;
    cfg.pipe_io_ctx = ctx;
    cfg.dgram_tx_buf = dtx;
    cfg.dgram_tx_buf_cap = 128U;
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = 256U;
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = 256U;
    cfg.entries = ents;
    cfg.entries_cap = 8U;
    cfg.dgram_max_frame = 128U;
    cfg.pipe_max_frame = 128U;
    cfg.pipe_req_timeout_ms = 0U;
    TEST_ASSERT(odx_link_init(lnk, &cfg) == ODX_OK);
}

static void test_xfer_validation(void) {
    core_ctx_t ctx = {10U, 0, 0, 1, 0, ODX_OK};
    odx_dgram_io_t dio;
    odx_pipe_io_t pio;
    uint8_t dtx[128], prx[256], ptx[256], rxbuf[32];
    odx_link_entry_t ents[8];
    odx_link_t lnk, dg_only;
    init_full_link(&lnk, &ctx, &dio, &pio, dtx, prx, ptx, ents, true);

    odx_link_cfg_t dcfg;
    odx_link_cfg_init(&dcfg, 2U, 200U);
    dcfg.dgram_io = &dio;
    dcfg.dgram_io_ctx = &ctx;
    dcfg.dgram_tx_buf = dtx;
    dcfg.dgram_tx_buf_cap = sizeof(dtx);
    dcfg.dgram_max_frame = 128U;
    TEST_ASSERT(odx_link_init(&dg_only, &dcfg) == ODX_OK);

    const uint8_t pay[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    TEST_ASSERT(odx_send_buf(NULL, 1U, pay, 4U, 0U, c_done, &ctx) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_send_buf(&dg_only, 1U, pay, 4U, 0U, c_done, &ctx) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_send_buf(&lnk, 1U, NULL, 4U, 0U, c_done, &ctx) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_send_buf(&lnk, 0U, pay, 4U, 0U, c_done, &ctx) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_send_buf(&lnk, 0x8000U, pay, 4U, 0U, c_done, &ctx) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_send_buf_reader(NULL, 1U, 10U, c_reader_err, &ctx, 0U, NULL, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_send_buf_reader(&dg_only, 1U, 10U, c_reader_err, &ctx, 0U, NULL, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_send_buf_reader(&lnk, 1U, 10U, NULL, &ctx, 0U, NULL, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_send_buf_reader(&lnk, 0U, 10U, c_reader_err, &ctx, 0U, NULL, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_send_buf_reader(&lnk, 0x8000U, 10U, c_reader_err, &ctx, 0U, NULL, NULL) == ODX_ERR_INVALID_ARG);

    /* Single TX with NULL done callback + expiry after default 1000ms timeout + no_clock */
    TEST_ASSERT(odx_send_buf(&lnk, 1U, pay, 4U, 0U, NULL, NULL) == ODX_OK);
    TEST_ASSERT(odx_link_poll(&lnk, 2000U) == ODX_OK);
    /* Re-arm full clock link for chunked reader error & on_response failure validation */
    init_full_link(&lnk, &ctx, &dio, &pio, dtx, prx, ptx, ents, false);
    TEST_ASSERT(odx_send_buf_reader(&lnk, 1U, 200U, c_reader_err, &ctx, 0U, c_done, &ctx) == ODX_OK);
    odx_hdr_t rhdr;
    memset(&rhdr, 0, sizeof(rhdr));
    rhdr.msg_type = ODX_MSG_ACK;
    rhdr.flags = ODX_FLAG_NONE;
    TEST_ASSERT(!odx_link_xfer_on_response(NULL, &rhdr, pay, 4U));
    TEST_ASSERT(!odx_link_xfer_on_response(&lnk, NULL, pay, 4U));
    TEST_ASSERT(!odx_link_xfer_on_response(&lnk, &rhdr, pay, 4U));
    rhdr.flags = ODX_FLAG_IS_RESPONSE;
    rhdr.seq_or_req_id = lnk.tx_xfer.req_id;
    TEST_ASSERT(odx_link_xfer_on_response(&lnk, &rhdr, NULL, 4U));
    /* Clear active xfer and test rx guards directly via internal header */
    odx_link_xfer_abort_tx(&lnk, ODX_ERR_TIMEOUT);
    odx_link_xfer_abort_tx(NULL, ODX_ERR_TIMEOUT);
    TEST_ASSERT(odx_buf_bind(&lnk, 1U, "b", rxbuf, sizeof(rxbuf), ODX_RW, NULL, NULL) == ODX_OK);
    TEST_ASSERT(odx_blob_bind_sink(&lnk, 2U, "s", ODX_RW, c_blob_chunk_ok, NULL, NULL, NULL) == ODX_OK);
    rhdr.schema_or_cmd = 1U;
    TEST_ASSERT(odx_link_on_buf_single(NULL, &rhdr, pay, 4U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_on_buf_single(&lnk, NULL, pay, 4U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_on_blob_start(&lnk, 1U, 8U, 0U) == ODX_OK);
    TEST_ASSERT(odx_link_on_buf_single(&lnk, &rhdr, pay, 4U) == ODX_ERR_BLOB_STATE);
    TEST_ASSERT(odx_link_on_blob_start(NULL, 1U, 8U, 0U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_on_blob_chunk(NULL, 0U, pay, 4U) == ODX_ERR_BLOB_STATE);
    TEST_ASSERT(odx_link_on_blob_chunk(&lnk, 100U, pay, 4U) == ODX_ERR_TOO_LARGE);
    lnk.rx_xfer.entry_id = 99U;
    TEST_ASSERT(odx_link_on_blob_chunk(&lnk, 0U, pay, 4U) == ODX_ERR_BLOB_STATE);
    TEST_ASSERT(odx_link_on_blob_finish(&lnk, 99U, 8U, 0U) == ODX_ERR_BLOB_STATE);
    odx_link_on_blob_abort(NULL, 1U, ODX_ERR_IO);
    odx_link_on_blob_abort(&lnk, 99U, ODX_ERR_IO);
    lnk.rx_xfer.entry_id = 2U;
    TEST_ASSERT(odx_link_on_blob_finish(NULL, 2U, 8U, 0U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_on_blob_finish(&lnk, 2U, 8U, 0U) == ODX_OK);
    TEST_ASSERT(odx_blob_bind_sink(&lnk, 3U, "s2", ODX_RW, c_blob_chunk_ok, c_blob_commit, NULL, NULL) == ODX_OK);
    lnk.rx_xfer.active = false;
    odx_link_note_congestion(NULL);
    odx_link_note_healthy_tx(NULL);
}

static void test_hello_ctrl_transport_validation(void) {
    core_ctx_t ctx = {10U, 0, 0, 0, 0, ODX_OK};
    odx_dgram_io_t dio;
    odx_pipe_io_t pio;
    uint8_t dtx[128], prx[256], ptx[256];
    odx_link_entry_t ents[8];
    odx_link_t lnk;
    init_full_link(&lnk, &ctx, &dio, &pio, dtx, prx, ptx, ents, false);

    uint16_t dm = 0U, pm = 0U;
    lnk.cfg.dgram_tx_buf_cap = 64U;
    lnk.cfg.dgram_max_frame = 256U;
    lnk.unified_mode = true;
    lnk.session.effective_max_frame = 64U;
    odx_link_local_caps(&lnk, &dm, &pm);
    TEST_ASSERT(dm == 64U);
    TEST_ASSERT(odx_link_apply_negotiation(NULL, 128U, 128U, ODX_CRC32C, false, true) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_apply_negotiation(&lnk, 10U, 128U, ODX_CRC32C, false, true) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_apply_negotiation(&lnk, 128U, 10U, ODX_CRC32C, false, true) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_apply_negotiation(&lnk, 4096U, 4096U, ODX_CRC32C, false, true) == ODX_OK);
    lnk.session.cfg.tx_buf_cap = 16U;
    TEST_ASSERT(odx_link_apply_negotiation(&lnk, 128U, 128U, ODX_CRC32C, false, true) != ODX_OK);

    TEST_ASSERT(odx_link_handle_hello_cmd(&lnk, NULL, 1U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_handle_hello_cmd(&lnk, dtx, 0U) == ODX_ERR_INVALID_ARG);
    static const uint8_t dup_hello[] = {0xA2U, 0x63U, 'c', 'r', 'c', 0x01U, 0x63U, 'c', 'r', 'c', 0x02U};
    TEST_ASSERT(odx_link_handle_hello_cmd(&lnk, dup_hello, sizeof(dup_hello)) == ODX_ERR_CBOR_SYNTAX);
    static const uint8_t bad_crc_hello[] = {0xA1U, 0x63U, 'c', 'r', 'c', 0x18U, 0x63U};
    TEST_ASSERT(odx_link_handle_hello_cmd(&lnk, bad_crc_hello, sizeof(bad_crc_hello)) == ODX_ERR_REJECTED);

    init_full_link(&lnk, &ctx, &dio, &pio, dtx, prx, ptx, ents, false);
    TEST_ASSERT(odx_link_stream_set_period(NULL, 1U, 100U, 100U, NULL, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_stream_set_period(&lnk, 0U, 100U, 100U, NULL, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_stream_set_period(&lnk, 0x8000U, 100U, 100U, NULL, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_handle_stream_cfg(NULL, dtx, 2U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_handle_stream_cfg(&lnk, NULL, 2U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_handle_stream_cfg(&lnk, dtx, 0U) == ODX_ERR_INVALID_ARG);
    static const uint8_t scfg_trail[] = {0xA0U, 0x00U};
    TEST_ASSERT(odx_link_handle_stream_cfg(&lnk, scfg_trail, sizeof(scfg_trail)) == ODX_ERR_CBOR_SYNTAX);
    static const uint8_t scfg_missing[] = {0xA1U, 0x61U, 'i', 0x01U};
    TEST_ASSERT(odx_link_handle_stream_cfg(&lnk, scfg_missing, sizeof(scfg_missing)) == ODX_ERR_CBOR_MISSING);

    /* Transport bridge NULL/missing & congestion flush validation */
    odx_transport_t tr = {c_send_dg, c_send_pi, NULL, NULL, c_crc, c_ready, ODX_TRANSPORT_CAP_NONE};
    odx_link_cfg_t tcfg;
    odx_link_cfg_init(&tcfg, 3U, 300U);
    tcfg.transport = &tr;
    tcfg.transport_ctx = &ctx;
    tcfg.dgram_tx_buf = dtx;
    tcfg.dgram_tx_buf_cap = sizeof(dtx);
    tcfg.pipe_rx_buf = prx;
    tcfg.pipe_rx_buf_cap = sizeof(prx);
    tcfg.pipe_tx_buf = ptx;
    tcfg.pipe_tx_buf_cap = sizeof(ptx);
    tcfg.entries = ents;
    tcfg.entries_cap = 8U;
    tcfg.dgram_max_frame = 128U;
    tcfg.pipe_max_frame = 128U;
    TEST_ASSERT(odx_link_init(&lnk, &tcfg) == ODX_OK);
    tr.send_fast = NULL;
    tr.send_reliable = NULL;
    TEST_ASSERT(lnk.dgram_bridge_io.send_dgram(&lnk, dtx, 4U) == (int32_t)ODX_ERR_IO);
    TEST_ASSERT(lnk.pipe_bridge_io.send_bytes(&lnk, ptx, 4U) == (int32_t)ODX_ERR_IO);
    TEST_ASSERT(odx_transport_crc(&tr, ODX_CRC32C, "abc", 3U) == odx_crc32c("abc", 3U));
    TEST_ASSERT(!odx_transport_is_ready(&tr, &ctx));
    TEST_ASSERT(!odx_transport_is_ready(NULL, &ctx));
    tr.is_ready = NULL;
    TEST_ASSERT(!odx_transport_is_ready(&tr, &ctx));
    (void)odx_link_next_wait(&lnk, 10U);
    lnk.circuit_tripped = true;
    TEST_ASSERT(odx_link_cmd_send(&lnk, 1U, 0, false, 100U, NULL, NULL) != ODX_OK);

    /* Bridge NULL & clockless edges + bool limits catalog hash */
    TEST_ASSERT(lnk.dgram_bridge_io.send_dgram(NULL, dtx, 4U) == (int32_t)ODX_ERR_IO);
    TEST_ASSERT(lnk.pipe_bridge_io.send_bytes(NULL, ptx, 4U) == (int32_t)ODX_ERR_IO);
    init_full_link(&lnk, &ctx, &dio, &pio, dtx, prx, ptx, ents, false);
    TEST_ASSERT(lnk.transport_bridge.get_tick_ms(NULL) == 0U);
    pio.get_tick_ms = NULL;
    TEST_ASSERT(lnk.transport_bridge.get_tick_ms(&lnk) == ctx.tick);
    dio.get_tick_ms = NULL;
    TEST_ASSERT(lnk.transport_bridge.get_tick_ms(&lnk) == 0U);
    lnk.cfg.dgram_io = NULL;
    lnk.cfg.pipe_io = NULL;
    TEST_ASSERT(lnk.transport_bridge.send_fast(&lnk, dtx, 4U) == (int32_t)ODX_ERR_IO);
    TEST_ASSERT(lnk.transport_bridge.send_reliable(&lnk, ptx, 4U) == (int32_t)ODX_ERR_IO);
    bool bval = true;
    TEST_ASSERT(odx_link_param_reg_bool(&lnk, 5U, "bl", &bval, ODX_RW) == ODX_OK);
    lnk.cfg.entries[0].flags |= ODX_LINK_LIMITS;
    TEST_ASSERT(odx_link_catalog_hash(&lnk) != 0ULL);
}

static void test_val_proto_session_validation(void) {
    uint8_t n4[4] = {0}, n8[8] = {0};
    float f32 = 0.0f;
    double f64 = 0.0;
    TEST_ASSERT(odx_f32_le_read(NULL, &f32) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_f32_le_read(n4, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_f32_le_write(NULL, 1.0f) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_f32_le_write(n4, NAN) == ODX_ERR_NOT_FINITE);
    TEST_ASSERT(odx_f64_le_read(NULL, &f64) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_f64_le_write(NULL, 1.0) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_f64_le_write(n8, INFINITY) == ODX_ERR_NOT_FINITE);
    TEST_ASSERT(odx_f32_be_read(NULL, &f32) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_f32_be_write(NULL, 1.0f) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_f32_be_write(n4, NAN) == ODX_ERR_NOT_FINITE);
    TEST_ASSERT(odx_f64_be_read(NULL, &f64) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_f64_be_write(NULL, 1.0) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_f64_be_write(n8, NAN) == ODX_ERR_NOT_FINITE);
    odx_le_write_u32(n4, 0x7FC00000U);
    TEST_ASSERT(odx_f32_le_read(n4, &f32) == ODX_ERR_NOT_FINITE);
    odx_be_write_u32(n4, 0x7FC00000U);
    TEST_ASSERT(odx_f32_be_read(n4, &f32) == ODX_ERR_NOT_FINITE);
    odx_le_write_u64(n8, 0x7FF8000000000000ULL);
    TEST_ASSERT(odx_f64_le_read(n8, &f64) == ODX_ERR_NOT_FINITE);
    odx_be_write_u64(n8, 0x7FF8000000000000ULL);
    TEST_ASSERT(odx_f64_be_read(n8, &f64) == ODX_ERR_NOT_FINITE);

    TEST_ASSERT(odx_crc32c_nibble("abc", 3U) == odx_crc32c("abc", 3U));
    TEST_ASSERT(odx_msg_type_is_valid(ODX_MSG_TELEMETRY_FRAG));
    TEST_ASSERT(odx_msg_type_is_valid(ODX_MSG_BUF_SINGLE));
    TEST_ASSERT(!odx_msg_type_is_valid(0xFFU));

    odx_link_val_t src = {.type = (uint8_t)ODX_VAL_F64, .v.f64 = NAN}, dst;
    TEST_ASSERT(odx_link_val_convert(&src, (uint8_t)ODX_VAL_F32, &dst) == ODX_ERR_NOT_FINITE);
    src.v.f64 = -1e100;
    TEST_ASSERT(odx_link_val_convert(&src, (uint8_t)ODX_VAL_F32, &dst) == ODX_ERR_NOT_FINITE);
    TEST_ASSERT(odx_link_val_convert(&src, (uint8_t)ODX_VAL_NONE, &dst) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_val_convert(&src, 99U, &dst) == ODX_ERR_INVALID_ARG);
    src.type = 99U;
    TEST_ASSERT(odx_link_val_convert(&src, (uint8_t)ODX_VAL_F64, &dst) == ODX_ERR_INVALID_ARG);
    uint8_t encb[32];
    odx_cbor_enc_t ectx;
    odx_cbor_enc_init(&ectx, encb, sizeof(encb));
    src.type = 99U;
    TEST_ASSERT(odx_link_enc_cbor_val(&ectx, &src) == ODX_ERR_INVALID_ARG);
    odx_cbor_enc_init(&ectx, encb, sizeof(encb));
    (void)odx_cbor_enc_f64(&ectx, 1e100);
    odx_cbor_dec_t dctx;
    odx_cbor_dec_init(&dctx, encb, odx_cbor_enc_size(&ectx));
    TEST_ASSERT(odx_link_dec_cbor_val(&dctx, (uint8_t)ODX_VAL_F32, &dst) == ODX_ERR_NOT_FINITE);
    static const uint8_t nan64[] = {0xFBU, 0x7FU, 0xF8U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U};
    odx_cbor_dec_init(&dctx, nan64, sizeof(nan64));
    TEST_ASSERT(odx_link_dec_cbor_val(&dctx, (uint8_t)ODX_VAL_F32, &dst) == ODX_ERR_NOT_FINITE);
    odx_cbor_dec_init(&dctx, encb, odx_cbor_enc_size(&ectx));
    TEST_ASSERT(odx_link_dec_cbor_val(&dctx, 99U, &dst) == ODX_ERR_INVALID_ARG);

    core_ctx_t ctx = {10U, 0, 0, 1, 0, ODX_OK};
    odx_dgram_io_t dio;
    odx_pipe_io_t pio;
    uint8_t dtx[128], prx[256], ptx[256];
    odx_link_entry_t ents[8];
    odx_link_t lnk;
    init_full_link(&lnk, &ctx, &dio, &pio, dtx, prx, ptx, ents, false);
    TEST_ASSERT(odx_link_set_unit(NULL, 1U, ODX_UNIT_VOLT, 0) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_set_unit(&lnk, 1U, ODX_UNIT_VOLT, 99) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_set_unit(&lnk, 1U, ODX_UNIT_NONE, 3) == ODX_ERR_INVALID_ARG);

    TEST_ASSERT(odx_session_exec_fill(NULL, false, 1U, c_fill_fail, &ctx, 100U, NULL, NULL, NULL) ==
                ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_session_exec_fill(&lnk.session, false, 1U, NULL, &ctx, 100U, NULL, NULL, NULL) ==
                ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_session_exec_fill(&lnk.session, false, 1U, c_fill_fail, &ctx, 100U, NULL, NULL, NULL) ==
                ODX_ERR_REJECTED);
    TEST_ASSERT(odx_session_exec_fill(&lnk.session, false, 1U, c_fill_empty, &ctx, 100U, NULL, NULL, NULL) == ODX_OK);
    TEST_ASSERT(odx_session_exec_fill(&lnk.session, false, 1U, c_fill_empty, &ctx, 100U, NULL, NULL, NULL) ==
                ODX_ERR_TX_BUSY);
    odx_session_cancel_txn(&lnk.session);
    TEST_ASSERT(odx_session_send_frame(NULL, ODX_MSG_ACK, 0U, 1U, 0U, 0U, NULL, 0U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_session_send_frame(&lnk.session, ODX_MSG_ACK, 0U, 1U, 0U, 0U, NULL, 4U) == ODX_ERR_INVALID_ARG);
}

static void test_val_ctrl_session_internals(void) {
    odx_link_entry_t bad_e;
    memset(&bad_e, 0, sizeof(bad_e));
    bad_e.val_type = 99U;
    double dv = NAN;
    odx_link_val_t lv = {.type = (uint8_t)ODX_VAL_F64, .v.f64 = NAN};
    TEST_ASSERT(odx_link_read_entry_val(&bad_e, &lv) == ODX_ERR_NOT_FINITE);
    bad_e.bound_ptr = &dv;
    TEST_ASSERT(odx_link_read_entry_val(&bad_e, &lv) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_write_entry_val(&bad_e, &lv) == ODX_ERR_INVALID_ARG);
    bad_e.val_type = (uint8_t)ODX_VAL_F64;
    TEST_ASSERT(odx_link_read_entry_val(&bad_e, &lv) == ODX_ERR_NOT_FINITE);
    lv.type = (uint8_t)ODX_VAL_I32;
    TEST_ASSERT(odx_link_write_entry_val(&bad_e, &lv) == ODX_ERR_INVALID_ARG);
    bad_e.val_type = 99U;
    bad_e.flags = ODX_LINK_LIMITS;
    lv.type = 99U;
    TEST_ASSERT(odx_link_check_limits(&bad_e, &lv) == ODX_ERR_INVALID_ARG);

    /* Session TX wrap + flush NULL send_bytes + commit_staged_crc + bad msg type dispatch */
    core_ctx_t ctx = {10U, 0, 0, 1, 0, ODX_OK};
    odx_dgram_io_t dio;
    odx_pipe_io_t pio;
    uint8_t dtx[128], prx[256], ptx[256];
    odx_link_entry_t ents[8];
    odx_link_t lnk;
    init_full_link(&lnk, &ctx, &dio, &pio, dtx, prx, ptx, ents, false);
    odx_session_commit_staged_crc(NULL);
    odx_session_commit_staged_crc(&lnk.session);
    TEST_ASSERT(!odx_session_txn_busy(NULL));
    odx_session_abort_txn(NULL, ODX_ERR_TIMEOUT);
    odx_session_abort_txn(&lnk.session, ODX_ERR_TIMEOUT);
    uint8_t *slot = NULL;
    uint16_t gr = 0U;
    TEST_ASSERT(odx_session_tx_reserve_up_to(NULL, 32U, 32U, &slot, &gr) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_session_tx_reserve_up_to(&lnk.session, 32U, 0U, &slot, &gr) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_session_tx_reserve_up_to(&lnk.session, 16U, 32U, &slot, &gr) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_session_tx_reserve_up_to(&lnk.session, 512U, 512U, &slot, &gr) == ODX_ERR_BUFFER_TOO_SMALL);
    lnk.session.tx_off = 128U;
    lnk.session.tx_count = 120U;
    lnk.session.tx_flushing = true;
    TEST_ASSERT(odx_session_tx_reserve_up_to(&lnk.session, 32U, 32U, &slot, &gr) == ODX_ERR_TX_BUSY);
    lnk.session.tx_flushing = false;
    init_full_link(&lnk, &ctx, &dio, &pio, dtx, prx, ptx, ents, false);
    odx_hdr_t bh_tx;
    uint8_t *pay_dst = NULL;
    uint16_t flen_tx = 0U;
    const odx_session_hdr_spec_t tx_spec = {ODX_MSG_ACK, 0U, 1U, 0U, 0U, 4U, ODX_CRC32C, false};
    TEST_ASSERT(odx_session_tx_begin(&lnk.session, &bh_tx, &tx_spec, &pay_dst, &flen_tx) == ODX_OK);
    TEST_ASSERT(odx_session_tx_finish(&lnk.session, &bh_tx, pay_dst, 0U) == ODX_ERR_BUFFER_TOO_SMALL);
    lnk.session.tx_count = 10U;
    pio.send_bytes = NULL;
    TEST_ASSERT(odx_session_poll(&lnk.session, 20U) == ODX_ERR_IO);
    pio.send_bytes = c_send_pi;

    /* strict_hd6 + CRC8_FAST hitting eff_p > hd_cap and eff_d > hd_cap in apply_negotiation */
    init_full_link(&lnk, &ctx, &dio, &pio, dtx, prx, ptx, ents, false);
    TEST_ASSERT(odx_link_apply_negotiation(&lnk, 128U, 128U, (odx_crc_profile_t)99, false, true) == ODX_OK);
    TEST_ASSERT(odx_link_apply_negotiation(&lnk, 128U, 128U, ODX_CRC8_FAST, true, true) == ODX_OK);
    /* Period overflow clamp in stream + congestion note + next_wait timers + deadband invalid type
     */
    uint32_t sv = 1U;
    TEST_ASSERT(odx_link_stream_bind_u32(&lnk, 1U, "s", &sv, UINT32_MAX) == ODX_OK);
    odx_link_note_congestion(&lnk);
    TEST_ASSERT(odx_link_stream_set_deadband(&lnk, 1U, 5.0, 100U) == ODX_OK);
    ents[0].has_last_sent_val = true;
    ents[0].last_sent_val.type = (uint8_t)ODX_VAL_U32;
    ents[0].last_sent_val.v.u32 = 1U;
    bad_e.storage.type = 99U;
    TEST_ASSERT(odx_link_val_exceeds_deadband(&ents[0], &bad_e.storage));
    lnk.pending_schema_kind = ODX_LINK_PEND_HELLO;
    lnk.pending_schema_timeout_ms = 50U;
    (void)odx_link_next_wait(&lnk, 10U);
    /* Dgram flush congestion IO + < 1ms retry + browse bad response cases */
    init_full_link(&lnk, &ctx, &dio, &pio, dtx, prx, ptx, ents, false);
    TEST_ASSERT(odx_link_stream_bind_u32(&lnk, 1U, "s", &sv, 10U) == ODX_OK);
    ctx.pipe_rc = (int32_t)ODX_ERR_IO;
    ctx.dgram_rc = (int32_t)ODX_ERR_IO;
    TEST_ASSERT(odx_link_stream_val(&lnk, 1U, &(odx_link_val_t){.type = ODX_VAL_U32, .v.u32 = 1U}, 10U) == ODX_OK);
    lnk.unified_mode = false;
    lnk.has_dgram_tx = true;
    TEST_ASSERT(odx_link_poll(&lnk, 10U) == ODX_ERR_IO);
    TEST_ASSERT(odx_link_poll(&lnk, 10U) == ODX_OK);
    TEST_ASSERT(odx_link_poll(&lnk, 11U) == ODX_ERR_IO);
    odx_hdr_t bh;
    memset(&bh, 0, sizeof(bh));
    bh.msg_type = ODX_MSG_SCHEMA_RESP;
    odx_link_dispatch_browse_resp(&bh, NULL, 0U, 0U, NULL, NULL, NULL);
    /* Browse CBOR error paths + xfer non-TX_BUSY chunk error */
    bh.schema_or_cmd = ODX_LINK_SYS_BROWSE_MASK;
    static const uint8_t br_bad_next[] = {0xA3U, 0x61U, 'n', 0x00U, 0x61U, 't', 0x01U, 0x61U, 'i', 0x80U};
    odx_link_dispatch_browse_resp(&bh, br_bad_next, sizeof(br_bad_next), 0U, NULL, NULL, NULL);
    ctx.pipe_rc = 0;
    ctx.dgram_rc = 0;
    init_full_link(&lnk, &ctx, &dio, &pio, dtx, prx, ptx, ents, false);
    TEST_ASSERT(odx_send_buf_reader(&lnk, 1U, 200U, c_reader_err, &ctx, 0U, c_done, &ctx) == ODX_OK);
    odx_hdr_t ah;
    memset(&ah, 0, sizeof(ah));
    ah.msg_type = ODX_MSG_ACK;
    ah.flags = ODX_FLAG_IS_RESPONSE;
    ah.seq_or_req_id = lnk.tx_xfer.req_id;
    uint8_t ack4[4] = {0};
    lnk.session.effective_max_frame = 20U; /* forces MTU error on chunk send -> non-TX_BUSY abort */
    TEST_ASSERT(odx_link_xfer_on_response(&lnk, &ah, ack4, sizeof(ack4)));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_xfer_validation);
    RUN_TEST(test_hello_ctrl_transport_validation);
    RUN_TEST(test_val_proto_session_validation);
    RUN_TEST(test_val_ctrl_session_internals);
    return UNITY_END();
}
