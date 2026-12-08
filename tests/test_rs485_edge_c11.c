/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"

#include <string.h>

#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_rs485.h"

void setUp(void) {}
void tearDown(void) {}

typedef struct {
    bool de;
    bool reenter_rx;
    int32_t reenter_rc;
    void *port_ptr;
    uint32_t now_ms;
    uint8_t tx_buf[1024];
    size_t tx_len;
    uint32_t rx_frames;
    uint32_t raw_rx_bytes;
    uint32_t text_lines;
    int tx_fail_after;
    int tx_calls;
} r485_e2_ctx_t;

static void e2_de(void *c, bool en) { ((r485_e2_ctx_t *)c)->de = en; }
static odx_status_t e2_tx(void *c, const uint8_t *d, uint16_t len) {
    r485_e2_ctx_t *x = (r485_e2_ctx_t *)c;
    x->tx_calls++;
    if ((x->tx_fail_after > 0) && (x->tx_calls >= x->tx_fail_after)) { return ODX_ERR_IO; }
    if (x->tx_len + len <= sizeof(x->tx_buf)) {
        memcpy(x->tx_buf + x->tx_len, d, len);
        x->tx_len += len;
    }
    return ODX_OK;
}
static uint32_t e2_tick(void *c) { return ((r485_e2_ctx_t *)c)->now_ms; }
static void e2_frame(void *c, const uint8_t *f, uint16_t len, const odx_hdr_t *h, uint16_t dst) {
    (void)f;
    (void)len;
    (void)h;
    (void)dst;
    r485_e2_ctx_t *x = (r485_e2_ctx_t *)c;
    x->rx_frames++;
    if (x->reenter_rx && (x->port_ptr != NULL)) {
        uint8_t big[200];
        memset(big, 0x55, sizeof(big));
        x->reenter_rx = false;
        x->reenter_rc = odx_rs485_feed_rx((odx_rs485_t *)x->port_ptr, big, sizeof(big));
    }
}
static void e2_raw(void *c, const uint8_t *d, size_t len) {
    (void)d;
    ((r485_e2_ctx_t *)c)->raw_rx_bytes += (uint32_t)len;
}
static void e2_text(void *c, const char *line, size_t len) {
    (void)line;
    (void)len;
    ((r485_e2_ctx_t *)c)->text_lines++;
}

static uint16_t mk_u_frame(odx_msg_type_t tp, uint16_t src, uint16_t dst, uint32_t seq, const uint8_t *pld,
                           uint16_t plen, uint8_t *out, uint16_t cap) {
    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = ODX_PROTO_VERSION;
    h.msg_type = tp;
    h.flags = odx_flags_with_crc_profile(ODX_FLAG_NONE, ODX_CRC32C);
    h.node_id = src;
    h.boot_id = 0x55U;
    h.seq_or_req_id = seq;
    h.payload_len = plen;
    uint16_t out_len = 0U;
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_encode_addressed(ODX_CHANNEL_UNIFIED, cap, &h, dst, pld, out, cap, &out_len, NULL));
    return out_len;
}

void test_rs485_init_guards_raw_stream_and_master_timeouts(void) {
    odx_rs485_t p;
    odx_rs485_cfg_t cfg;
    r485_e2_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    const odx_rs485_hw_t hw_node = {NULL, e2_tx, NULL, NULL};
    const odx_rs485_hw_t hw_ok = {e2_de, e2_tx, e2_tick, NULL};
    uint8_t txq[256], rxraw[128];
    char tap[64];

    odx_rs485_cfg_init(&cfg);
    cfg.hw = &hw_node;
    cfg.hw_ctx = &ctx;
    cfg.tx_queue_buf = txq;
    cfg.tx_queue_cap = sizeof(txq);
    cfg.rx_raw_buf = rxraw;
    cfg.rx_raw_cap = sizeof(rxraw);
    cfg.max_frame_size = 128U;
    cfg.mode = (odx_rs485_mode_t)99;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_init(&p, &cfg));
    cfg.mode = ODX_RS485_MODE_RS485_MASTER;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_init(&p, &cfg));
    cfg.hw = &hw_ok;
    cfg.raw_stream_mode = true;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_init(&p, &cfg));
    cfg.mode = ODX_RS485_MODE_RS422_FULL_DUPLEX;
    cfg.tx_queue_cap = 16U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_init(&p, &cfg));
    cfg.tx_queue_cap = sizeof(txq);
    cfg.on_text_line = e2_text;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_init(&p, &cfg));

    /* RS-422 raw stream mode + NULL-clock fallback + buffer overflow */
    cfg.on_text_line = NULL;
    cfg.on_raw_rx = e2_raw;
    cfg.app_ctx = &ctx;
    cfg.hw = &hw_node;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    const odx_pipe_io_t *upipe = odx_rs485_upper_pipe_io();
    uint8_t rbytes[200];
    memset(rbytes, 0x3C, sizeof(rbytes));
    TEST_ASSERT_EQUAL_INT32(200, upipe->send_bytes(&p, rbytes, sizeof(rbytes)));
    (void)upipe->send_bytes(&p, rbytes, 48U);
    TEST_ASSERT_EQUAL_INT32(0, upipe->send_bytes(&p, rbytes, 16U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, rbytes, 32U));
    TEST_ASSERT_EQUAL_UINT32(32U, ctx.raw_rx_bytes);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, 50U));
    TEST_ASSERT_EQUAL_UINT32(50U, upipe->get_tick_ms(&p));

    /* Master + echo suppression + slave ACK/NACK/SCHEMA_RESP + timeout + guard */
    odx_rs485_cfg_init(&cfg);
    cfg.mode = ODX_RS485_MODE_RS485_MASTER;
    cfg.local_node_id = 1U;
    cfg.hw = &hw_ok;
    cfg.hw_ctx = &ctx;
    cfg.tx_queue_buf = txq;
    cfg.tx_queue_cap = sizeof(txq);
    cfg.rx_raw_buf = rxraw;
    cfg.rx_raw_cap = sizeof(rxraw);
    cfg.tap_line_buf = tap;
    cfg.tap_line_cap = sizeof(tap);
    cfg.max_frame_size = 128U;
    cfg.echo_suppress = true;
    cfg.on_frame = e2_frame;
    cfg.on_text_line = e2_text;
    cfg.app_ctx = &ctx;
    cfg.slave_response_timeout_ms = 10U;
    cfg.inter_frame_guard_ms = 5U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));

    uint8_t mf[128], huge[200];
    memset(huge, 0x41, sizeof(huge));
    huge[198] = '\r';
    huge[199] = '\n';
    uint16_t lm = mk_u_frame(ODX_MSG_CMD_EXEC, 1U, 2U, 1U, (const uint8_t *)"ab", 2U, mf, sizeof(mf));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED,
                            odx_rs485_enqueue_frame(&p, huge, sizeof(huge), ODX_RS485_PRIO_CONTROL));
    ctx.port_ptr = &p;
    ctx.reenter_rx = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, huge, sizeof(huge)));
    /* Flood telemetry queue to hit tx_queue_drops_telem */
    uint8_t tf[128];
    uint16_t lt = mk_u_frame(ODX_MSG_TELEMETRY_BATCH, 1U, 0U, 2U, (const uint8_t *)"t", 1U, tf, sizeof(tf));
    ctx.tx_len = 0U;
    for (int i = 0; i < 8; ++i) {
        (void)odx_rs485_enqueue_frame(&p, tf, lt, ODX_RS485_PRIO_TELEMETRY);
    }
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_enqueue_frame(&p, mf, lm, ODX_RS485_PRIO_CONTROL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, ctx.now_ms));
    /* Feed exact echoed bytes followed by slave ACK + NACK + bad CRC frame */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_on_uart_tc(&p, ctx.now_ms));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, ctx.tx_buf, ctx.tx_len));
    TEST_ASSERT_TRUE(p.stats.echo_bytes_suppressed > 0U);

    uint8_t ackf[128], nackf[128], badf[128];
    uint16_t la = mk_u_frame(ODX_MSG_ACK, 2U, 1U, 3U, NULL, 0U, ackf, sizeof(ackf));
    uint16_t ln = mk_u_frame(ODX_MSG_NACK, 2U, 1U, 4U, NULL, 0U, nackf, sizeof(nackf));
    memcpy(badf, ackf, la);
    badf[la - 1U] ^= 0xFFU;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, ackf, la));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, ctx.reenter_rc);
    ctx.now_ms += 10U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, ctx.now_ms));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, badf, la));
    TEST_ASSERT_TRUE(p.stats.crc_errors >= 1U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, nackf, ln));

    /* Wait for slave timeout when no reply arrives */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_enqueue_frame(&p, mf, lm, ODX_RS485_PRIO_CONTROL));
    ctx.tx_len = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, ctx.now_ms));
    ctx.now_ms += 20U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_on_uart_tc(&p, ctx.now_ms));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, mf, lm)); /* consume echo */
    ctx.now_ms += 50U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, ctx.now_ms));
    TEST_ASSERT_TRUE(p.stats.slave_timeouts >= 1U);

    /* Wrap rx_off > 64 and wrap a full 104B frame across 128 B rx_raw_buf -> linearize case 1! */
    uint8_t p80[74];
    memset(p80, 0x41, sizeof(p80));
    uint8_t f80[128], wrap_mix[200];
    uint16_t l80 = mk_u_frame(ODX_MSG_SCHEMA_RESP, 2U, 1U, 7U, p80, sizeof(p80), f80, sizeof(f80));
    memcpy(wrap_mix, ackf, la);
    memcpy(wrap_mix + la, ackf, la);
    memcpy(wrap_mix + la + la, f80, 20U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, wrap_mix, (size_t)(2U * la) + 20U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, f80 + 20U, (size_t)(l80 - 20U)));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_feed_rx(NULL, ackf, la));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_poll(NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_ingest_dma_ring(NULL, ackf, la, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_ingest_dma_ring(&p, NULL, la, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_ingest_dma_ring(&p, ackf, 0U, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_feed_rx(&p, NULL, 4U));
}

static void e2_txt(void *c, const char *s, size_t n) {
    (void)s;
    (void)n;
    ((r485_e2_ctx_t *)c)->text_lines++;
}

static void test_rs485_tap_raw_uninit_and_own_src_edges(void) {
    r485_e2_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    odx_rs485_hw_t hw = {e2_de, e2_tx, e2_tick, NULL};
    uint8_t txq[160], rxr[256];
    char tbuf[32];
    odx_rs485_t p;
    memset(&p, 0, sizeof(p));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_poll(&p, 1U));

    odx_rs485_cfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.mode = ODX_RS485_MODE_RS422_FULL_DUPLEX;
    cfg.local_node_id = 1U;
    cfg.max_frame_size = 64U;
    cfg.hw = &hw;
    cfg.hw_ctx = &ctx;
    cfg.on_text_line = e2_txt;
    cfg.app_ctx = &ctx;
    cfg.tx_queue_buf = txq;
    cfg.tx_queue_cap = sizeof(txq);
    cfg.rx_raw_buf = rxr;
    cfg.rx_raw_cap = sizeof(rxr);
    cfg.tap_line_buf = tbuf;
    cfg.tap_line_cap = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_init(&p, &cfg));

    cfg.tap_line_cap = sizeof(tbuf);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    /* Exercise \t (not stripped), \x01 (stripped), ESC ] ... ESC \ (states 4/5) */
    static const uint8_t tap_seq[] = {'a',   '\t', 0x01U, 0x1BU, ']', '0',   ';', 't',
                                      0x1BU, '\\', 0x1BU, ']',   'x', 0x07U, '\n'};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, tap_seq, sizeof(tap_seq)));
    TEST_ASSERT_TRUE(ctx.text_lines >= 1U);

    /* Master receiving partial RX while waiting slave reply + raw_stream_mode enqueue */
    cfg.mode = ODX_RS485_MODE_RS485_MASTER;
    cfg.on_text_line = NULL;
    cfg.slave_response_timeout_ms = 20U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    uint8_t mf[64];
    uint16_t lm = mk_u_frame(ODX_MSG_CMD_EXEC, 1U, 2U, 1U, NULL, 0U, mf, sizeof(mf));
    p.state = ODX_RS485_STATE_MASTER_WAIT_SLAVE;
    p.master_got_reply = true;
    p.rx_reply_ms = 0U;
    static const uint8_t partial_ox[2] = {0x4FU, 0x58U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, partial_ox, 2U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, 5U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, 30U));
    (void)lm;

    cfg.mode = ODX_RS485_MODE_RS422_FULL_DUPLEX;
    cfg.raw_stream_mode = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    static const uint8_t raw32[32] = {1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};
    (void)odx_rs485_enqueue_frame(&p, raw32, 32U, ODX_RS485_PRIO_AUTO);
}

static void test_rs485_queue_slave_grant_upper_and_rx_matrix(void) {
    r485_e2_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    odx_rs485_hw_t hw = {e2_de, e2_tx, e2_tick, NULL};
    uint8_t txq[160], rxr[256];
    odx_rs485_t p;
    odx_rs485_cfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.mode = ODX_RS485_MODE_RS485_MASTER;
    cfg.local_node_id = 1U;
    cfg.max_frame_size = 128U;
    cfg.hw = &hw;
    cfg.hw_ctx = &ctx;
    cfg.tx_queue_buf = txq;
    cfg.tx_queue_cap = sizeof(txq);
    cfg.rx_raw_buf = rxr;
    cfg.rx_raw_cap = sizeof(rxr);
    cfg.turnaround_delay_ms = 5U;
    cfg.max_piggyback_frames = 1U;
    cfg.max_grant_bytes = 90U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));

    /* Evict single large low-prio record so after == tx_queue_used; test upper pipe error paths */
    uint8_t upay[80] = {0}, uf[128], af0[128], afb[128], dbl[256];
    uint16_t lu = mk_u_frame(ODX_MSG_TELEMETRY_BATCH, 1U, 0U, 0U, upay, 80U, uf, sizeof(uf));
    uint16_t la0 = mk_u_frame(ODX_MSG_CMD_EXEC, 1U, 0U, 1U, upay, 1U, af0, sizeof(af0));
    uint16_t lab = mk_u_frame(ODX_MSG_CMD_EXEC, 1U, ODX_NODE_ID_BROADCAST, 1U, upay, 1U, afb, sizeof(afb));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_enqueue_frame(&p, uf, lu, ODX_RS485_PRIO_TELEMETRY));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_enqueue_frame(&p, afb, lab, ODX_RS485_PRIO_CONTROL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, 1U));
    p.tx_dma_active = false;
    p.echo_cursor = p.tx_front_len;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_on_uart_tc(&p, 2U));
    const odx_pipe_io_t *up = odx_rs485_upper_pipe_io();
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, up->send_bytes(NULL, af0, la0));
    TEST_ASSERT_EQUAL_INT32(0, up->send_bytes(&p, af0, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, up->send_bytes(&p, af0, 4U));
    uint8_t bad_hdr[ODX_HDR_SIZE];
    memset(bad_hdr, 0x11, sizeof(bad_hdr));
    TEST_ASSERT_NOT_EQUAL_INT32(ODX_OK, up->send_bytes(&p, bad_hdr, sizeof(bad_hdr)));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, up->send_bytes(&p, af0, (uint16_t)(la0 - 1U)));
    memcpy(dbl, af0, la0);
    memset(dbl + la0, 0x11, ODX_HDR_SIZE);
    TEST_ASSERT_EQUAL_INT32((int32_t)la0, up->send_bytes(&p, dbl, (uint16_t)(la0 + ODX_HDR_SIZE)));
    memcpy(dbl + la0, af0, (size_t)(la0 - 1U));
    TEST_ASSERT_EQUAL_INT32((int32_t)la0, up->send_bytes(&p, dbl, (uint16_t)(la0 + la0 - 1U)));
    odx_hdr_t h_big;
    memset(&h_big, 0, sizeof(h_big));
    h_big.magic = ODX_FRAME_MAGIC;
    h_big.proto_ver = ODX_PROTO_VERSION;
    h_big.msg_type = ODX_MSG_CMD_EXEC;
    h_big.payload_len = 200U;
    memcpy(dbl, af0, la0);
    odx_le_write_u16(&dbl[la0 + 0U], ODX_FRAME_MAGIC);
    dbl[la0 + 2U] = ODX_PROTO_VERSION;
    dbl[la0 + 3U] = ODX_MSG_CMD_EXEC;
    odx_le_write_u16(&dbl[la0 + 20U], 0U);
    odx_le_write_u16(&dbl[la0 + 22U], 200U);
    TEST_ASSERT_EQUAL_INT32((int32_t)la0, up->send_bytes(&p, dbl, (uint16_t)(la0 + 240U)));
    TEST_ASSERT_EQUAL_UINT32(0U, up->get_tick_ms(NULL));

    /* RX in MASTER_WAIT_SLAVE: own frame, broadcast telemetry, echo drain >= 5ms, partial non-0x4F
     * timeout, DMA pos==0 */
    p.state = ODX_RS485_STATE_MASTER_WAIT_SLAVE;
    p.master_got_reply = false;
    uint16_t own_l = mk_u_frame(ODX_MSG_ACK, 1U, 1U, 1U, NULL, 0U, dbl, sizeof(dbl));
    uint16_t bct_l = mk_u_frame(ODX_MSG_TELEMETRY_BATCH, 2U, ODX_NODE_ID_BROADCAST, 1U, NULL, 0U, af0, sizeof(af0));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, dbl, own_l));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, af0, bct_l));
    p.rx_parsing = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, af0, 2U));
    p.rx_parsing = false;
    p.echo_drain_pending = true;
    p.echo_wait_ts_ms = 0U;
    ctx.now_ms = 10U;
    uint8_t dma_ring[32];
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_ingest_dma_ring(&p, dma_ring, sizeof(dma_ring), 0U));
    uint8_t n4f[2] = {0x4FU, 0x00U};
    p.rx_count = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, n4f, 1U));
    p.cfg.rx_raw_buf[p.rx_off] = 0x11U;
    p.rx_has_byte_ms = true;
    p.rx_last_byte_ms = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, 50U));

    /* Slave grant: empty queue + turnaround delay + packed > 1+max_pb + bad queue rec + non-master
     * dst */
    cfg.mode = ODX_RS485_MODE_RS485_SLAVE;
    cfg.local_node_id = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    uint16_t g_l = mk_u_frame(ODX_MSG_CMD_EXEC, 1U, 2U, 1U, NULL, 0U, dbl, sizeof(dbl));
    ctx.now_ms = 100U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, dbl, g_l));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, 102U)); /* turnaround wait */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, 110U)); /* empty queue grant */
    uint8_t u2[64];
    uint16_t lu2 = mk_u_frame(ODX_MSG_TELEMETRY_BATCH, 2U, 0U, 0U, NULL, 0U, u2, sizeof(u2));
    uint8_t o3[64];
    uint16_t lo3 = mk_u_frame(ODX_MSG_CMD_EXEC, 2U, 3U, 0U, NULL, 0U, o3, sizeof(o3));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_enqueue_frame(&p, o3, lo3, ODX_RS485_PRIO_TELEMETRY));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_enqueue_frame(&p, u2, lu2, ODX_RS485_PRIO_TELEMETRY));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_enqueue_frame(&p, u2, lu2, ODX_RS485_PRIO_TELEMETRY));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_enqueue_frame(&p, u2, lu2, ODX_RS485_PRIO_TELEMETRY));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, dbl, g_l));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, 130U));
    (void)lu;

    /* Cover raw_stream TX poll, master unaddressed TX, slave max_grant_bytes limit, echo <5ms poll,
     * and tap CSI/OSC edges */
    cfg.mode = ODX_RS485_MODE_RS422_FULL_DUPLEX;
    cfg.raw_stream_mode = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    la0 = mk_u_frame(ODX_MSG_CMD_EXEC, 1U, 0U, 1U, upay, 1U, af0, sizeof(af0));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_enqueue_frame(&p, u2, lu2, ODX_RS485_PRIO_TELEMETRY));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_enqueue_frame(&p, af0, la0, ODX_RS485_PRIO_CONTROL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, 1U));
    p.tx_dma_active = false;
    p.echo_cursor = p.tx_front_len;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, 2U));
    cfg.raw_stream_mode = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    TEST_ASSERT_EQUAL_INT32(32, up->send_bytes(&p, u2, 32U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, 3U));
    /* raw_stream TX IO error at off == 0U and partial TX_BUSY return at off > 0U */
    uint8_t raw200[200] = {0};
    cfg.max_frame_size = 64U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    ctx.tx_calls = 0;
    ctx.tx_fail_after = 1;
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_IO, up->send_bytes(&p, raw200, 80U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    ctx.tx_calls = 0;
    ctx.tx_fail_after = 0;
    TEST_ASSERT_EQUAL_INT32(128, up->send_bytes(&p, raw200, sizeof(raw200)));
    cfg.max_frame_size = 128U;
    cfg.raw_stream_mode = false;
    cfg.mode = ODX_RS485_MODE_RS485_SLAVE;
    cfg.local_node_id = 2U;
    cfg.max_piggyback_frames = 4U;
    cfg.max_grant_bytes = 40U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_enqueue_frame(&p, u2, lu2, ODX_RS485_PRIO_TELEMETRY));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_enqueue_frame(&p, u2, lu2, ODX_RS485_PRIO_TELEMETRY));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, dbl, g_l));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, 140U));
    cfg.mode = ODX_RS485_MODE_RS422_FULL_DUPLEX;
    cfg.on_text_line = e2_txt;
    cfg.app_ctx = &ctx;
    char tbuf[32];
    cfg.tap_line_buf = tbuf;
    cfg.tap_line_cap = sizeof(tbuf);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    p.echo_drain_pending = true;
    p.echo_wait_ts_ms = 140U;
    p.tx_dma_active = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, 142U));
    static const uint8_t tap_edge[] = {0x1BU, '[',  0x01U, 0x1BU, '[',   '\t', 0x1BU, ']',
                                       'a',   '\n', 0x1BU, ']',   0x1BU, 'X',  'b',   '\n'};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, tap_edge, sizeof(tap_edge)));

    /* RS422 AQ packetizer validation branches (CRC8, magic, rem < 12, epoch=0, MTU, truncated) */
    cfg.raw_stream_mode = false;
    cfg.on_text_line = NULL;
    cfg.tap_line_buf = NULL;
    cfg.tap_line_cap = 0U;
    cfg.max_frame_size = 64U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    uint8_t aq[80];
    memset(aq, 0, sizeof(aq));
    aq[0] = 0x41U;
    aq[1] = 0x51U;
    aq[2] = (uint8_t)(ODX_CRC32C << 2U); /* DATA pkt_type=0 */
    odx_le_write_u16(&aq[6], 1U);
    odx_le_write_u16(&aq[8], 4U);
    aq[11] = odx_crc8_fast(aq, 11U);
    /* Build 2nd bad pkt starting right after 20-byte AQ pkt (12 + 4 + 4 = 20) */
    memcpy(aq + 20U, aq, 20U);
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_BAD_LENGTH, up->send_bytes(&p, aq, 8U));
    aq[11] ^= 1U;
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_BAD_CRC, up->send_bytes(&p, aq, 20U));
    aq[11] = odx_crc8_fast(aq, 11U);
    aq[2] |= 0x40U;
    aq[11] = odx_crc8_fast(aq, 11U);
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_BAD_LENGTH, up->send_bytes(&p, aq, 20U));
    aq[2] = (uint8_t)(ODX_CRC32C << 2U);
    odx_le_write_u16(&aq[8], 60U);
    aq[11] = odx_crc8_fast(aq, 11U);
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_MTU_EXCEEDED, up->send_bytes(&p, aq, 20U));
    odx_le_write_u16(&aq[8], 8U);
    aq[11] = odx_crc8_fast(aq, 11U);
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_BAD_LENGTH, up->send_bytes(&p, aq, 16U));
    odx_le_write_u16(&aq[8], 4U);
    aq[11] = odx_crc8_fast(aq, 11U);
    aq[20U] = 0U; /* bad magic at off=20 after 1st valid AQ pkt */
    TEST_ASSERT_EQUAL_INT32(20, up->send_bytes(&p, aq, 40U));
    memcpy(aq + 20U, aq, 20U);
    ctx.tx_calls = 0;
    ctx.tx_fail_after = 1; /* force TX_BUSY / IO error on enqueue_raw */
    aq[2] = (uint8_t)(ODX_CRC32C << 2U);
    TEST_ASSERT_EQUAL_INT32(0, up->send_bytes(&p, aq, 0U));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_rs485_init_guards_raw_stream_and_master_timeouts);
    RUN_TEST(test_rs485_tap_raw_uninit_and_own_src_edges);
    RUN_TEST(test_rs485_queue_slave_grant_upper_and_rx_matrix);
    return UNITY_END();
}
