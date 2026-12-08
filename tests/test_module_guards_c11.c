/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"

#include <string.h>

#include "ordatrix/odx_arq.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_link.h"
#include "ordatrix/odx_ota.h"
#include "ordatrix/odx_persist.h"
#include "ordatrix/odx_router.h"
#include "ordatrix/odx_rs485.h"
#include "ordatrix/odx_scope.h"
#include "ordatrix/odx_xfer.h"

void setUp(void) {}
void tearDown(void) {}

typedef struct {
    uint32_t now_ms;
    bool busy;
    int32_t tx_rc;
    uint32_t tx_bytes;
    uint8_t rx_frames;
    uint8_t deliv[512];
    size_t deliv_len;
    uint32_t errs;
} g_io_ctx_t;

static int32_t g_send_bytes(void *c, const uint8_t *d, uint16_t len) {
    (void)d;
    g_io_ctx_t *ctx = (g_io_ctx_t *)c;
    if (ctx->busy) { return 0; }
    if (ctx->tx_rc < 0) { return ctx->tx_rc; }
    ctx->tx_bytes += (uint32_t)len;
    return (int32_t)len;
}
static int32_t g_send_partial(void *c, const uint8_t *d, uint16_t len) {
    (void)d;
    (void)c;
    return (len > 4U) ? 4 : (int32_t)len;
}
static odx_status_t g_rtr_send(void *c, const uint8_t *f, size_t len) {
    (void)f;
    g_io_ctx_t *ctx = (g_io_ctx_t *)c;
    ctx->tx_bytes += (uint32_t)len;
    return ODX_OK;
}
static uint32_t g_tick(void *c) { return ((g_io_ctx_t *)c)->now_ms; }
static void g_deliver(void *c, const uint8_t *d, size_t len) {
    g_io_ctx_t *ctx = (g_io_ctx_t *)c;
    if ((ctx->deliv_len + len) <= sizeof(ctx->deliv)) {
        memcpy(ctx->deliv + ctx->deliv_len, d, len);
        ctx->deliv_len += len;
    }
}
static void g_rtr_rx(void *c, uint8_t port, const odx_hdr_t *h, uint16_t dst, const uint8_t *f, size_t len) {
    (void)port;
    (void)f;
    (void)len;
    (void)h;
    (void)dst;
    ((g_io_ctx_t *)c)->rx_frames++;
}

static uint16_t mk_f(odx_crc_profile_t crc, odx_msg_type_t tp, uint16_t src, uint16_t dst, uint32_t seq,
                     const uint8_t *pld, uint16_t plen, uint8_t *out, uint16_t cap) {
    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = ODX_PROTO_VERSION;
    h.msg_type = tp;
    h.flags = odx_flags_with_crc_profile(ODX_FLAG_NONE, crc);
    h.node_id = src;
    h.boot_id = 0x1234U;
    h.seq_or_req_id = seq;
    h.payload_len = plen;
    uint16_t out_len = 0U;
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_encode_addressed(ODX_CHANNEL_UNIFIED, cap, &h, dst, pld, out, cap, &out_len, NULL));
    return out_len;
}

void test_router_guards_and_ring_wrap_crc(void) {
    odx_router_t rtr;
    odx_router_cfg_t cfg;
    odx_router_port_cfg_t ports[2];
    odx_router_port_t port_objs[2];
    odx_router_route_t routes[2];
    uint8_t rx0[128], rx1[128];
    g_io_ctx_t ctx = {0};
    memset(&rtr, 0, sizeof(rtr));
    memset(&cfg, 0, sizeof(cfg));
    memset(ports, 0, sizeof(ports));
    ports[0].channel_mode = ODX_CHANNEL_UNIFIED;
    ports[0].rx_buf = rx0;
    ports[0].rx_buf_cap = sizeof(rx0);
    ports[0].send_bytes = g_rtr_send;
    ports[0].send_ctx = &ctx;
    ports[0].max_frame_size = 64U;
    ports[1].channel_mode = ODX_CHANNEL_UNIFIED;
    ports[1].rx_buf = rx1;
    ports[1].rx_buf_cap = sizeof(rx1);
    ports[1].send_bytes = g_rtr_send;
    ports[1].send_ctx = &ctx;
    ports[1].max_frame_size = 64U;

    /* Invalid init permutations */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_init(NULL, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_init(&rtr, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_init(&rtr, &cfg));
    cfg.port_cfgs = ports;
    cfg.ports = port_objs;
    cfg.port_count = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_init(&rtr, &cfg));
    cfg.port_count = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_init(&rtr, &cfg));
    cfg.routes = routes;
    cfg.route_cap = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_init(&rtr, &cfg));
    cfg.route_cap = 2U;
    ports[0].max_frame_size = 10U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_init(&rtr, &cfg));
    ports[0].max_frame_size = 64U;
    ports[0].rx_buf = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_init(&rtr, &cfg));
    ports[0].rx_buf = rx0;
    ports[0].rx_buf_cap = 32U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_init(&rtr, &cfg));
    ports[0].rx_buf_cap = sizeof(rx0);

    /* Uninitialized API calls */
    odx_router_stats_t st;
    uint8_t out_p = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_add_static_route(&rtr, 10U, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_remove_route(&rtr, 10U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_poll(&rtr, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_get_stats(&rtr, &st));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_lookup(&rtr, 10U, &out_p, NULL));

    cfg.local_node_id = 1U;
    cfg.has_default_uplink = true;
    cfg.default_uplink_port = 1U;
    cfg.dedup_window_ms = 50U;
    cfg.on_local_frame = g_rtr_rx;
    cfg.local_ctx = &ctx;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_init(&rtr, &cfg));

    /* API guards on initialized router */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_add_static_route(NULL, 2U, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_add_static_route(&rtr, ODX_NODE_ID_ANY, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_add_static_route(&rtr, ODX_NODE_ID_BROADCAST, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_remove_route(NULL, 2U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_remove_route(&rtr, ODX_NODE_ID_ANY));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_router_remove_route(&rtr, ODX_NODE_ID_BROADCAST));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_poll(NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_get_stats(NULL, &st));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_get_stats(&rtr, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_lookup(NULL, 2U, &out_p, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_lookup(&rtr, ODX_NODE_ID_ANY, &out_p, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_router_lookup(&rtr, ODX_NODE_ID_BROADCAST, &out_p, NULL));

    /* Static + dynamic routes + age eviction */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_add_static_route(&rtr, 20U, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_add_static_route(&rtr, 20U, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_lookup(&rtr, 20U, NULL, NULL));

    uint8_t pld37[37];
    memset(pld37, 0x22, sizeof(pld37));
    uint8_t f64[80], f8[80], f16[80], mix[128];
    uint16_t l8 = mk_f(ODX_CRC8_FAST, ODX_MSG_HEARTBEAT, 10U, 1U, 1U, pld37, 13U, f8, sizeof(f8));   /* 40 B */
    uint16_t l16 = mk_f(ODX_CRC16_K4, ODX_MSG_HEARTBEAT, 11U, 1U, 2U, pld37, 12U, f16, sizeof(f16)); /* 40 B */
    uint16_t l64 = mk_f(ODX_CRC32C, ODX_MSG_CMD_EXEC, 12U, 99U, 3U, pld37, 34U, f64, sizeof(f64));   /* 64 B */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, f8, l8));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, f16, l16));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_poll(&rtr, 10U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, f8, l8));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_poll(&rtr, 100U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 1U, f8, l8));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 1U, f16, l16));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 1U, f64, 48U));
    memcpy(mix, f64 + 48U, (size_t)(l64 - 48U));
    memcpy(mix + (l64 - 48U), f8, l8);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 1U, mix, (size_t)(l64 - 48U) + l8));
    f8[l8 - 1U] ^= 0xFFU;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, f8, l8));
    TEST_ASSERT_TRUE(ctx.rx_frames >= 3U);
}

void test_arq_guards_tx_busy_sack_and_linearize(void) {
    odx_arq_t arq;
    odx_arq_cfg_t cfg;
    g_io_ctx_t ctx = {0};
    odx_pipe_io_t raw_io = {g_send_bytes, g_tick, NULL};
    uint8_t tx_slots[4U * 64U];
    uint8_t rx_slots[4U * 64U];
    uint8_t raw_rx[128], raw_tx[96];

    memset(&arq, 0, sizeof(arq));
    memset(&cfg, 0, sizeof(cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(NULL, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&arq, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&arq, &cfg));
    cfg.raw_io = &raw_io;
    cfg.raw_io_ctx = &ctx;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&arq, &cfg));
    raw_io.send_bytes = NULL;
    cfg.on_deliver_bytes = g_deliver;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&arq, &cfg));
    raw_io.send_bytes = g_send_bytes;
    cfg.slot_mtu = 0U;
    cfg.window_size = 4U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&arq, &cfg));
    cfg.slot_mtu = 48U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&arq, &cfg));
    cfg.tx_slots_buf = tx_slots;
    cfg.tx_slots_cap = sizeof(tx_slots);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&arq, &cfg));
    cfg.rx_slots_buf = rx_slots;
    cfg.rx_slots_cap = sizeof(rx_slots);
    cfg.raw_rx_buf = raw_rx;
    cfg.raw_rx_cap = sizeof(raw_rx);
    cfg.raw_tx_buf = raw_tx;
    cfg.raw_tx_cap = 16U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&arq, &cfg));
    cfg.raw_tx_cap = sizeof(raw_tx);
    cfg.window_size = 2U;
    cfg.epoch_id = 0x1111U;
    cfg.crc_profile = ODX_CRC32C;
    cfg.app_ctx = &ctx;
    cfg.on_error = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_init(&arq, &cfg));

    const odx_pipe_io_t *p = odx_arq_upper_pipe_io();
    uint8_t msg[32];
    memset(msg, 0x3A, sizeof(msg));
    ctx.busy = true;
    TEST_ASSERT_EQUAL_INT32(32, p->send_bytes(&arq, msg, 32U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_poll(&arq, 10U));
    ctx.busy = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_poll(&arq, 20U));
    ctx.tx_rc = ODX_ERR_IO;
    (void)odx_arq_poll(&arq, 5000U);
    ctx.tx_rc = 0;

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_send_reset(&arq));
    raw_io.send_bytes = g_send_partial;
    TEST_ASSERT_EQUAL_INT32(32, p->send_bytes(&arq, msg, 32U));
    (void)odx_arq_poll(&arq, 100U);
    raw_io.send_bytes = g_send_bytes;

    uint8_t pkt0[64], pkt1[64], pkt2[64], mix[128];
    uint16_t n0 = (uint16_t)(ODX_ARQ_HDR_SIZE + 24U + 4U); /* 40 */
    uint16_t n1 = (uint16_t)(ODX_ARQ_HDR_SIZE + 24U + 4U); /* 40 */
    uint16_t n2 = (uint16_t)(ODX_ARQ_HDR_SIZE + 48U + 4U); /* 64 */
    memset(pkt0, 0, sizeof(pkt0));
    memset(pkt1, 0, sizeof(pkt1));
    memset(pkt2, 0, sizeof(pkt2));
    uint8_t *pkts[3] = {pkt0, pkt1, pkt2};
    uint16_t lens[3] = {24U, 24U, 48U};
    uint8_t seqs[3] = {0U, 1U, 2U};
    for (int i = 0; i < 3; ++i) {
        uint8_t *b = pkts[i];
        b[0] = 0x41U;
        b[1] = 0x51U;
        b[2] = (uint8_t)(ODX_ARQ_PKT_DATA | ((uint8_t)ODX_CRC32C << ODX_ARQ_CRC_SHIFT) | ODX_ARQ_FLAG_NEED_ACK);
        b[3] = seqs[i];
        b[4] = 0U;
        b[5] = 0U;
        b[6] = 0x77U;
        b[7] = 0x00U;
        b[8] = (uint8_t)lens[i];
        b[9] = 0x00U;
        b[10] = 0U;
        b[11] = odx_crc8_fast(b, 11U);
        uint32_t c = odx_crc_compute(ODX_CRC32C, b, (size_t)ODX_ARQ_HDR_SIZE + lens[i]);
        memcpy(b + ODX_ARQ_HDR_SIZE + lens[i], &c, 4U);
    }
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&arq, pkt0, n0));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&arq, pkt0, n0));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&arq, pkt2, 48U));
    memcpy(mix, pkt2 + 48U, (size_t)(n2 - 48U));
    memcpy(mix + (n2 - 48U), pkt1, n1);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&arq, mix, (size_t)(n2 - 48U) + n1));
    TEST_ASSERT_TRUE(ctx.deliv_len >= 72U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_feed_raw(NULL, pkt0, n0));
    odx_arq_t uninit_arq;
    memset(&uninit_arq, 0, sizeof(uninit_arq));
    TEST_ASSERT_EQUAL_UINT32(0U, odx_arq_upper_pipe_io()->get_tick_ms(&uninit_arq));
}

typedef uint8_t odx_nv_slots_t[2][128];

static odx_status_t g_nv_read(void *c, uint8_t s, uint32_t off, uint8_t *dst, size_t len) {
    odx_nv_slots_t *slots = (odx_nv_slots_t *)c;
    memcpy(dst, &(*slots)[s][off], len);
    return ODX_OK;
}
static odx_status_t g_nv_write(void *c, uint8_t s, const uint8_t *src, size_t len) {
    odx_nv_slots_t *slots = (odx_nv_slots_t *)c;
    memcpy(&(*slots)[s][0], src, len);
    return ODX_OK;
}
static odx_status_t g_flash_erase(void *c, uint32_t sz) {
    (void)c;
    (void)sz;
    return ODX_OK;
}
static odx_status_t g_flash_write(void *c, uint32_t off, const uint8_t *d, size_t len) {
    (void)c;
    (void)off;
    (void)d;
    (void)len;
    return ODX_OK;
}
static void g_flash_abort(void *c) { (void)c; }
static bool g_sig_ok(void *c, uint32_t img_sz, uint32_t crc, const uint8_t *sha) {
    (void)c;
    (void)img_sz;
    (void)crc;
    (void)sha;
    return true;
}

void test_scope_persist_and_ota_guards(void) {
    odx_scope_t sc;
    odx_scope_cfg_t scfg = {0};
    uint8_t sbuf[512];
    double v64 = 1.5;
    memset(&sc, 0, sizeof(sc));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_init(NULL, &scfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_init(&sc, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_init(&sc, &scfg));
    scfg.sample_buf = sbuf;
    scfg.sample_buf_cap = sizeof(sbuf);
    scfg.sample_depth = 4U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_init(&sc, &scfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_add_channel(NULL, 1U, ODX_VAL_F64, &v64));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_add_channel(&sc, 1U, ODX_VAL_F64, NULL));
    for (uint16_t i = 0U; i < ODX_SCOPE_MAX_CHANNELS; ++i) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_add_channel(&sc, (uint16_t)(10U + i), ODX_VAL_F64, &v64));
    }
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_scope_add_channel(&sc, 99U, ODX_VAL_F64, &v64));
    odx_scope_trig_cfg_t tcfg = {ODX_SCOPE_TRIG_MANUAL, 0U, 0.0, 0.0, 1U, 3U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_arm(NULL, &tcfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_arm(&sc, NULL));
    tcfg.mode = (odx_scope_trig_mode_t)99;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_arm(&sc, &tcfg));
    tcfg.mode = ODX_SCOPE_TRIG_RISING;
    tcfg.channel_idx = 9U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_arm(&sc, &tcfg));
    tcfg.mode = ODX_SCOPE_TRIG_MANUAL;
    tcfg.channel_idx = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_force_trigger(NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_tick(NULL, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_read_chunk(&sc, 0U, sbuf, 8U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_send_via_link(&sc, NULL, 1U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_arm(&sc, &tcfg));
    for (uint32_t k = 0U; k < 4U; ++k) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_tick(&sc, k));
    }
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_force_trigger(&sc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_tick(&sc, 4U));
    uint32_t exp_sz = odx_scope_export_size(&sc);
    TEST_ASSERT_EQUAL_INT32(0, odx_scope_read_chunk(&sc, exp_sz + 1U, sbuf, 8U));
    TEST_ASSERT_TRUE(odx_scope_read_chunk(&sc, 0U, sbuf, 32U) > 0);

    uint8_t nv_mem[2][128];
    memset(nv_mem, 0xFF, sizeof(nv_mem));
    uint8_t scratch[128];
    const odx_persist_nv_io_t nvio = {g_nv_read, g_nv_write, NULL};
    odx_persist_cfg_t pcfg = {&nvio, &nv_mem, scratch, sizeof(scratch), 0U};
    odx_persist_t pst;
    memset(&pst, 0, sizeof(pst));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_persist_init(NULL, &pcfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_persist_init(&pst, NULL));
    pcfg.slot_cap = 32U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_persist_init(&pst, &pcfg));
    pcfg.slot_cap = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_init(&pst, &pcfg));
    odx_link_t lnk;
    odx_link_cfg_t lcfg;
    odx_link_entry_t ents[2];
    odx_link_cfg_init(&lcfg, 1U, 1U);
    lcfg.entries = ents;
    lcfg.entries_cap = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &lcfg));
    uint32_t pv = 77U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_u32(&lnk, 100U, "p", &pv, ODX_RW));
    pst.last_generation = 0xFFFFFFFFU;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_save(&pst, &lnk));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_save(&pst, &lnk));
    odx_persist_report_t rep;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_load(&pst, &lnk, &rep));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_persist_load(NULL, &lnk, &rep));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_persist_load(&pst, NULL, &rep));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_persist_cmd_handler(NULL, 0));

    const odx_ota_flash_io_t fio = {g_flash_erase, g_flash_write, g_flash_abort};
    odx_ota_t ota;
    odx_ota_cfg_t ocfg;
    memset(&ota, 0, sizeof(ota));
    memset(&ocfg, 0, sizeof(ocfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_init(NULL, &ocfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_init(&ota, NULL));
    ocfg.flash_io = &fio;
    ocfg.verify_image = g_sig_ok;
    ocfg.max_image_size = 1024U;
    ocfg.hash_begin = g_flash_abort;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_init(&ota, &ocfg));
    ocfg.hash_begin = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_reset(&ota));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_on_chunk(&ota, 1U, 0U, sbuf, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_on_commit(&ota, 1U, 1U, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_commit_cmd_handler(&ota, 0));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_bind_link(&ota, &lnk, 200U, "ota"));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_bind_commit_cmd(&ota, &lnk, 201U, "otac"));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_bind(&ota, &lnk, "ota", ODX_MODE_READ_WRITE));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_bind_commit(&ota, &lnk, "otac"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_init(&ota, &ocfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_on_chunk(&ota, 1U, 0U, NULL, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_on_chunk(&ota, 1U, 0U, sbuf, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_bind_link(&ota, NULL, 200U, "ota"));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_bind_commit_cmd(&ota, NULL, 201U, "otac"));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_bind(&ota, NULL, "ota", ODX_MODE_READ_WRITE));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_bind_commit(&ota, NULL, "otac"));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_router_guards_and_ring_wrap_crc);
    RUN_TEST(test_arq_guards_tx_busy_sack_and_linearize);
    RUN_TEST(test_scope_persist_and_ota_guards);
    return UNITY_END();
}
