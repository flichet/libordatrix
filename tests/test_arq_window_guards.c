/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include <string.h>
#include "ordatrix/odx_arq.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_link.h"
#include "ordatrix/odx_persist.h"
#include "ordatrix/odx_router.h"
#include "ordatrix/odx_rs485.h"

void setUp(void) {}

void tearDown(void) {}

typedef struct {
    uint32_t now_ms;
    int32_t rc;
    odx_router_t *reenter_rtr;
    odx_router_cfg_t *reenter_rcfg;
    bool reinit_rtr;
} ra_ctx_t;

static odx_status_t ra_send(void *c, const uint8_t *f, size_t l) {
    (void)f;
    (void)l;
    (void)c;
    return ODX_OK;
}

static int32_t ra_pipe(void *c, const uint8_t *d, uint16_t l) {
    (void)d;
    ra_ctx_t *x = (ra_ctx_t *)c;
    return (x->rc < 0) ? x->rc : (int32_t)l;
}

static void ra_deliv(void *c, const uint8_t *d, size_t l) {
    (void)c;
    (void)d;
    (void)l;
}

static uint32_t ra_tick(void *c) { return ((ra_ctx_t *)c)->now_ms; }

static void ra_local_rx(void *c, uint8_t p, const odx_hdr_t *h, uint16_t dst, const uint8_t *f, size_t l) {
    (void)p;
    (void)h;
    (void)dst;
    (void)f;
    (void)l;
    ra_ctx_t *x = (ra_ctx_t *)c;
    if (x->reinit_rtr && (x->reenter_rtr != NULL)) {
        x->reinit_rtr = false;
        (void)odx_router_init(x->reenter_rtr, x->reenter_rcfg);
    }
}

static uint16_t mk_f(odx_crc_profile_t cp, odx_msg_type_t tp, bool addr, uint16_t src, uint16_t dst, uint32_t seq,
                     uint16_t plen, uint8_t *out, uint16_t cap) {
    uint8_t pld[64];
    memset(pld, 0x2A, sizeof(pld));
    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = ODX_PROTO_VERSION;
    h.msg_type = tp;
    h.flags = odx_flags_with_crc_profile(ODX_FLAG_NONE, cp);
    h.node_id = src;
    h.boot_id = 0x11U;
    h.seq_or_req_id = seq;
    h.payload_len = plen;
    uint16_t ol = 0U;
    if (addr) {
        TEST_ASSERT_EQUAL_INT32(
            ODX_OK, odx_frame_encode_addressed(ODX_CHANNEL_UNIFIED, cap, &h, dst, pld, out, cap, &ol, NULL));
    } else {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, cap, &h, pld, out, cap, &ol, NULL));
    }
    return ol;
}

static int32_t ra_arq_send(void *c, const uint8_t *d, uint16_t n) {
    (void)c;
    (void)d;
    return (int32_t)n;
}

void test_arq_dup_epoch_rst_ack_and_router_overflow(void) {
    ra_ctx_t ctx = {0};
    odx_arq_t arq;
    odx_arq_cfg_t acfg;
    uint8_t ts[4U * 48U], rxs[4U * 48U], arx[128], atx[64], pkt[64];
    const odx_pipe_io_t raw_notick = {ra_pipe, NULL, NULL};

    odx_arq_cfg_init(&acfg);
    acfg.raw_io = &raw_notick;
    acfg.raw_io_ctx = &ctx;
    acfg.on_deliver_bytes = ra_deliv;
    acfg.tx_slots_buf = ts;
    acfg.tx_slots_cap = sizeof(ts);
    acfg.rx_slots_buf = rxs;
    acfg.rx_slots_cap = sizeof(rxs);
    acfg.raw_rx_buf = arx;
    acfg.raw_rx_cap = sizeof(arx);
    acfg.raw_tx_buf = atx;
    acfg.raw_tx_cap = sizeof(atx);
    acfg.window_size = 4U;
    acfg.slot_mtu = 48U;
    acfg.crc_profile = ODX_CRC32C;
    acfg.epoch_id = 0x1234U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_init(&arq, &acfg));

    /* Construct valid DATA packet seq=0, feed twice -> learns peer_epoch + dup_rx++ */
    uint8_t dpay[4] = {1U, 2U, 3U, 4U};
    pkt[0] = 0x41U;
    pkt[1] = 0x51U;
    pkt[2] = ODX_ARQ_PKT_DATA;
    pkt[3] = 0U;
    pkt[4] = 0U;
    pkt[5] = 0U;
    odx_le_write_u16(&pkt[6], 0x5678U);
    odx_le_write_u16(&pkt[8], 4U);
    pkt[10] = 0U;
    pkt[11] = odx_crc8_fast(pkt, 11U);
    memcpy(pkt + ODX_ARQ_HDR_SIZE, dpay, 4U);
    odx_le_write_u32(pkt + ODX_ARQ_HDR_SIZE + 4U, odx_crc_compute(ODX_CRC32C, pkt, ODX_ARQ_HDR_SIZE + 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&arq, pkt, ODX_ARQ_HDR_SIZE + 4U + 4U));
    TEST_ASSERT_TRUE(arq.peer_epoch_known);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&arq, pkt, ODX_ARQ_HDR_SIZE + 4U + 4U));
    TEST_ASSERT_TRUE(arq.stats.dup_rx >= 1U);

    /* rst_ack_pending TX_BUSY vs IO error, poll with unparsed bytes (has_byte_ms set), raw_rx_buf
     * overflow */
    arq.rst_ack_pending = true;
    ctx.rc = ODX_ERR_TX_BUSY;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_poll(&arq, 10U));
    TEST_ASSERT_TRUE(arq.raw_tx_len > 0U);
    ctx.rc = ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_arq_poll(&arq, 11U));
    arq.raw_tx_len = 0U;
    arq.raw_tx_off = 0U;
    ctx.rc = 0;

    uint8_t partial_long[200];
    memset(partial_long, 0x41, sizeof(partial_long));
    pkt[0] = 0x41U;
    pkt[1] = 0x51U;
    pkt[2] = ODX_ARQ_PKT_DATA;
    pkt[3] = 0U;
    odx_le_write_u16(&pkt[8], 40U);
    pkt[10] = 0U;
    pkt[11] = odx_crc8_fast(pkt, 11U);
    memcpy(partial_long, pkt, ODX_ARQ_HDR_SIZE);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&arq, partial_long, sizeof(partial_long)));
    arq.raw_rx_has_byte_ms = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_poll(&arq, 100U));

    /* Router: poll without has_byte_ms sets timestamp, plus oversized partial burst hitting
     * BUFFER_TOO_SMALL */
    odx_router_t rtr;
    odx_router_cfg_t rcfg = {0};
    odx_router_port_cfg_t rpc[2] = {0};
    odx_router_port_t rp[2];
    odx_router_route_t rr[2];
    uint8_t rx0[128], rx1[128];
    rpc[0].channel_mode = ODX_CHANNEL_UNIFIED;
    rpc[0].max_frame_size = 64U;
    rpc[0].rx_buf = rx0;
    rpc[0].rx_buf_cap = 128U;
    rpc[0].send_bytes = ra_send;
    rpc[1] = rpc[0];
    rpc[1].rx_buf = rx1;
    rcfg.port_cfgs = rpc;
    rcfg.ports = rp;
    rcfg.port_count = 2U;
    rcfg.routes = rr;
    rcfg.route_cap = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_init(&rtr, &rcfg));
    uint8_t fh[160];
    memset(fh, 0x7E, sizeof(fh));
    uint16_t lf = mk_f(ODX_CRC32C, ODX_MSG_CMD_EXEC, false, 3U, 0U, 1U, 36U, fh, sizeof(fh));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, fh, 30U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_poll(&rtr, 50U));
    TEST_ASSERT_TRUE(lf > 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, fh, sizeof(fh)));
    rp[0].rx_parsing = true;
    rp[0].rx_count = sizeof(rx0);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_router_feed_bytes(&rtr, 0U, fh, 4U));
    /* Broadcast src=0xFFFF skips dynamic route learning */
    lf = mk_f(ODX_CRC32C, ODX_MSG_TELEMETRY_BATCH, false, ODX_NODE_ID_BROADCAST, 0U, 9U, 8U, fh, sizeof(fh));
    rp[0].rx_parsing = false;
    rp[0].rx_count = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, fh, lf));
}

static void test_arq_epoch_zero_stale_dup_and_sack_clauses(void) {
    ra_ctx_t ctx = {0};
    odx_pipe_io_t raw_io = {ra_arq_send, ra_tick, NULL};
    uint8_t tx_slots[4U * 32U], rx_slots[4U * 32U], raw_rx[256], raw_tx[256];
    odx_arq_cfg_t cfg;
    odx_arq_cfg_init(&cfg);
    cfg.raw_io = &raw_io;
    cfg.raw_io_ctx = &ctx;
    cfg.on_deliver_bytes = ra_deliv;
    cfg.app_ctx = &ctx;
    cfg.tx_slots_buf = tx_slots;
    cfg.tx_slots_cap = sizeof(tx_slots);
    cfg.rx_slots_buf = rx_slots;
    cfg.rx_slots_cap = sizeof(rx_slots);
    cfg.raw_rx_buf = raw_rx;
    cfg.raw_rx_cap = sizeof(raw_rx);
    cfg.raw_tx_buf = raw_tx;
    cfg.raw_tx_cap = sizeof(raw_tx);
    cfg.window_size = 4U;
    cfg.slot_mtu = 32U;
    cfg.crc_profile = ODX_CRC32C;
    cfg.epoch_id = 0U;
    cfg.boot_id = 0x10000U; /* exercises derive_epoch folded == 0 -> 1 */
    odx_arq_t arq;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_init(&arq, &cfg));

    uint8_t d4[4] = {1U, 2U, 3U, 4U}, pkt[64];
    /* Write 3 slots; mark slot 1 rtt_sampled & slot 2 retransmitted; SACK non-matching &
     * RTT-sampled */
    for (int i = 0; i < 3; ++i)
        TEST_ASSERT_EQUAL_INT32(4, odx_arq_write(&arq, d4, 4U));
    arq.tx_slots[1].rtt_sampled = true;
    arq.tx_slots[2].retransmitted = true;
    uint16_t pe = 0x5555U;
    uint8_t ptag = (uint8_t)((arq.local_epoch_id & 0xFFU) ^ (arq.local_epoch_id >> 8));
    memset(pkt, 0, sizeof(pkt));
    odx_le_write_u16(&pkt[0], ODX_ARQ_MAGIC);
    pkt[2] = (uint8_t)(ODX_ARQ_PKT_ACK | ODX_ARQ_FLAG_ACK_VALID);
    pkt[3] = 0U;
    pkt[4] = 1U;
    pkt[5] = 0x05U; /* sack bits 0 (seq 2, rtt_sampled) and 2 (seq 4, absent!) */
    odx_le_write_u16(&pkt[6], pe);
    odx_le_write_u16(&pkt[8], 0U);
    pkt[10] = ptag;
    pkt[11] = odx_crc8_fast(pkt, 11U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&arq, pkt, ODX_ARQ_HDR_SIZE));

    /* Cumulative ACK advancing past slot 1 (rtt_sampled) and slot 2 (retransmitted) */
    arq.tx_slots[2].sacked = false;
    arq.tx_slots[2].retransmitted = true;
    pkt[4] = 3U;
    pkt[5] = 0U;
    pkt[11] = odx_crc8_fast(pkt, 11U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&arq, pkt, ODX_ARQ_HDR_SIZE));

    /* Stale duplicate DATA with seq = rcv_nxt - 5 (diff >= 128) */
    uint8_t dpkt[64];
    odx_le_write_u16(&dpkt[0], ODX_ARQ_MAGIC);
    dpkt[2] = ODX_ARQ_PKT_DATA;
    dpkt[3] = 250U;
    dpkt[4] = 3U;
    dpkt[5] = 0U;
    odx_le_write_u16(&dpkt[6], pe);
    odx_le_write_u16(&dpkt[8], 4U);
    dpkt[10] = ptag;
    dpkt[11] = odx_crc8_fast(dpkt, 11U);
    memcpy(&dpkt[12], d4, 4U);
    uint32_t tc = odx_crc32c(dpkt, 16U);
    odx_le_write_u32(&dpkt[16], tc);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&arq, dpkt, 20U));
    TEST_ASSERT_TRUE(arq.stats.dup_rx >= 1U);
}

static void test_arq_clockless_sack_ooo_dup_and_router_dedup_edges(void) {
    ra_ctx_t ctx = {0};
    odx_pipe_io_t raw_notick = {ra_pipe, NULL, NULL};
    odx_pipe_io_t raw_tick = {ra_pipe, ra_tick, NULL};
    uint8_t tx_slots[4U * 32U], rx_slots[4U * 32U], raw_rx[256], raw_tx[256];
    odx_arq_cfg_t cfg;
    odx_arq_cfg_init(&cfg);
    cfg.raw_io = &raw_notick;
    cfg.raw_io_ctx = &ctx;
    cfg.on_deliver_bytes = ra_deliv;
    cfg.app_ctx = &ctx;
    cfg.tx_slots_buf = tx_slots;
    cfg.tx_slots_cap = sizeof(tx_slots);
    cfg.rx_slots_buf = rx_slots;
    cfg.rx_slots_cap = sizeof(rx_slots);
    cfg.raw_rx_buf = raw_rx;
    cfg.raw_rx_cap = sizeof(raw_rx);
    cfg.raw_tx_buf = raw_tx;
    cfg.raw_tx_cap = sizeof(raw_tx);
    cfg.window_size = 4U;
    cfg.slot_mtu = 32U;
    cfg.crc_profile = ODX_CRC32C;
    cfg.epoch_id = 0x1234U;
    odx_arq_t arq;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_init(&arq, &cfg));

    /* Clockless TX/SACK + rttvar_x4==0 RTO + fast_retx_done + already-sacked SACK */
    uint8_t d4[4] = {1U, 2U, 3U, 4U}, pkt[64];
    for (int i = 0; i < 4; ++i)
        TEST_ASSERT_EQUAL_INT32(4, odx_arq_write(&arq, d4, 4U));
    arq.rttvar_x4 = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_poll(&arq, 10U));
    uint16_t pe = 0x5555U;
    uint8_t ptag = (uint8_t)((arq.local_epoch_id & 0xFFU) ^ (arq.local_epoch_id >> 8));
    memset(pkt, 0, sizeof(pkt));
    odx_le_write_u16(&pkt[0], ODX_ARQ_MAGIC);
    pkt[2] = (uint8_t)(ODX_ARQ_PKT_ACK | ODX_ARQ_FLAG_ACK_VALID);
    pkt[3] = 0U;
    pkt[4] = 1U;
    pkt[5] = 0x02U; /* sack seq 3 */
    odx_le_write_u16(&pkt[6], pe);
    odx_le_write_u16(&pkt[8], 0U);
    pkt[10] = ptag;
    pkt[11] = odx_crc8_fast(pkt, 11U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&arq, pkt, ODX_ARQ_HDR_SIZE));
    arq.tx_slots[3].sacked = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&arq, pkt, ODX_ARQ_HDR_SIZE)); /* fast_retx_done & hs->sacked */

    /* OOO DATA twice (duplicate OOO) + RST_SYN under TX_BUSY + poll TX_BUSY & IO + delayed ACK busy
     */
    pkt[2] = ODX_ARQ_PKT_DATA;
    pkt[3] = 2U;
    pkt[4] = 1U;
    pkt[5] = 0U;
    odx_le_write_u16(&pkt[8], 4U);
    pkt[11] = odx_crc8_fast(pkt, 11U);
    memcpy(&pkt[12], d4, 4U);
    odx_le_write_u32(&pkt[16], odx_crc32c(pkt, 16U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&arq, pkt, 20U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&arq, pkt, 20U));
    ctx.rc = (int32_t)ODX_ERR_TX_BUSY;
    arq.rx_contiguous_since_ack = 1U;
    TEST_ASSERT_EQUAL_INT32(0, odx_arq_write(&arq, d4, 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_poll(&arq, 100U));
    arq.rst_syn_pending = true;
    arq.rst_ack_pending = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_poll(&arq, 105U));
    ctx.rc = (int32_t)ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_arq_poll(&arq, 110U));

    cfg.raw_io = &raw_tick;
    ctx.rc = 0;
    ctx.now_ms = 10U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_init(&arq, &cfg));
    ctx.rc = (int32_t)ODX_ERR_TX_BUSY;
    cfg.ack_delay_ms = 5U;
    pkt[2] = ODX_ARQ_PKT_RST_SYN;
    pkt[3] = 0U;
    pkt[4] = 0U;
    pkt[5] = 0U;
    odx_le_write_u16(&pkt[8], 0U);
    pkt[11] = odx_crc8_fast(pkt, 11U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&arq, pkt, ODX_ARQ_HDR_SIZE));
    arq.ack_pending = true;
    arq.ack_timer_armed = true;
    arq.ack_pending_since_ms = 0U;
    ctx.now_ms = 10U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&arq, pkt, ODX_ARQ_HDR_SIZE));

    /* Router route guards + dedup multi-field mismatches + feed NULL + RX timeout */
    static uint8_t rb0[256], rb1[256];
    odx_router_route_t routes[2];
    odx_router_port_cfg_t pcfg[2] = {{ODX_CHANNEL_DGRAM, 128U, rb0, sizeof(rb0), ra_send, &ctx, NULL},
                                     {ODX_CHANNEL_PIPE, 128U, rb1, sizeof(rb1), ra_send, &ctx, NULL}};
    odx_router_port_t ports[2];
    odx_router_cfg_t rcfg;
    memset(&rcfg, 0, sizeof(rcfg));
    rcfg.port_cfgs = pcfg;
    rcfg.ports = ports;
    rcfg.port_count = 2U;
    rcfg.routes = routes;
    rcfg.route_cap = 2U;
    rcfg.local_node_id = 1U;
    rcfg.on_local_frame = ra_local_rx;
    rcfg.local_ctx = &ctx;
    rcfg.now_ms = ra_tick;
    rcfg.time_ctx = &ctx;
    odx_router_t rtr;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_init(&rtr, &rcfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_add_static_route(&rtr, ODX_NODE_ID_BROADCAST, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_add_static_route(&rtr, ODX_NODE_ID_ANY, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_feed_bytes(&rtr, 0U, NULL, 1U));
    uint8_t rf[64];
    uint16_t rfl = mk_f(ODX_CRC32C, ODX_MSG_CMD_EXEC, true, 5U, 9U, 1U, 2U, rf, sizeof(rf));
    uint32_t fcrc = odx_le_read_u32(rf + rfl - 4U);
    rtr.dedup[0].valid = true;
    rtr.dedup[0].frame_crc = fcrc;
    rtr.dedup[0].src_node_id = 5U;
    rtr.dedup[0].dst_node_id = 8U;
    rtr.dedup[0].seq = 2U;
    rtr.dedup[0].msg_type = 0U;
    rtr.dedup[0].flags = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, rf, rfl));
    rtr.dedup[0].dst_node_id = 9U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, rf, rfl));
    rtr.dedup[0].seq = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, rf, rfl));
    rtr.dedup[0].msg_type = (uint8_t)ODX_MSG_CMD_EXEC;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, rf, rfl));
    ctx.now_ms = 5U;
    uint8_t part[3] = {0x4FU, 0x58U, 0x01U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 1U, part, 3U));
    ctx.now_ms = 25U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_poll(&rtr, 25U));
    ports[1].rx_parsing = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_poll(&rtr, 30U));
}

void test_arq_transport_vtable_and_tx_busy_pending(void) {
    odx_transport_t tr = odx_arq_transport();
    TEST_ASSERT_FALSE(tr.is_ready(NULL));
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_INVALID_ARG, tr.poll(NULL, NULL, 0U));

    ra_ctx_t ctx = {0};
    odx_arq_t arq;
    memset(&arq, 0, sizeof(arq));
    TEST_ASSERT_FALSE(tr.is_ready(&arq));
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_INVALID_ARG, tr.poll(&arq, NULL, 0U));

    uint8_t ts[4U * 48U], rxs[4U * 48U], arx[128], atx[64];
    const odx_pipe_io_t raw_io = {ra_pipe, ra_tick, NULL};
    odx_arq_cfg_t acfg;
    odx_arq_cfg_init(&acfg);
    acfg.raw_io = &raw_io;
    acfg.raw_io_ctx = &ctx;
    acfg.on_deliver_bytes = ra_deliv;
    acfg.tx_slots_buf = ts;
    acfg.tx_slots_cap = sizeof(ts);
    acfg.rx_slots_buf = rxs;
    acfg.rx_slots_cap = sizeof(rxs);
    acfg.raw_rx_buf = arx;
    acfg.raw_rx_cap = sizeof(arx);
    acfg.raw_tx_buf = atx;
    acfg.raw_tx_cap = sizeof(atx);
    acfg.slot_mtu = 48U;
    acfg.window_size = 4U;
    acfg.crc_profile = ODX_CRC32C;
    acfg.epoch_id = 0x1234U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_init(&arq, &acfg));
    TEST_ASSERT_TRUE(tr.is_ready(&arq));

    /* raw_io returning ODX_ERR_TX_BUSY holds slot 0 in raw_tx_buf and queues slot 1 pending_tx */
    ctx.rc = (int32_t)ODX_ERR_TX_BUSY;
    const uint8_t msg[4] = {1U, 2U, 3U, 4U};
    TEST_ASSERT_EQUAL_INT32((int32_t)sizeof(msg), tr.send_reliable(&arq, msg, (uint16_t)sizeof(msg)));
    TEST_ASSERT_EQUAL_INT32((int32_t)sizeof(msg), tr.send_reliable(&arq, msg, (uint16_t)sizeof(msg)));
    TEST_ASSERT_TRUE(arq.raw_tx_len > 0U);
    TEST_ASSERT_TRUE(arq.tx_slots[1].pending_tx);

    ctx.rc = 1;
    ctx.now_ms = 10U;
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_OK, tr.poll(&arq, NULL, 10U));
    TEST_ASSERT_EQUAL_UINT16(0U, arq.raw_tx_len);
    TEST_ASSERT_FALSE(arq.tx_slots[1].pending_tx);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_arq_dup_epoch_rst_ack_and_router_overflow);
    RUN_TEST(test_arq_epoch_zero_stale_dup_and_sack_clauses);
    RUN_TEST(test_arq_clockless_sack_ooo_dup_and_router_dedup_edges);
    RUN_TEST(test_arq_transport_vtable_and_tx_busy_pending);
    return UNITY_END();
}
