/* SPDX-License-Identifier: Apache-2.0 */
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_router.h"
#include "ordatrix/odx_rs485.h"

#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

typedef struct {
    odx_status_t dma_rc;
    uint32_t tick;
    int tx_cnt;
    uint8_t last_tx[256];
    uint16_t last_len;
} rs_ctx_t;

static void rs_de(void *ctx, bool h) {
    (void)ctx;
    (void)h;
}
static odx_status_t rs_dma(void *ctx, const uint8_t *d, uint16_t n) {
    rs_ctx_t *c = (rs_ctx_t *)ctx;
    if (c->dma_rc != ODX_OK) return c->dma_rc;
    c->tx_cnt++;
    if (n <= sizeof(c->last_tx)) {
        memcpy(c->last_tx, d, n);
        c->last_len = n;
    }
    return ODX_OK;
}
static uint32_t rs_tick(void *ctx) { return ((rs_ctx_t *)ctx)->tick; }
static void rs_dummy_text(void *ctx, const char *s, size_t n) {
    (void)ctx;
    (void)s;
    (void)n;
}
static void rs_dummy_rx(void *ctx, const uint8_t *f, uint16_t n, const odx_hdr_t *h, uint16_t dst) {
    (void)ctx;
    (void)f;
    (void)n;
    (void)h;
    (void)dst;
}

static void encode_msg(uint8_t type, uint16_t src, uint16_t dst, uint32_t seq, uint16_t max_f, uint8_t *out,
                       uint16_t cap, uint16_t *olen) {
    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = ODX_PROTO_VERSION;
    h.msg_type = type;
    h.node_id = src;
    h.boot_id = 1U;
    h.seq_or_req_id = seq;
    h.flags = odx_flags_with_crc_profile(ODX_FLAG_NONE, ODX_CRC32C);
    static const uint8_t p[4] = {1U, 2U, 3U, 4U};
    h.payload_len = sizeof(p);
    if (dst != 0U) {
        TEST_ASSERT(odx_frame_encode_addressed(ODX_CHANNEL_UNIFIED, max_f, &h, dst, p, out, cap, olen, NULL) == ODX_OK);
    } else {
        TEST_ASSERT(odx_frame_encode(ODX_CHANNEL_UNIFIED, max_f, &h, p, out, cap, olen, NULL) == ODX_OK);
    }
}

static void test_rs485_matrix(void) {
    rs_ctx_t rctx = {ODX_OK, 10U, 0, {0}, 0U};
    odx_rs485_hw_t hw = {rs_de, rs_dma, NULL, NULL};
    uint8_t txq[256], rxr[256], frm[80];
    char tap[16];
    odx_rs485_t rs;
    odx_rs485_cfg_t rc;
    odx_rs485_cfg_init(&rc);
    rc.mode = ODX_RS485_MODE_RS422_FULL_DUPLEX;
    rc.local_node_id = 1U;
    rc.max_frame_size = 64U;
    rc.hw = &hw;
    rc.hw_ctx = &rctx;
    rc.tx_queue_buf = txq;
    rc.tx_queue_cap = sizeof(txq);
    rc.rx_raw_buf = rxr;
    rc.rx_raw_cap = sizeof(rxr);
    rc.tap_line_buf = tap;
    rc.tap_line_cap = sizeof(tap);
    rc.on_text_line = rs_dummy_text;
    rc.tap_line_buf = NULL;
    TEST_ASSERT(odx_rs485_init(&rs, &rc) == ODX_ERR_INVALID_ARG);
    rc.tap_line_buf = tap;
    rc.rx_raw_buf = NULL;
    TEST_ASSERT(odx_rs485_init(&rs, &rc) == ODX_ERR_INVALID_ARG);
    rc.rx_raw_buf = rxr;
    rc.tx_queue_buf = NULL;
    TEST_ASSERT(odx_rs485_init(&rs, &rc) == ODX_ERR_INVALID_ARG);
    rc.tx_queue_buf = txq;
    TEST_ASSERT(odx_rs485_init(&rs, &rc) == ODX_OK);

    TEST_ASSERT(odx_rs485_enqueue_frame(NULL, frm, 25U, ODX_RS485_PRIO_AUTO) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_rs485_enqueue_frame(&rs, NULL, 25U, ODX_RS485_PRIO_AUTO) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_rs485_enqueue_frame(&rs, frm, 0U, ODX_RS485_PRIO_AUTO) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_rs485_feed_rx(NULL, frm, 1U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_rs485_feed_rx(&rs, NULL, 1U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_rs485_ingest_dma_ring(NULL, rxr, 128U, 0U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_rs485_ingest_dma_ring(&rs, NULL, 128U, 0U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_rs485_ingest_dma_ring(&rs, rxr, 0U, 0U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_rs485_ingest_dma_ring(&rs, rxr, 128U, 128U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_rs485_poll(NULL, 0U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_rs485_tap_flush(NULL) == ODX_ERR_INVALID_ARG);

    static const uint8_t osc_seq[] = {0x1BU, ']', '0', ';', 'x', 0x07U, 0x1BU, ']', 'a', 0x1BU,
                                      '\\',  '0', '1', '2', '3', '4',   '5',   '6', '7', '8',
                                      '9',   'A', 'B', 'C', 'D', 'E',   'F',   'G', '\n'};
    TEST_ASSERT(odx_rs485_feed_rx(&rs, osc_seq, sizeof(osc_seq)) == ODX_OK);
    odx_rs485_stats_t rsts;
    TEST_ASSERT(odx_rs485_get_stats(&rs, &rsts) == ODX_OK);
    TEST_ASSERT(rsts.tap_overflow_drops > 0U);

    uint16_t flen = 0U;
    encode_msg(ODX_MSG_SCHEMA_RESP, 2U, 0U, 1U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_rs485_enqueue_frame(&rs, frm, flen, ODX_RS485_PRIO_AUTO) == ODX_OK);
    TEST_ASSERT(odx_rs485_on_uart_tc(&rs, 5U) == ODX_OK);
    encode_msg(ODX_MSG_CMD_PREPARE_ACK, 2U, 0U, 2U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_rs485_enqueue_frame(&rs, frm, flen, ODX_RS485_PRIO_AUTO) == ODX_OK);
    TEST_ASSERT(odx_rs485_on_uart_tc(&rs, 6U) == ODX_OK);

    /* Master with inter_frame_guard_ms > 0 + Slave auto-addressing & piggyback */
    hw.get_tick_ms = rs_tick;
    rc.mode = ODX_RS485_MODE_RS485_MASTER;
    rc.inter_frame_guard_ms = 5U;
    rc.on_frame = rs_dummy_rx;
    TEST_ASSERT(odx_rs485_init(&rs, &rc) == ODX_OK);
    encode_msg(ODX_MSG_CMD_EXEC, 1U, 2U, 3U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_rs485_enqueue_frame(&rs, frm, flen, ODX_RS485_PRIO_CONTROL) == ODX_OK);
    TEST_ASSERT(odx_rs485_on_uart_tc(&rs, 10U) == ODX_OK);
    encode_msg(ODX_MSG_ACK, 2U, 1U, 3U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_rs485_feed_rx(&rs, frm, flen) == ODX_OK);
    rctx.tick = 11U;
    TEST_ASSERT(odx_rs485_poll(&rs, 11U) == ODX_OK);
    rctx.tick = 20U;
    TEST_ASSERT(odx_rs485_poll(&rs, 20U) == ODX_OK);

    /* Slave with queued unaddressed + broadcast frame -> auto-addressed on burst */
    rc.mode = ODX_RS485_MODE_RS485_SLAVE;
    rc.local_node_id = 5U;
    rc.echo_suppress = true;
    rc.turnaround_delay_ms = 0U;
    rc.max_piggyback_frames = 2U;
    rc.max_grant_bytes = 256U;
    TEST_ASSERT(odx_rs485_init(&rs, &rc) == ODX_OK);
    encode_msg(ODX_MSG_CMD_EXEC, 5U, 0U, 4U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_rs485_enqueue_frame(&rs, frm, flen, ODX_RS485_PRIO_CONTROL) == ODX_OK);
    encode_msg(ODX_MSG_CMD_EXEC, 5U, ODX_NODE_ID_BROADCAST, 5U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_rs485_enqueue_frame(&rs, frm, flen, ODX_RS485_PRIO_CONTROL) == ODX_OK);
    encode_msg(ODX_MSG_CMD_EXEC, 1U, 5U, 6U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_rs485_feed_rx(&rs, frm, flen) == ODX_OK);
    TEST_ASSERT(odx_rs485_on_uart_tc(&rs, 25U) == ODX_OK);
    rctx.tick = 40U;
    TEST_ASSERT(odx_rs485_poll(&rs, 40U) == ODX_OK);

    /* Slave grant burst byte cap + memmove + seal_addressed overflow + raw_stream_mode TX errors */
    rc.max_grant_bytes = 40U;
    TEST_ASSERT(odx_rs485_init(&rs, &rc) == ODX_OK);
    encode_msg(ODX_MSG_CMD_EXEC, 5U, 0U, 7U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_rs485_enqueue_frame(&rs, frm, flen, ODX_RS485_PRIO_CONTROL) == ODX_OK);
    TEST_ASSERT(odx_rs485_enqueue_frame(&rs, frm, flen, ODX_RS485_PRIO_CONTROL) == ODX_OK);
    encode_msg(ODX_MSG_CMD_EXEC, 1U, 5U, 8U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_rs485_feed_rx(&rs, frm, flen) == ODX_OK);
    /* Foreign addressed RX skip (dst=99 != local 5) + raw_stream_mode TX */
    encode_msg(ODX_MSG_CMD_EXEC, 1U, 99U, 9U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_rs485_feed_rx(&rs, frm, flen) == ODX_OK);

    rc.mode = ODX_RS485_MODE_RS422_FULL_DUPLEX;
    rc.raw_stream_mode = false;
    TEST_ASSERT(odx_rs485_init(&rs, &rc) == ODX_OK);
    const odx_pipe_io_t *up = odx_rs485_upper_pipe_io();
    encode_msg(ODX_MSG_CMD_EXEC, 1U, 2U, 10U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(up->send_bytes(&rs, frm, (uint16_t)(flen - 1U)) == (int32_t)ODX_ERR_BAD_LENGTH);
    rctx.dma_rc = ODX_ERR_IO;
    TEST_ASSERT(up->send_bytes(&rs, frm, flen) == (int32_t)ODX_ERR_IO);
    rctx.dma_rc = ODX_ERR_TX_BUSY;
    TEST_ASSERT(up->send_bytes(&rs, frm, flen) == 0);
    rctx.dma_rc = ODX_OK;
    TEST_ASSERT(odx_rs485_init(&rs, &rc) == ODX_OK);
    TEST_ASSERT(up->send_bytes(&rs, frm, flen) == (int32_t)flen);
    /* Control byte strip (< 0x20 non-whitespace) + slave 64B unaddressed overflow on seal_addressed
     */
    static const uint8_t ctrl_b[4] = {0x01U, 'h', '\n', 0x7FU};
    TEST_ASSERT(odx_rs485_feed_rx(&rs, ctrl_b, sizeof(ctrl_b)) == ODX_OK);
    rc.mode = ODX_RS485_MODE_RS485_SLAVE;
    rc.local_node_id = 5U;
    TEST_ASSERT(odx_rs485_init(&rs, &rc) == ODX_OK);
    odx_hdr_t maxh;
    memset(&maxh, 0, sizeof(maxh));
    maxh.magic = ODX_FRAME_MAGIC;
    maxh.proto_ver = ODX_PROTO_VERSION;
    maxh.msg_type = ODX_MSG_CMD_EXEC;
    maxh.node_id = 5U;
    maxh.boot_id = 1U;
    maxh.payload_len = 64U - ODX_HDR_SIZE - ODX_CRC_SIZE;
    uint8_t bigp[40] = {0};
    TEST_ASSERT(odx_frame_encode(ODX_CHANNEL_UNIFIED, 64U, &maxh, bigp, frm, sizeof(frm), &flen, NULL) == ODX_OK);
    TEST_ASSERT(odx_rs485_enqueue_frame(&rs, frm, flen, ODX_RS485_PRIO_CONTROL) == ODX_OK);
    encode_msg(ODX_MSG_CMD_EXEC, 1U, 5U, 11U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_rs485_feed_rx(&rs, frm, flen) == ODX_OK);
}

typedef struct {
    odx_status_t rc;
    int cnt;
} r_tx_t;

static odx_status_t rt_send(void *ctx, const uint8_t *f, size_t n) {
    (void)f;
    (void)n;
    r_tx_t *tx = (r_tx_t *)ctx;
    tx->cnt++;
    return tx->rc;
}

static void test_router_matrix(void) {
    r_tx_t tx0 = {ODX_OK, 0}, tx1 = {ODX_ERR_TX_BUSY, 0};
    odx_router_t rt;
    odx_router_cfg_t rtc;
    odx_router_port_cfg_t pcfg[2];
    odx_router_port_t ports[2];
    odx_router_route_t routes[4];
    uint8_t rbuf0[128], rbuf1[128], frm[80];
    memset(&rtc, 0, sizeof(rtc));
    memset(pcfg, 0, sizeof(pcfg));
    pcfg[0].channel_mode = ODX_CHANNEL_UNIFIED;
    pcfg[0].max_frame_size = 64U;
    pcfg[0].rx_buf = rbuf0;
    pcfg[0].rx_buf_cap = sizeof(rbuf0);
    pcfg[0].send_bytes = rt_send;
    pcfg[0].send_ctx = &tx0;
    pcfg[1].channel_mode = ODX_CHANNEL_UNIFIED;
    pcfg[1].max_frame_size = 64U;
    pcfg[1].rx_buf = rbuf1;
    pcfg[1].rx_buf_cap = sizeof(rbuf1);
    pcfg[1].send_bytes = rt_send;
    pcfg[1].send_ctx = &tx1;
    rtc.port_cfgs = pcfg;
    rtc.ports = ports;
    rtc.port_count = 2U;
    rtc.routes = routes;
    rtc.route_cap = 4U;
    rtc.local_node_id = 10U;
    rtc.flood_unknown = true;
    TEST_ASSERT(odx_router_init(&rt, &rtc) == ODX_OK);
    TEST_ASSERT(odx_router_feed_bytes(NULL, 0U, frm, 1U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_router_feed_bytes(&rt, 5U, frm, 1U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_router_feed_bytes(&rt, 0U, NULL, 1U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_router_poll(NULL, 10U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_router_poll(&rt, 10U) == ODX_OK);
    TEST_ASSERT(odx_router_feed_bytes(&rt, 0U, (const uint8_t *)"x", 1U) == ODX_OK);
    TEST_ASSERT(odx_router_poll(&rt, 600U) == ODX_OK);

    /* Unicast unknown destination with flood_unknown=true hitting port 1 TX_BUSY, src=0 & broadcast
     * skip */
    uint16_t flen = 0U;
    encode_msg(ODX_MSG_CMD_EXEC, 2U, 20U, 1U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_router_feed_bytes(&rt, 0U, frm, flen) == ODX_OK);
    encode_msg(ODX_MSG_CMD_EXEC, 3U, ODX_NODE_ID_BROADCAST, 2U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_router_feed_bytes(&rt, 0U, frm, flen) == ODX_OK);
    encode_msg(ODX_MSG_CMD_EXEC, 10U, 20U, 3U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_router_feed_bytes(&rt, 0U, frm, flen) == ODX_OK);
    /* Static route preserved on dynamic src refresh + dedup partial field mismatches */
    TEST_ASSERT(odx_router_add_static_route(&rt, 30U, 1U) == ODX_OK);
    tx1.rc = ODX_OK;
    encode_msg(ODX_MSG_CMD_EXEC, 30U, 20U, 4U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_router_feed_bytes(&rt, 0U, frm, flen) == ODX_OK);
    bool is_stat = false;
    TEST_ASSERT(odx_router_lookup(&rt, 30U, NULL, &is_stat) == ODX_OK && is_stat);
    encode_msg(ODX_MSG_CMD_EXEC, 30U, 21U, 4U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_router_feed_bytes(&rt, 0U, frm, flen) == ODX_OK);
    encode_msg(ODX_MSG_CMD_EXEC, 30U, 20U, 99U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_router_feed_bytes(&rt, 0U, frm, flen) == ODX_OK);
    encode_msg(ODX_MSG_HEARTBEAT, 30U, 20U, 4U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_router_feed_bytes(&rt, 0U, frm, flen) == ODX_OK);

    /* Router: LRU dynamic route eviction over static route + broadcast src skip + wrap header +
     * feed stall */
    odx_router_clear_dynamic_routes(NULL);
    encode_msg(ODX_MSG_CMD_EXEC, 40U, 20U, 5U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_router_feed_bytes(&rt, 0U, frm, flen) == ODX_OK);
    encode_msg(ODX_MSG_CMD_EXEC, 41U, 20U, 6U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_router_feed_bytes(&rt, 0U, frm, flen) == ODX_OK);
    encode_msg(ODX_MSG_CMD_EXEC, 42U, 20U, 7U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_router_feed_bytes(&rt, 0U, frm, flen) == ODX_OK);
    encode_msg(ODX_MSG_CMD_EXEC, ODX_NODE_ID_BROADCAST, 20U, 8U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_router_feed_bytes(&rt, 0U, frm, flen) == ODX_OK);
    /* Force ring wrap on b1 read (rx_off = cap - 1) and multi-byte stall inside feed_bytes */
    rt.cfg.ports[0].rx_off = sizeof(rbuf0) - 1U;
    encode_msg(ODX_MSG_CMD_EXEC, 30U, 20U, 10U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_router_feed_bytes(&rt, 0U, frm, flen) == ODX_OK);
    const uint8_t partial3[3] = {0x4FU, 0x58U, 0x01U};
    TEST_ASSERT(odx_router_feed_bytes(&rt, 0U, partial3, 3U) == ODX_OK);
    TEST_ASSERT(odx_router_poll(&rt, 600U) == ODX_OK);
    TEST_ASSERT(odx_router_feed_bytes(&rt, 0U, partial3, 1U) == ODX_OK);
    rt.cfg.ports[0].rx_last_byte_ms = 0U;
    TEST_ASSERT(odx_router_feed_bytes(&rt, 0U, frm, flen) == ODX_OK);

    odx_router_stats_t rts;
    TEST_ASSERT(odx_router_get_stats(&rt, &rts) == ODX_OK);

    /* RS485 extended checks: raw stream mode, tap overflow & ANSI esc, burst errors, master/slave
     * reply variants */
    rs_ctx_t rc = {ODX_OK, 10U, 0, {0}, 0U};
    odx_rs485_hw_t hw = {rs_de, rs_dma, rs_tick, NULL};
    uint8_t tq[512], rr[256];
    char tapb[16];
    odx_rs485_t rs;
    odx_rs485_cfg_t cfg;
    odx_rs485_cfg_init(&cfg);
    cfg.mode = ODX_RS485_MODE_RS422_FULL_DUPLEX;
    cfg.max_frame_size = 128U;
    cfg.raw_stream_mode = true;
    cfg.hw = &hw;
    cfg.hw_ctx = &rc;
    cfg.tx_queue_buf = tq;
    cfg.tx_queue_cap = sizeof(tq);
    cfg.rx_raw_buf = rr;
    cfg.rx_raw_cap = sizeof(rr);
    cfg.on_text_line = rs_dummy_text;
    cfg.tap_line_buf = tapb;
    cfg.tap_line_cap = sizeof(tapb);
    cfg.on_frame = rs_dummy_rx;
    TEST_ASSERT(odx_rs485_init(&rs, &cfg) == ODX_OK);
    TEST_ASSERT(odx_rs485_poll(NULL, 0U) == ODX_ERR_INVALID_ARG);
    const odx_pipe_io_t *rs_pio = odx_rs485_upper_pipe_io();
    TEST_ASSERT(rs_pio->get_tick_ms(NULL) == 0U);
    TEST_ASSERT(rs_pio->send_bytes(&rs, (const uint8_t *)"RAW", 3U) == 3);
    TEST_ASSERT(odx_rs485_feed_rx(&rs, (const uint8_t *)"RX", 2U) == ODX_OK);

    /* Tap buffer overflow + ANSI ESC sequences (>32B, invalid ctrl, CSI finalize, CSI re-enter) */
    cfg.raw_stream_mode = false;
    cfg.mode = ODX_RS485_MODE_RS485_MASTER;
    cfg.local_node_id = 1U;
    cfg.echo_suppress = true;
    TEST_ASSERT(odx_rs485_init(&rs, &cfg) == ODX_OK);
    uint8_t tap_spam[64];
    memset(tap_spam, 'A', sizeof(tap_spam));
    TEST_ASSERT(odx_rs485_feed_rx(&rs, tap_spam, sizeof(tap_spam)) == ODX_OK);
    static const uint8_t esc_seq[] = {0x1BU, '[',   '1', ';',   '3', '1', 'm', 0x1BU, '[', '0',    '1', '2', '3', '4',
                                      '5',   '6',   '7', '8',   '9', '0', '1', '2',   '3', '4',    '5', '6', '7', '8',
                                      '9',   '0',   '1', '2',   '3', '4', '5', '6',   '7', '8',    '9', '0', '1', '2',
                                      'm',   0x1BU, '[', 0x1BU, '[', '2', 'J', 0x1BU, 'X', '\x01', '\n'};
    TEST_ASSERT(odx_rs485_feed_rx(&rs, esc_seq, sizeof(esc_seq)) == ODX_OK);

    /* upper_pipe_io send_bytes errors & partial valid + truncated trailing frame */
    TEST_ASSERT(rs_pio->send_bytes(NULL, frm, 4U) == (int32_t)ODX_ERR_INVALID_ARG);
    uint8_t bad_b[4] = {1, 2, 3, 4};
    TEST_ASSERT(rs_pio->send_bytes(&rs, bad_b, 4U) == (int32_t)ODX_ERR_BAD_LENGTH);
    encode_msg(ODX_MSG_CMD_EXEC, 1U, 2U, 1U, 64U, frm, sizeof(frm), &flen);
    uint8_t burst[96];
    memcpy(burst, frm, flen);
    memcpy(burst + flen, bad_b, 4U);
    TEST_ASSERT(rs_pio->send_bytes(&rs, burst, (uint16_t)(flen + 4U)) == (int32_t)flen);
    TEST_ASSERT(rs_pio->send_bytes(&rs, burst, flen) >= 0);
    /* Pure echo-only feed_rx */
    TEST_ASSERT(odx_rs485_feed_rx(&rs, rc.last_tx, rc.last_len) == ODX_OK);
    TEST_ASSERT(odx_rs485_on_uart_tc(&rs, rc.tick) == ODX_OK);

    /* Master wait-slave receiving SCHEMA_RESP, CMD_PREPARE_ACK, own node_id, broadcast, stall
     * timeout */
    encode_msg(ODX_MSG_SCHEMA_RESP, 2U, 1U, 2U, 64U, frm, sizeof(frm), &flen);
    rs.state = ODX_RS485_STATE_MASTER_WAIT_SLAVE;
    rs.state_ts_ms = rc.tick;
    rs.master_got_reply = false;
    TEST_ASSERT(odx_rs485_feed_rx(&rs, frm, flen) == ODX_OK);
    encode_msg(ODX_MSG_CMD_PREPARE_ACK, 2U, 1U, 3U, 64U, frm, sizeof(frm), &flen);
    rs.state = ODX_RS485_STATE_MASTER_WAIT_SLAVE;
    rs.master_got_reply = false;
    TEST_ASSERT(odx_rs485_feed_rx(&rs, frm, flen) == ODX_OK);
    encode_msg(ODX_MSG_CMD_EXEC, 1U, 2U, 4U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_rs485_feed_rx(&rs, frm, flen) == ODX_OK); /* own node_id ignored */
    encode_msg(ODX_MSG_TELEMETRY_BATCH, 2U, ODX_NODE_ID_BROADCAST, 5U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_rs485_feed_rx(&rs, frm, flen) == ODX_OK);
    /* Stall timeout + echo_drain_pending timeout */
    rs.echo_drain_pending = true;
    rs.echo_wait_ts_ms = 10U;
    const uint8_t partial_ox[2] = {0x4FU, 0x01U};
    TEST_ASSERT(odx_rs485_feed_rx(&rs, partial_ox, 2U) == ODX_OK);
    rc.tick = 1000U;
    TEST_ASSERT(odx_rs485_poll(&rs, 1000U) == ODX_OK);

    /* Slave burst TX (>1 queued frame, foreign rx skipped, grant while TX_WAIT_TC) */
    cfg.mode = ODX_RS485_MODE_RS485_SLAVE;
    cfg.local_node_id = 5U;
    cfg.max_piggyback_frames = 1U;
    cfg.max_grant_bytes = 64U;
    cfg.turnaround_delay_ms = 0U;
    TEST_ASSERT(odx_rs485_init(&rs, &cfg) == ODX_OK);
    encode_msg(ODX_MSG_TELEMETRY_BATCH, 5U, 1U, 6U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_rs485_enqueue_frame(&rs, frm, flen, ODX_RS485_PRIO_AUTO) == ODX_OK);
    TEST_ASSERT(odx_rs485_enqueue_frame(&rs, frm, flen, ODX_RS485_PRIO_AUTO) == ODX_OK);
    TEST_ASSERT(odx_rs485_enqueue_frame(&rs, frm, flen, ODX_RS485_PRIO_AUTO) == ODX_OK);
    encode_msg(ODX_MSG_CMD_EXEC, 9U, 7U, 7U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_rs485_feed_rx(&rs, frm, flen) == ODX_OK); /* foreign dst=7 */
    encode_msg(ODX_MSG_CMD_EXEC, 1U, 5U, 8U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_rs485_feed_rx(&rs, frm, flen) == ODX_OK); /* grant triggers 2-frame burst leaving 3rd */
    /* RS485 init invalid clauses + poll idle/TX_WAIT_TC + DMA ingest guards & echo-only defer + bad
     * decode */
    odx_rs485_cfg_t bcfg = cfg;
    bcfg.raw_stream_mode = true;
    TEST_ASSERT(odx_rs485_init(&rs, &bcfg) == ODX_ERR_INVALID_ARG);
    bcfg = cfg;
    bcfg.tx_queue_buf = NULL;
    TEST_ASSERT(odx_rs485_init(&rs, &bcfg) == ODX_ERR_INVALID_ARG);
    bcfg = cfg;
    bcfg.rx_raw_cap = 8U;
    TEST_ASSERT(odx_rs485_init(&rs, &bcfg) == ODX_ERR_INVALID_ARG);
    bcfg = cfg;
    bcfg.tap_line_buf = NULL;
    TEST_ASSERT(odx_rs485_init(&rs, &bcfg) == ODX_ERR_INVALID_ARG);

    cfg.mode = ODX_RS485_MODE_RS485_SLAVE;
    cfg.max_frame_size = 64U;
    cfg.echo_suppress = true;
    TEST_ASSERT(odx_rs485_init(&rs, &cfg) == ODX_OK);
    TEST_ASSERT(odx_rs485_poll(&rs, 10U) == ODX_OK);
    rs.grant_pending = true;
    rs.state = ODX_RS485_STATE_TX_WAIT_TC;
    TEST_ASSERT(odx_rs485_poll(&rs, 11U) == ODX_OK);
    rs.state = ODX_RS485_STATE_RX_LISTEN;
    rs.grant_pending = false;
    TEST_ASSERT(odx_rs485_ingest_dma_ring(NULL, rr, 16U, 0U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_rs485_ingest_dma_ring(&rs, rr, 16U, 0U) == ODX_OK);
    TEST_ASSERT(odx_rs485_tap_flush(NULL) == ODX_ERR_INVALID_ARG);
    /* Corrupt OX header bytes via upper_pipe_io->send_bytes */
    uint8_t ox_bad[28] = {0x4FU, 0x58U, 99U, 0U};
    TEST_ASSERT(rs_pio->send_bytes(&rs, ox_bad, sizeof(ox_bad)) < 0);
    /* Master own-node & broadcast skip in MASTER_WAIT_SLAVE */
    cfg.mode = ODX_RS485_MODE_RS485_MASTER;
    cfg.local_node_id = 1U;
    TEST_ASSERT(odx_rs485_init(&rs, &cfg) == ODX_OK);
    rs.state = ODX_RS485_STATE_MASTER_WAIT_SLAVE;
    encode_msg(ODX_MSG_CMD_EXEC, 1U, 2U, 10U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_rs485_feed_rx(&rs, frm, flen) == ODX_OK);
    encode_msg(ODX_MSG_TELEMETRY_BATCH, 2U, ODX_NODE_ID_BROADCAST, 11U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_rs485_feed_rx(&rs, frm, flen) == ODX_OK);
    /* Null/uninit guards + unaddressed TX + master wait with OOO/short rx_buf */
    TEST_ASSERT(odx_rs485_poll(NULL, 0U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_rs485_enqueue_frame(&rs, frm, flen, ODX_RS485_PRIO_CONTROL) == ODX_OK);
    encode_msg(ODX_MSG_CMD_EXEC, 2U, 0U, 12U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_rs485_enqueue_frame(&rs, frm, flen, ODX_RS485_PRIO_CONTROL) == ODX_OK);
    TEST_ASSERT(odx_rs485_ingest_dma_ring(&rs, rr, 16U, 0U) == ODX_OK);
    /* Broadcast src=0xFFFF frame triggers own/special src checks */
    encode_msg(ODX_MSG_TELEMETRY_BATCH, ODX_NODE_ID_BROADCAST, 2U, 13U, 64U, frm, sizeof(frm), &flen);
    TEST_ASSERT(odx_rs485_feed_rx(&rs, frm, flen) == ODX_OK);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_rs485_matrix);
    RUN_TEST(test_router_matrix);
    return UNITY_END();
}
