/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"

#include <string.h>

#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_frame.h"
#if ODX_TEST_HAS_ROUTER
#include "ordatrix/odx_router.h"
#endif
#if ODX_TEST_HAS_ARQ
#include "ordatrix/odx_arq.h"
#endif
#if ODX_TEST_HAS_RS485
#include "ordatrix/odx_rs485.h"
#endif

void setUp(void) {}
void tearDown(void) {}

#if ODX_TEST_HAS_ROUTER || ODX_TEST_HAS_RS485
static uint16_t encode_edge_frame(uint16_t src, uint16_t dst, uint32_t seq, const uint8_t *payload, uint16_t plen,
                                  uint8_t *out, uint16_t out_cap) {
    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = ODX_PROTO_VERSION;
    h.msg_type = ODX_MSG_CMD_EXEC;
    h.flags = odx_flags_with_crc_profile(ODX_FLAG_NONE, ODX_CRC32C);
    h.node_id = src;
    h.boot_id = 0x101U;
    h.seq_or_req_id = seq;
    h.payload_len = plen;
    uint16_t out_len = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode_addressed(ODX_CHANNEL_UNIFIED, out_cap, &h, dst, payload, out,
                                                               out_cap, &out_len, NULL));
    return out_len;
}
#endif

#if ODX_TEST_HAS_ROUTER
typedef struct {
    uint8_t out_buf[2048];
    size_t out_len;
    uint32_t local_hits;
    uint32_t now_ms;
} rtr_edge_ctx_t;

static odx_status_t rtr_send(void *ctx, const uint8_t *data, size_t len) {
    rtr_edge_ctx_t *c = (rtr_edge_ctx_t *)ctx;
    if (c->out_len + len <= sizeof(c->out_buf)) {
        memcpy(c->out_buf + c->out_len, data, len);
        c->out_len += len;
    }
    return ODX_OK;
}

static void rtr_local(void *ctx, uint8_t ingress_port, const odx_hdr_t *hdr, uint16_t dst_node_id, const uint8_t *frame,
                      size_t frame_len) {
    (void)ingress_port;
    (void)hdr;
    (void)dst_node_id;
    (void)frame;
    (void)frame_len;
    ((rtr_edge_ctx_t *)ctx)->local_hits++;
}

static uint32_t rtr_clock(void *ctx) { return ((rtr_edge_ctx_t *)ctx)->now_ms; }

static uint32_t rtr_crc(odx_crc_profile_t p, const void *d, size_t n) { return odx_crc_compute(p, d, n); }

void test_router_edge_guards_wrap_and_resync(void) {
    odx_router_t rtr;
    odx_router_cfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_init(NULL, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_init(&rtr, &cfg));

    rtr_edge_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    uint8_t rx0[128], rx1[128];
    odx_router_port_cfg_t pcfgs[2] = {{.channel_mode = ODX_CHANNEL_UNIFIED,
                                       .max_frame_size = 128U,
                                       .rx_buf = rx0,
                                       .rx_buf_cap = sizeof(rx0),
                                       .send_bytes = rtr_send,
                                       .send_ctx = &ctx,
                                       .crc_fn = rtr_crc},
                                      {.channel_mode = ODX_CHANNEL_UNIFIED,
                                       .max_frame_size = 128U,
                                       .rx_buf = rx1,
                                       .rx_buf_cap = sizeof(rx1),
                                       .send_bytes = rtr_send,
                                       .send_ctx = &ctx,
                                       .crc_fn = rtr_crc}};
    odx_router_port_t ports[2];
    odx_router_route_t routes[4];
    cfg.port_cfgs = pcfgs;
    cfg.ports = ports;
    cfg.port_count = 2U;
    cfg.routes = routes;
    cfg.route_cap = 4U;
    cfg.local_node_id = ODX_NODE_ID_BROADCAST;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_init(&rtr, &cfg));
    cfg.local_node_id = 10U;
    cfg.has_default_uplink = true;
    cfg.default_uplink_port = 9U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_init(&rtr, &cfg));
    cfg.has_default_uplink = false;
    cfg.default_uplink_port = 0U;
    pcfgs[0].send_bytes = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_init(&rtr, &cfg));
    pcfgs[0].send_bytes = rtr_send;
    cfg.on_local_frame = rtr_local;
    cfg.local_ctx = &ctx;
    cfg.now_ms = rtr_clock;
    cfg.time_ctx = &ctx;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_init(&rtr, &cfg));

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_add_static_route(&rtr, 10U, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_remove_route(NULL, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_router_remove_route(&rtr, 99U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_lookup(NULL, 1U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_router_lookup(&rtr, 99U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_get_stats(NULL, NULL));
    odx_router_clear_dynamic_routes(NULL);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_add_static_route(&rtr, 42U, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_remove_route(&rtr, 42U));

    uint8_t pld[80];
    memset(pld, 0xA5, sizeof(pld));
    uint8_t f1[128], f2[128], f3[128];
    /* frame len = 24 + 2 + plen + 4 = 30 + plen; f1=90B (plen=60), f2=90B, f3=40B (plen=10),
     * f4=104B (plen=74) */
    uint16_t l1 = encode_edge_frame(20U, 99U, 1U, pld, 60U, f1, sizeof(f1));
    uint16_t l2 = encode_edge_frame(21U, 10U, 2U, pld, 60U, f2, sizeof(f2));
    uint16_t l3 = encode_edge_frame(22U, 10U, 3U, pld, 10U, f3, sizeof(f3));

    /* rx_off advances to 90 on port 0 while 16 B partial f2 sits at [90..105], then rest of f2
     * wraps 128 B! */
    uint8_t batch1[128];
    memcpy(batch1, f1, l1);
    memcpy(batch1 + l1, f2, 16U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, batch1, (size_t)l1 + 16U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, f2 + 16U, (size_t)(l2 - 16U)));

    /* Port 1: consume 40 B frame + 10 B of 104 B frame (rx_off=40), then feed 94 B -> rx_count(104)
     * > rx_off(40) triggers buf_reverse! */
    uint8_t f4[128];
    uint16_t l4 = encode_edge_frame(24U, 10U, 5U, pld, 74U, f4, sizeof(f4));
    uint8_t mix[128];
    memcpy(mix, f3, l3);
    memcpy(mix + l3, f4, 10U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 1U, mix, (size_t)l3 + 10U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 1U, f4 + 10U, (size_t)(l4 - 10U)));
    /* Also feed bad magic + partial stall on port 0 */
    uint8_t junk[4] = {0x4FU, 0x00U, 0x11U, 0x22U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, junk, sizeof(junk)));

    odx_router_stats_t st;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_get_stats(&rtr, &st));
    TEST_ASSERT_TRUE(st.frames_dropped_unknown >= 1U);
    TEST_ASSERT_TRUE(st.frames_local >= 3U);
    ctx.now_ms += 1000U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_poll(&rtr, ctx.now_ms));
}
#endif

#if ODX_TEST_HAS_ARQ
typedef struct {
    uint8_t *wire;
    size_t cap;
    size_t len;
    size_t deliv_len;
    int32_t max_chunk;
    uint32_t now_ms;
    uint32_t err_hits;
} arq_edge_ctx_t;

static int32_t arq_send(void *ctx, const uint8_t *d, uint16_t len) {
    arq_edge_ctx_t *c = (arq_edge_ctx_t *)ctx;
    uint16_t take = (c->max_chunk > 0 && (int32_t)len > c->max_chunk) ? (uint16_t)c->max_chunk : len;
    if (c->len + take <= c->cap) {
        memcpy(c->wire + c->len, d, take);
        c->len += take;
    }
    return (int32_t)take;
}
static uint32_t arq_tick(void *ctx) { return ((arq_edge_ctx_t *)ctx)->now_ms; }
static void arq_deliv(void *ctx, const uint8_t *d, size_t len) {
    (void)d;
    ((arq_edge_ctx_t *)ctx)->deliv_len += len;
}
static void arq_err(void *ctx, odx_status_t err) {
    (void)err;
    ((arq_edge_ctx_t *)ctx)->err_hits++;
}

void test_arq_edge_guards_wrap_epoch_and_dup(void) {
    odx_arq_cfg_init(NULL);
    odx_arq_t a, b;
    odx_arq_cfg_t ca, cb;
    odx_arq_cfg_init(&ca);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(NULL, &ca));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&a, &ca));

    uint8_t wire_a[2048], wire_b[2048];
    arq_edge_ctx_t ctx_a, ctx_b;
    memset(&ctx_a, 0, sizeof(ctx_a));
    memset(&ctx_b, 0, sizeof(ctx_b));
    ctx_a.wire = wire_a;
    ctx_a.cap = sizeof(wire_a);
    ctx_b.wire = wire_b;
    ctx_b.cap = sizeof(wire_b);
    ctx_a.max_chunk = 8;
    const odx_pipe_io_t io_a = {arq_send, arq_tick, NULL};
    const odx_pipe_io_t io_b = {arq_send, arq_tick, NULL};
    uint8_t txs_a[4 * 80], rxs_a[4 * 80], rrx_a[200], rtx_a[128];
    uint8_t txs_b[4 * 80], rxs_b[4 * 80], rrx_b[200], rtx_b[128];
    ca.raw_io = &io_a;
    ca.raw_io_ctx = &ctx_a;
    ca.on_deliver_bytes = arq_deliv;
    ca.on_error = arq_err;
    ca.app_ctx = &ctx_a;
    ca.tx_slots_buf = txs_a;
    ca.tx_slots_cap = sizeof(txs_a);
    ca.rx_slots_buf = rxs_a;
    ca.rx_slots_cap = sizeof(rxs_a);
    ca.raw_rx_buf = rrx_a;
    ca.raw_rx_cap = sizeof(rrx_a);
    ca.raw_tx_buf = rtx_a;
    ca.raw_tx_cap = sizeof(rtx_a);
    ca.window_size = 4U;
    ca.slot_mtu = 80U;
    ca.boot_id = 0x10001U;
    ca.ack_delay_ms = 0U;
    cb = ca;
    cb.raw_io = &io_b;
    cb.raw_io_ctx = &ctx_b;
    cb.app_ctx = &ctx_b;
    cb.tx_slots_buf = txs_b;
    cb.tx_slots_cap = sizeof(txs_b);
    cb.rx_slots_buf = rxs_b;
    cb.rx_slots_cap = sizeof(rxs_b);
    cb.raw_rx_buf = rrx_b;
    cb.raw_rx_cap = sizeof(rrx_b);
    cb.raw_tx_buf = rtx_b;
    cb.raw_tx_cap = sizeof(rtx_b);
    cb.boot_id = 0x20002U;

    ca.crc_profile = (odx_crc_profile_t)99;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&a, &ca));
    ca.crc_profile = ODX_CRC32C;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_init(&a, &ca));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_init(&b, &cb));

    /* Zero-init ARQ config fallback defaults + no get_tick_ms clock + invalid args */
    odx_arq_t z_arq;
    odx_arq_cfg_t zc;
    memset(&zc, 0, sizeof(zc));
    const odx_pipe_io_t z_io = {arq_send, NULL, NULL};
    uint8_t ztxs[64], zrxs[64], zrrx[160], zrtx[96];
    zc.raw_io = &z_io;
    zc.raw_io_ctx = &ctx_a;
    zc.on_deliver_bytes = arq_deliv;
    zc.app_ctx = &ctx_a;
    zc.tx_slots_buf = ztxs;
    zc.tx_slots_cap = sizeof(ztxs);
    zc.rx_slots_buf = zrxs;
    zc.rx_slots_cap = sizeof(zrxs);
    zc.raw_rx_buf = zrrx;
    zc.raw_rx_cap = sizeof(zrrx);
    zc.raw_tx_buf = zrtx;
    zc.raw_tx_cap = sizeof(zrtx);
    zc.window_size = 1U;
    zc.slot_mtu = 64U;
    zc.epoch_id = 0x1234U;
    zc.min_rto_ms = 50U;
    zc.max_rto_ms = 10U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_init(&z_arq, &zc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_poll(&z_arq, 100U));
    odx_arq_stats_t ast;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_get_stats(NULL, &ast));

    const uint8_t msg[36] = {1U, 2U, 3U, 4U};
    const odx_pipe_io_t *uio = odx_arq_upper_pipe_io();
    TEST_ASSERT_TRUE(uio->send_bytes(&a, msg, sizeof(msg)) > 0);
    for (int i = 0; i < 8; ++i) {
        (void)odx_arq_poll(&a, ctx_a.now_ms);
    }
    ctx_a.max_chunk = 0;
    size_t wire_len = ctx_a.len;
    TEST_ASSERT_TRUE(wire_len > 20U);

    /* Deliver wire bytes + replay duplicate, plus force 160 B raw_rx wrap (pkt2=92 B)! */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&b, ctx_a.wire, wire_len));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&b, ctx_a.wire, wire_len));
    TEST_ASSERT_EQUAL_UINT32(1U, b.stats.data_rx);
    TEST_ASSERT_EQUAL_UINT32(1U, b.stats.dup_rx);

    ctx_a.len = 0U;
    uint8_t msg80[80];
    memset(msg80, 0x7E, sizeof(msg80));
    TEST_ASSERT_TRUE(uio->send_bytes(&a, msg80, sizeof(msg80)) > 0);
    size_t pkt2_len = ctx_a.len;
    uint8_t dbl[256];
    memcpy(dbl, ctx_a.wire, pkt2_len);
    memcpy(dbl + pkt2_len, ctx_a.wire, 20U);
    /* With rrx_cap=200 and pkt2~92 B: feed [pkt2 + pkt2 + 12 B partial] = 196 B -> off=184,
       count=12! Then feed remaining ~80 B -> crosses 200 -> triggers linearize case 1 + 2seg CRC +
       header wrap! */
    uint8_t triple[256];
    memcpy(triple, ctx_a.wire, pkt2_len);
    memcpy(triple + pkt2_len, ctx_a.wire, pkt2_len);
    memcpy(triple + (2U * pkt2_len), ctx_a.wire, 8U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&b, triple, (2U * pkt2_len) + 8U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&b, ctx_a.wire + 8U, pkt2_len - 8U));

    /* Feed oversized junk > raw_rx_cap to force ARQ resync buffer overflow path */
    uint8_t overflow_junk[210];
    memset(overflow_junk, 0x22, sizeof(overflow_junk));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&b, overflow_junk, sizeof(overflow_junk)));

    /* Reset epoch from z_arq (different epoch_id) to trigger epoch_resets++ */
    ctx_a.len = 0U;
    TEST_ASSERT_TRUE(uio->send_bytes(&z_arq, msg, 16U) > 0);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&b, ctx_a.wire, ctx_a.len));
    TEST_ASSERT_TRUE(b.stats.epoch_resets >= 1U);

    uint8_t partial[3] = {0x4FU, 0x58U, 0x01U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&b, partial, sizeof(partial)));
    ctx_b.now_ms += 1000U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_poll(&b, ctx_b.now_ms));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_send_reset(NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_send_reset(&a));
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_INVALID_ARG, uio->send_bytes(NULL, msg, 1U));
    TEST_ASSERT_EQUAL_UINT32(0U, uio->get_tick_ms(NULL));
}
#endif

#if ODX_TEST_HAS_RS485
typedef struct {
    bool de;
    bool fail_tx;
    uint32_t now_ms;
    uint8_t tx_buf[512];
    size_t tx_len;
    uint32_t rx_frames;
    uint32_t text_lines;
} r485_edge_ctx_t;

static void r485_de(void *c, bool en) { ((r485_edge_ctx_t *)c)->de = en; }
static odx_status_t r485_tx(void *c, const uint8_t *d, uint16_t len) {
    r485_edge_ctx_t *x = (r485_edge_ctx_t *)c;
    if (x->fail_tx) { return ODX_ERR_IO; }
    if (x->tx_len + len <= sizeof(x->tx_buf)) {
        memcpy(x->tx_buf + x->tx_len, d, len);
        x->tx_len += len;
    }
    return ODX_OK;
}
static uint32_t r485_tick(void *c) { return ((r485_edge_ctx_t *)c)->now_ms; }
static void r485_on_frame(void *c, const uint8_t *f, uint16_t len, const odx_hdr_t *h, uint16_t dst) {
    (void)f;
    (void)len;
    (void)h;
    (void)dst;
    ((r485_edge_ctx_t *)c)->rx_frames++;
}
static void r485_on_text(void *c, const char *line, size_t len) {
    (void)line;
    (void)len;
    ((r485_edge_ctx_t *)c)->text_lines++;
}

void test_rs485_edge_guards_wrap_turnaround_and_burst(void) {
    odx_rs485_cfg_init(NULL);
    odx_rs485_t p;
    odx_rs485_cfg_t cfg;
    odx_rs485_cfg_init(&cfg);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_init(NULL, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_init(&p, &cfg));

    r485_edge_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    const odx_rs485_hw_t hw = {r485_de, r485_tx, r485_tick, NULL};
    uint8_t txq[256], rxraw[128];
    char tap[64];
    cfg.hw = &hw;
    cfg.hw_ctx = &ctx;
    cfg.tx_queue_buf = txq;
    cfg.tx_queue_cap = sizeof(txq);
    cfg.rx_raw_buf = rxraw;
    cfg.rx_raw_cap = sizeof(rxraw);
    cfg.tap_line_buf = tap;
    cfg.tap_line_cap = sizeof(tap);
    cfg.max_frame_size = 128U;
    cfg.mode = ODX_RS485_MODE_RS485_SLAVE;
    cfg.local_node_id = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_init(&p, &cfg));
    cfg.local_node_id = 5U;
    cfg.on_frame = r485_on_frame;
    cfg.on_text_line = r485_on_text;
    cfg.app_ctx = &ctx;
    cfg.turnaround_delay_ms = 5U;
    cfg.inter_frame_guard_ms = 10U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));

    uint8_t req[128], req_big[128], telem[96];
    uint16_t lr = encode_edge_frame(1U, 5U, 1U, (const uint8_t *)"hi", 2U, req, sizeof(req));
    uint8_t big_p[74];
    memset(big_p, 0x5CU, sizeof(big_p));
    uint16_t lbig = encode_edge_frame(1U, 5U, 9U, big_p, sizeof(big_p), req_big, sizeof(req_big));
    uint16_t lt = encode_edge_frame(5U, 1U, 2U, (const uint8_t *)"t1", 2U, telem, sizeof(telem));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_enqueue_frame(&p, telem, lt, ODX_RS485_PRIO_TELEMETRY));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_enqueue_frame(&p, req, lr, ODX_RS485_PRIO_CONTROL));

    /* Test upper_pipe_io & upper_dgram_io adapters (framed + error paths) */
    const odx_pipe_io_t *upipe = odx_rs485_upper_pipe_io();
    const odx_dgram_io_t *udgram = odx_rs485_upper_dgram_io();
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_INVALID_ARG, upipe->send_bytes(NULL, telem, lt));
    TEST_ASSERT_EQUAL_INT32(0, upipe->send_bytes(&p, telem, 0U));
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_BAD_LENGTH, upipe->send_bytes(&p, telem, 4U));
    TEST_ASSERT_EQUAL_INT32((int32_t)lt, upipe->send_bytes(&p, telem, lt));
    TEST_ASSERT_EQUAL_INT32((int32_t)lt, udgram->send_dgram(&p, telem, lt));
    TEST_ASSERT_EQUAL_UINT32(0U, upipe->get_tick_ms(NULL));

    /* Advance rx_off on 128 B rx_raw_buf via lr(32B) + 20B, then feed lbig(104B) to force
     * buf_reverse + 2seg CRC wrap! */
    uint8_t rmix[128];
    memcpy(rmix, req, lr);
    memcpy(rmix + lr, req_big, 20U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, (const uint8_t *)"boot log\n", 9U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, rmix, (size_t)lr + 20U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, req_big + 20U, (size_t)(lbig - 20U)));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, ctx.now_ms));
    TEST_ASSERT_EQUAL_INT(ODX_RS485_STATE_TX_TURNAROUND, p.state);

    ctx.fail_tx = true;
    ctx.now_ms += 15U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_rs485_poll(&p, ctx.now_ms));
    TEST_ASSERT_FALSE(ctx.de);

    ctx.fail_tx = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, req, lr));
    ctx.now_ms += 15U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, ctx.now_ms));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_on_uart_tc(&p, ctx.now_ms));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_on_uart_tc(NULL, 0U));

    odx_rs485_stats_t st;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_get_stats(&p, &st));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_get_stats(NULL, &st));
    TEST_ASSERT_TRUE(st.frames_rx >= 3U);
    TEST_ASSERT_TRUE(st.tap_lines_rx >= 1U);
}
#endif

int main(void) {
    UNITY_BEGIN();
#if ODX_TEST_HAS_ROUTER
    RUN_TEST(test_router_edge_guards_wrap_and_resync);
#endif
#if ODX_TEST_HAS_ARQ
    RUN_TEST(test_arq_edge_guards_wrap_epoch_and_dup);
#endif
#if ODX_TEST_HAS_RS485
    RUN_TEST(test_rs485_edge_guards_wrap_turnaround_and_burst);
#endif
    return UNITY_END();
}
