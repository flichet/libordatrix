/* SPDX-License-Identifier: Apache-2.0 */
#include <stdlib.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../src/odx_link_internal.h"
#include "../src/odx_session_internal.h"
#include "mock_io.h"
#include "ordatrix/odx_arq.h"
#include "ordatrix/odx_blob.h"
#include "ordatrix/odx_callbacks.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_dgram.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_link.h"
#include "ordatrix/odx_persist.h"
#include "ordatrix/odx_router.h"
#include "ordatrix/odx_rs485.h"
#include "ordatrix/odx_schema.h"
#include "ordatrix/odx_session.h"
#include "ordatrix/odx_xfer.h"
#include "unity.h"

void setUp(void) {}

void tearDown(void) {}

typedef struct {
    int done_cnt;
    odx_status_t last_st;
    int browse_done_cnt;
    odx_status_t browse_st;
    int blob_fin_cnt;
} pmx_ctx_t;

static void pmx_done(void *ctx, const odx_cmd_result_t *res) {
    pmx_ctx_t *p = (pmx_ctx_t *)ctx;
    p->done_cnt++;
    p->last_st = res->status;
}

static int32_t pmx_reader_ok(void *c, uint32_t off, uint8_t *dst, uint16_t len) {
    (void)c;
    for (uint16_t i = 0U; i < len; ++i)
        dst[i] = (uint8_t)((off + i) & 0xFFU);
    return (int32_t)len;
}

static int32_t pmx_reader_err(void *c, uint32_t off, uint8_t *dst, uint16_t len) {
    (void)c;
    (void)off;
    (void)dst;
    (void)len;
    return -1;
}

static odx_status_t pmx_blob_chunk(void *c, uint16_t id, uint32_t off, const uint8_t *d, uint16_t l) {
    (void)c;
    (void)id;
    (void)off;
    (void)d;
    (void)l;
    return ODX_OK;
}

static odx_status_t pmx_blob_fin(void *c, uint16_t id, uint32_t sz, uint32_t crc) {
    (void)id;
    (void)sz;
    (void)crc;
    ((pmx_ctx_t *)c)->blob_fin_cnt++;
    return ODX_OK;
}

static void pmx_blob_abort(void *c, uint16_t id, odx_status_t r) {
    (void)c;
    (void)id;
    (void)r;
}

static void pmx_browse_item(void *c, const odx_link_remote_item_t *it) {
    (void)c;
    (void)it;
}

static void pmx_browse_done(void *c, odx_status_t st, uint16_t tot, uint16_t nc) {
    (void)tot;
    (void)nc;
    pmx_ctx_t *p = (pmx_ctx_t *)c;
    p->browse_done_cnt++;
    p->browse_st = st;
}

static odx_status_t pmx_build_frame(uint8_t *out, uint16_t cap, uint16_t *olen, uint8_t mtype, uint16_t nid,
                                    uint32_t seq, uint16_t flags, uint16_t dst_id, const uint8_t *pay, uint16_t plen) {
    odx_hdr_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = ODX_FRAME_MAGIC;
    hdr.proto_ver = ODX_PROTO_VERSION;
    hdr.msg_type = mtype;
    hdr.node_id = nid;
    hdr.boot_id = (seq > 1U) ? 2U : 1U;
    hdr.flags = flags;
    hdr.seq_or_req_id = seq;
    hdr.payload_len = plen;
    return odx_frame_encode_addressed(ODX_CHANNEL_UNIFIED, 512U, &hdr, dst_id, pay, out, cap, olen, NULL);
}

static void pmx_pump(odx_mock_bus_t *bus, odx_link_t *a, odx_link_t *b, int steps) {
    uint8_t buf[1024];
    for (int i = 0; i < steps; ++i) {
        odx_mock_bus_advance_ms(bus, 2U);
        size_t n = odx_mock_pipe_pop(&bus->pipe_a_to_b, buf, sizeof(buf));
        if (n > 0U) (void)odx_link_feed_bytes(b, buf, n);
        n = odx_mock_pipe_pop(&bus->pipe_b_to_a, buf, sizeof(buf));
        if (n > 0U) (void)odx_link_feed_bytes(a, buf, n);
        uint16_t dl = 0U;
        while (odx_mock_dgram_pop(&bus->dgram_a_to_b, buf, &dl)) {
            (void)odx_link_feed_dgram(b, buf, dl, bus->now_ms);
        }
        while (odx_mock_dgram_pop(&bus->dgram_b_to_a, buf, &dl)) {
            (void)odx_link_feed_dgram(a, buf, dl, bus->now_ms);
        }
        (void)odx_link_poll(a, bus->now_ms);
        (void)odx_link_poll(b, bus->now_ms);
    }
}

static void pmx_init_pair(odx_mock_bus_t *bus, odx_link_t *a, odx_link_t *b, odx_link_entry_t *ea, uint16_t na,
                          odx_link_entry_t *eb, uint16_t nb, uint8_t *mem, pmx_ctx_t *ctx) {
    static const odx_link_callbacks_t cbs = {0};
    odx_link_cfg_t ca;
    memset(&ca, 0, sizeof(ca));
    ca.transport = &bus->transport_a;
    ca.transport_ctx = &bus->ctx_a;
    ca.callbacks = &cbs;
    ca.app_ctx = ctx;
    ca.entries = ea;
    ca.entries_cap = na;
    ca.dgram_tx_buf = mem;
    ca.dgram_tx_buf_cap = 1024U;
    ca.pipe_rx_buf = mem + 1024U;
    ca.pipe_rx_buf_cap = 4096U;
    ca.pipe_tx_buf = mem + 5120U;
    ca.pipe_tx_buf_cap = 2048U;
    ca.node_id = 1U;
    ca.boot_id = 100U;
    ca.expected_node_id = 2U;
    ca.pipe_req_timeout_ms = 80U;
    ca.crc_profile = ODX_CRC32C;
    TEST_ASSERT(odx_link_init(a, &ca) == ODX_OK);

    odx_link_cfg_t cb = ca;
    cb.transport = &bus->transport_b;
    cb.transport_ctx = &bus->ctx_b;
    cb.entries = eb;
    cb.entries_cap = nb;
    cb.dgram_tx_buf = mem + 8192U;
    cb.pipe_rx_buf = mem + 9216U;
    cb.pipe_tx_buf = mem + 13312U;
    cb.node_id = 2U;
    cb.boot_id = 200U;
    cb.expected_node_id = 1U;
    TEST_ASSERT(odx_link_init(b, &cb) == ODX_OK);
}

static void pmx_feed_browse(pmx_ctx_t *ctx, const uint8_t *pl, size_t plen) {
    ctx->browse_done_cnt = 0;
    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    h.msg_type = ODX_MSG_SCHEMA_RESP;
    h.seq_or_req_id = 1U;
    h.schema_or_cmd = ODX_LINK_SYS_BROWSE_MASK;
    odx_link_dispatch_browse_resp(&h, pl, (uint16_t)plen, 0U, pmx_browse_item, pmx_browse_done, ctx);
    TEST_ASSERT(ctx->browse_done_cnt == 1);
}

static void pmx_enc_item_hdr(odx_cbor_enc_t *e, size_t item_pairs) {
    odx_cbor_enc_map(e, 3U);
    odx_cbor_enc_text(e, "next", 4U);
    odx_cbor_enc_uint(e, 1U);
    odx_cbor_enc_text(e, "total", 5U);
    odx_cbor_enc_uint(e, 1U);
    odx_cbor_enc_text(e, "items", 5U);
    odx_cbor_enc_array(e, 1U);
    odx_cbor_enc_map(e, item_pairs);
}

typedef struct {
    odx_session_t *sess;
    odx_session_cfg_t cfg;
    int reinit_done;
} sreent_t;

static void sr_reboot(void *c, uint16_t n, uint32_t ob, uint32_t nb) {
    (void)n;
    (void)ob;
    (void)nb;
    sreent_t *r = (sreent_t *)c;
    r->reinit_done++;
    (void)odx_session_init(r->sess, &r->cfg);
}

static odx_status_t sr_cmd(void *c, uint16_t id, const uint8_t *p, uint16_t n) {
    (void)id;
    (void)p;
    (void)n;
    sreent_t *r = (sreent_t *)c;
    r->reinit_done++;
    (void)odx_session_init(r->sess, &r->cfg);
    return ODX_OK;
}

static void sr_err(void *c, odx_status_t err, const odx_hdr_t *h) {
    (void)err;
    (void)h;
    sreent_t *r = (sreent_t *)c;
    r->reinit_done++;
    (void)odx_session_init(r->sess, &r->cfg);
}

static odx_status_t sr_fill_err(void *c, uint8_t *o, uint16_t cap, uint16_t *ol) {
    (void)c;
    (void)o;
    (void)cap;
    (void)ol;
    return ODX_ERR_IO;
}

static void test_link_xfer_ctrl_hello(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    static uint8_t mem[20480];
    odx_link_entry_t ea[8], eb[8];
    odx_link_t a, b;
    pmx_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    pmx_init_pair(&bus, &a, &b, ea, 8U, eb, 8U, mem, &ctx);

    float s_val = 0.0f;
    TEST_ASSERT(odx_link_stream_bind_ex_f32(&b, 10U, "sig", &s_val, 50U, 20U, ODX_ACCESS_RW) == ODX_OK);
    TEST_ASSERT(odx_link_stream_set_deadband(&b, 10U, 5.0, 200U) == ODX_OK);
    TEST_ASSERT(odx_blob_bind_sink(&b, 30U, "fw", ODX_ACCESS_RW, pmx_blob_chunk, pmx_blob_fin, pmx_blob_abort, &ctx) ==
                ODX_OK);
    pmx_pump(&bus, &a, &b, 12);

    TEST_ASSERT(odx_send_buf_reader(&a, 30U, 900U, pmx_reader_ok, NULL, ODX_QOS_BULK, pmx_done, &ctx) == ODX_OK);
    pmx_pump(&bus, &a, &b, 20);
    TEST_ASSERT((ctx.done_cnt == 1) && (ctx.last_st == ODX_OK) && (ctx.blob_fin_cnt == 1));

    uint8_t tiny[4] = {1U, 2U, 3U, 4U};
    TEST_ASSERT(odx_send_buf(&a, 30U, tiny, 4U, ODX_QOS_BULK, NULL, NULL) == ODX_OK);
    TEST_ASSERT(odx_send_buf_reader(&a, 30U, 600U, pmx_reader_ok, NULL, ODX_QOS_BULK, NULL, NULL) == ODX_OK);
    odx_mock_bus_advance_ms(&bus, 120U);
    TEST_ASSERT(odx_link_poll(&a, bus.now_ms) == ODX_OK);

    ctx.done_cnt = 0;
    TEST_ASSERT(odx_send_buf_reader(&a, 30U, 500U, pmx_reader_err, NULL, ODX_QOS_BULK, pmx_done, &ctx) == ODX_OK);
    pmx_pump(&bus, &a, &b, 2);
    if (a.tx_xfer.active && !a.tx_xfer.wait_start_ack) {
        (void)odx_session_exec(&a.session, 1U, NULL, 0U, 50U, NULL, NULL, NULL);
        odx_link_xfer_poll(&a, bus.now_ms);
        odx_session_cancel_txn(&a.session);
    }
    pmx_pump(&bus, &a, &b, 6);
    TEST_ASSERT(ctx.done_cnt >= 1);

    ctx.done_cnt = 0;
    TEST_ASSERT(odx_link_stream_set_period(&a, 10U, 5U, 80U, pmx_done, &ctx) == ODX_OK);
    pmx_pump(&bus, &a, &b, 8);
    TEST_ASSERT((ctx.done_cnt == 1) && (ctx.last_st == ODX_ERR_OUT_OF_RANGE));
    ctx.done_cnt = 0;
    TEST_ASSERT(odx_link_stream_set_period(&a, 10U, 0U, 80U, pmx_done, &ctx) == ODX_OK);
    pmx_pump(&bus, &a, &b, 8);
    TEST_ASSERT((ctx.done_cnt == 1) && (ctx.last_st == ODX_OK));
    ctx.done_cnt = 0;
    TEST_ASSERT(odx_link_stream_set_period(&a, 10U, 25U, 80U, pmx_done, &ctx) == ODX_OK);
    pmx_pump(&bus, &a, &b, 8);
    s_val = 20.0f;
    odx_mock_bus_advance_ms(&bus, 30U);
    (void)odx_link_poll(&b, bus.now_ms);
    s_val = 20.5f;
    odx_mock_bus_advance_ms(&bus, 30U);
    (void)odx_link_poll(&b, bus.now_ms);

    bus.ready_a = false;
    (void)odx_link_next_wait(&a, bus.now_ms);
    bus.ready_a = true;
    odx_link_note_congestion(&a);
    odx_link_note_congestion(&a);
    TEST_ASSERT(odx_link_throttle_div(&a) == 4U);
    for (int t = 0; t < 16; ++t)
        odx_link_note_healthy_tx(&a);
    TEST_ASSERT(odx_link_throttle_div(&a) == 1U);

    odx_link_t ulnk;
    static uint8_t umem[10240];
    odx_link_cfg_t ucfg;
    memset(&ucfg, 0, sizeof(ucfg));
    ucfg.pipe_io = &bus.pipe_io_a;
    ucfg.pipe_io_ctx = &bus.ctx_a;
    ucfg.dgram_io = &bus.dgram_io_a;
    ucfg.dgram_io_ctx = &bus.ctx_a;
    ucfg.crc_profile = ODX_CRC32C;
    ucfg.dgram_max_frame = 1024U;
    ucfg.pipe_max_frame = 512U;
    ucfg.dgram_tx_buf = umem;
    ucfg.dgram_tx_buf_cap = 2048U;
    ucfg.pipe_rx_buf = umem + 2048U;
    ucfg.pipe_rx_buf_cap = 4096U;
    ucfg.pipe_tx_buf = umem + 6144U;
    ucfg.pipe_tx_buf_cap = 2048U;
    ucfg.node_id = 3U;
    ucfg.boot_id = 300U;
    TEST_ASSERT(odx_link_init(&ulnk, &ucfg) == ODX_OK);
    ulnk.dgram_tx.cfg.tx_buf_cap = 128U;
    (void)odx_link_apply_negotiation(&ulnk, 2048U, 2048U, ODX_CRC32C, true, true);
}

static void test_link_browse_cbor_paths(void) {
    pmx_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    uint8_t pl[256];
    odx_cbor_enc_t e;
    const char *dups[] = {"u", "p", "min_period"};
    for (size_t k = 0U; k < 3U; ++k) {
        odx_cbor_enc_init(&e, pl, sizeof(pl));
        pmx_enc_item_hdr(&e, 2U);
        odx_cbor_enc_text(&e, dups[k], strlen(dups[k]));
        odx_cbor_enc_uint(&e, 1U);
        odx_cbor_enc_text(&e, dups[k], strlen(dups[k]));
        odx_cbor_enc_uint(&e, 2U);
        pmx_feed_browse(&ctx, pl, odx_cbor_enc_size(&e));
        TEST_ASSERT(ctx.browse_st == ODX_ERR_CBOR_SYNTAX);
    }

    uint64_t minp_ov = 0x100000000ULL;
    odx_cbor_enc_init(&e, pl, sizeof(pl));
    pmx_enc_item_hdr(&e, 5U);
    odx_cbor_enc_text(&e, "id", 2U);
    odx_cbor_enc_uint(&e, 1U);
    odx_cbor_enc_text(&e, "kind", 4U);
    odx_cbor_enc_uint(&e, ODX_LINK_KIND_PARAM);
    odx_cbor_enc_text(&e, "type", 4U);
    odx_cbor_enc_uint(&e, ODX_VAL_F32);
    odx_cbor_enc_text(&e, "flags", 5U);
    odx_cbor_enc_uint(&e, ODX_ACCESS_RW);
    odx_cbor_enc_text(&e, "min_period", 10U);
    odx_cbor_enc_uint(&e, minp_ov);
    pmx_feed_browse(&ctx, pl, odx_cbor_enc_size(&e));
    TEST_ASSERT(ctx.browse_st == ODX_ERR_REJECTED);

    odx_cbor_enc_init(&e, pl, sizeof(pl));
    pmx_enc_item_hdr(&e, 5U);
    odx_cbor_enc_text(&e, "id", 2U);
    odx_cbor_enc_uint(&e, 1U);
    odx_cbor_enc_text(&e, "kind", 4U);
    odx_cbor_enc_uint(&e, ODX_LINK_KIND_PARAM);
    odx_cbor_enc_text(&e, "type", 4U);
    odx_cbor_enc_uint(&e, ODX_VAL_F32);
    odx_cbor_enc_text(&e, "flags", 5U);
    odx_cbor_enc_uint(&e, ODX_ACCESS_RW);
    odx_cbor_enc_text(&e, "u", 1U);
    odx_cbor_enc_uint(&e, 0x20000ULL);
    pmx_feed_browse(&ctx, pl, odx_cbor_enc_size(&e));
    TEST_ASSERT(ctx.browse_st == ODX_ERR_REJECTED);

    odx_cbor_enc_init(&e, pl, sizeof(pl));
    pmx_enc_item_hdr(&e, 6U);
    odx_cbor_enc_text(&e, "id", 2U);
    odx_cbor_enc_uint(&e, 1U);
    odx_cbor_enc_text(&e, "kind", 4U);
    odx_cbor_enc_uint(&e, ODX_LINK_KIND_PARAM);
    odx_cbor_enc_text(&e, "type", 4U);
    odx_cbor_enc_uint(&e, ODX_VAL_F32);
    odx_cbor_enc_text(&e, "flags", 5U);
    odx_cbor_enc_uint(&e, ODX_ACCESS_RW);
    odx_cbor_enc_text(&e, "u", 1U);
    odx_cbor_enc_uint(&e, ODX_UNIT_VOLT);
    odx_cbor_enc_text(&e, "p", 1U);
    odx_cbor_enc_int(&e, 30);
    pmx_feed_browse(&ctx, pl, odx_cbor_enc_size(&e));
    TEST_ASSERT(ctx.browse_st == ODX_ERR_CBOR_SYNTAX);

    odx_cbor_enc_init(&e, pl, sizeof(pl));
    pmx_enc_item_hdr(&e, 6U);
    odx_cbor_enc_text(&e, "id", 2U);
    odx_cbor_enc_uint(&e, 1U);
    odx_cbor_enc_text(&e, "kind", 4U);
    odx_cbor_enc_uint(&e, ODX_LINK_KIND_PARAM);
    odx_cbor_enc_text(&e, "type", 4U);
    odx_cbor_enc_uint(&e, ODX_VAL_F32);
    odx_cbor_enc_text(&e, "flags", 5U);
    odx_cbor_enc_uint(&e, ODX_ACCESS_RW);
    odx_cbor_enc_text(&e, "min", 3U);
    odx_cbor_enc_f64(&e, 1e50);
    odx_cbor_enc_text(&e, "max", 3U);
    odx_cbor_enc_f64(&e, 1e50);
    pmx_feed_browse(&ctx, pl, odx_cbor_enc_size(&e));
    TEST_ASSERT(ctx.browse_st == ODX_ERR_NOT_FINITE);

    odx_cbor_enc_init(&e, pl, sizeof(pl));
    odx_cbor_enc_map(&e, 3U);
    odx_cbor_enc_text(&e, "next", 4U);
    odx_cbor_enc_uint(&e, 0U);
    odx_cbor_enc_text(&e, "total", 5U);
    odx_cbor_enc_uint(&e, 5U);
    odx_cbor_enc_text(&e, "items", 5U);
    odx_cbor_enc_array(&e, 0U);
    pmx_feed_browse(&ctx, pl, odx_cbor_enc_size(&e));
    TEST_ASSERT(ctx.browse_st != ODX_OK);
}

static void test_session_reinit_and_flush(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    static uint8_t rx[2048], tx[2048];
    odx_session_t s;
    odx_app_callbacks_t scbs;
    memset(&scbs, 0, sizeof(scbs));
    scbs.on_peer_reboot = sr_reboot;
    scbs.on_cmd_exec = sr_cmd;
    scbs.on_comm_error = sr_err;
    sreent_t r;
    memset(&r, 0, sizeof(r));
    r.sess = &s;
    r.cfg.io = &bus.pipe_io_a;
    r.cfg.io_ctx = &bus.ctx_a;
    r.cfg.callbacks = &scbs;
    r.cfg.app_ctx = &r;
    r.cfg.rx_buf = rx;
    r.cfg.rx_buf_cap = sizeof(rx);
    r.cfg.tx_buf = tx;
    r.cfg.tx_buf_cap = sizeof(tx);
    r.cfg.node_id = 1U;
    r.cfg.boot_id = 10U;
    r.cfg.expected_node_id = 2U;
    TEST_ASSERT(odx_session_init(&s, &r.cfg) == ODX_OK);

    uint8_t f[128], hb[4] = {2U, 0U, 0U, 0U}, hb2[4] = {99U, 0U, 0U, 0U};
    uint16_t fl = 0U;
    pmx_build_frame(f, sizeof(f), &fl, ODX_MSG_HEARTBEAT, 2U, 1U, ODX_FLAG_NONE, 0U, hb, 4U);
    (void)odx_session_feed(&s, f, fl);
    pmx_build_frame(f, sizeof(f), &fl, ODX_MSG_HEARTBEAT, 2U, 2U, ODX_FLAG_NONE, 0U, hb2, 4U);
    (void)odx_session_feed(&s, f, fl);
    pmx_build_frame(f, sizeof(f), &fl, ODX_MSG_CMD_EXEC, 2U, 3U, ODX_FLAG_NONE, 0U, hb2, 2U);
    (void)odx_session_feed(&s, f, fl);
    pmx_build_frame(f, sizeof(f), &fl, ODX_MSG_CMD_EXEC, 9U, 4U, ODX_FLAG_NONE, 0U, hb2, 2U);
    (void)odx_session_feed(&s, f, fl);
    pmx_build_frame(f, sizeof(f), &fl, ODX_MSG_CMD_EXEC, 2U, 5U, ODX_FLAG_ADDRESSED, 1U, hb2, 2U);
    f[ODX_HDR_SIZE + 2U] = 0U;
    f[ODX_HDR_SIZE + 3U] = 0U;
    odx_le_write_u32(&f[fl - 4U], odx_crc32c(f, fl - 4U));
    (void)odx_session_feed(&s, f, fl);
    pmx_build_frame(f, sizeof(f), &fl, ODX_MSG_CMD_EXEC, 2U, 6U,
                    odx_flags_with_crc_profile(ODX_FLAG_NONE, ODX_CRC16_K4), 0U, hb2, 2U);
    (void)odx_session_feed(&s, f, fl);
    TEST_ASSERT(r.reinit_done >= 4);

    odx_pipe_io_t mut_io = bus.pipe_io_a;
    r.cfg.io = &mut_io;
    TEST_ASSERT(odx_session_init(&s, &r.cfg) == ODX_OK);
    TEST_ASSERT(odx_session_poll(&s, 10U) == ODX_OK);
    bus.pipe_a_to_b.stalled = true;
    TEST_ASSERT(odx_session_send_heartbeat(&s, NULL) == ODX_OK);
    TEST_ASSERT(s.tx_count > 0U);
    mut_io.send_bytes = NULL;
    TEST_ASSERT(odx_session_poll(&s, 11U) != ODX_OK);
    TEST_ASSERT(odx_session_exec_fill(&s, true, 1U, sr_fill_err, NULL, 50U, NULL, NULL, NULL) == ODX_ERR_IO);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_link_xfer_ctrl_hello);
    RUN_TEST(test_link_browse_cbor_paths);
    RUN_TEST(test_session_reinit_and_flush);
    return UNITY_END();
}
