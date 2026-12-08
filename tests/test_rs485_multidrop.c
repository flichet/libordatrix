/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_rs485.h"
#include "unity.h"

#include <string.h>

void setUp(void) {}
void tearDown(void) {}

typedef struct {
    bool de_high;
    bool dma_active;
    uint32_t now_ms;
    uint8_t wire_tx[1024];
    uint16_t wire_tx_len;
    uint32_t tx_kicks;
    uint32_t de_high_cnt;
    uint32_t de_low_cnt;
    uint32_t de_drops_before_tc;
    odx_hdr_t rx_hdrs[16];
    uint16_t rx_dsts[16];
    uint16_t rx_lens[16];
    uint8_t rx_frames[16][256];
    size_t rx_cnt;
    char tap_lines[16][128];
    size_t tap_cnt;
} rs485_mock_t;

static void mock_set_de(void *ctx, bool de_high) {
    rs485_mock_t *m = (rs485_mock_t *)ctx;
    if (!de_high && m->de_high && m->dma_active) { m->de_drops_before_tc++; }
    if (de_high && !m->de_high) {
        m->de_high_cnt++;
    } else if (!de_high && m->de_high) {
        m->de_low_cnt++;
    }
    m->de_high = de_high;
}

static odx_status_t mock_dma_tx_start(void *ctx, const uint8_t *data, uint16_t len) {
    rs485_mock_t *m = (rs485_mock_t *)ctx;
    if (m->dma_active || (len == 0U) || (len > sizeof(m->wire_tx))) { return ODX_ERR_TX_BUSY; }
    memcpy(m->wire_tx, data, len);
    m->wire_tx_len = len;
    m->dma_active = true;
    m->tx_kicks++;
    return ODX_OK;
}

static uint32_t mock_now_ms(void *ctx) { return ((const rs485_mock_t *)ctx)->now_ms; }

static void mock_on_frame(void *ctx, const uint8_t *frame, uint16_t len, const odx_hdr_t *hdr, uint16_t dst_node_id) {
    rs485_mock_t *m = (rs485_mock_t *)ctx;
    if (m->rx_cnt < 16U) {
        m->rx_hdrs[m->rx_cnt] = *hdr;
        m->rx_dsts[m->rx_cnt] = dst_node_id;
        m->rx_lens[m->rx_cnt] = len;
        if (len <= 256U) { memcpy(m->rx_frames[m->rx_cnt], frame, len); }
        m->rx_cnt++;
    }
}

static void mock_on_text(void *ctx, const char *line, size_t len) {
    rs485_mock_t *m = (rs485_mock_t *)ctx;
    if (m->tap_cnt < 16U) {
        size_t n = (len < 127U) ? len : 127U;
        memcpy(m->tap_lines[m->tap_cnt], line, n);
        m->tap_lines[m->tap_cnt][n] = '\0';
        m->tap_cnt++;
    }
}

static uint16_t make_frame(uint8_t msg_type, uint16_t src, uint16_t dst, uint32_t seq, const uint8_t *pay,
                           uint16_t pay_len, uint16_t extra_flags, uint8_t *out, uint16_t out_cap) {
    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = 1U;
    h.msg_type = msg_type;
    h.node_id = src;
    h.boot_id = 0x55U;
    h.seq_or_req_id = seq;
    h.payload_len = pay_len;
    h.flags = extra_flags;
    uint16_t out_len = 0U;
    odx_status_t st = odx_frame_encode_addressed(ODX_CHANNEL_UNIFIED, 512U, &h, dst, pay, out, out_cap, &out_len, NULL);
    TEST_ASSERT_EQUAL_INT(ODX_OK, st);
    return out_len;
}

static void init_mock_port(odx_rs485_t *port, rs485_mock_t *m, const odx_rs485_hw_t *hw, odx_rs485_mode_t mode,
                           uint16_t node_id, uint8_t *txq, size_t txq_cap, uint8_t *rxraw, size_t rx_cap, char *tap_buf,
                           size_t tap_cap, bool echo_suppress) {
    memset(m, 0, sizeof(*m));
    m->now_ms = 100U;
    odx_rs485_cfg_t cfg;
    odx_rs485_cfg_init(&cfg);
    cfg.mode = mode;
    cfg.local_node_id = node_id;
    cfg.hw = hw;
    cfg.hw_ctx = m;
    cfg.on_frame = mock_on_frame;
    cfg.on_text_line = (tap_buf != NULL) ? mock_on_text : NULL;
    cfg.app_ctx = m;
    cfg.tx_queue_buf = txq;
    cfg.tx_queue_cap = txq_cap;
    cfg.rx_raw_buf = rxraw;
    cfg.rx_raw_cap = rx_cap;
    cfg.tap_line_buf = tap_buf;
    cfg.tap_line_cap = tap_cap;
    cfg.echo_suppress = echo_suppress;
    cfg.tx_tc_timeout_ms = 50U;
    cfg.slave_response_timeout_ms = 10U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_init(port, &cfg));
}

static void test_de_tc_lifetime_and_tc_watchdog_failsafe(void) {
    odx_rs485_hw_t hw = {mock_set_de, mock_dma_tx_start, mock_now_ms, NULL};
    rs485_mock_t m;
    odx_rs485_t port;
    uint8_t txq[1024], rxraw[1024];
    init_mock_port(&port, &m, &hw, ODX_RS485_MODE_RS485_MASTER, 10U, txq, sizeof(txq), rxraw, sizeof(rxraw), NULL, 0U,
                   false);

    uint8_t f1[128], f2[128];
    const uint8_t p1[3] = {1U, 2U, 3U};
    uint16_t l1 = make_frame(ODX_MSG_HEARTBEAT, 10U, 0U, 1U, p1, 3U, 0U, f1, sizeof(f1));
    uint16_t l2 = make_frame(ODX_MSG_HEARTBEAT, 10U, 0U, 2U, p1, 3U, 0U, f2, sizeof(f2));

    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_enqueue_frame(&port, f1, l1, ODX_RS485_PRIO_AUTO));
    TEST_ASSERT_TRUE(m.de_high);
    TEST_ASSERT_TRUE(m.dma_active);
    TEST_ASSERT_EQUAL_UINT32(0U, m.de_drops_before_tc);
    TEST_ASSERT_EQUAL_INT(ODX_RS485_STATE_TX_WAIT_TC, port.state);

    /* TC fires cleanly -> DE drops to 0. */
    m.dma_active = false;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_on_uart_tc(&port, 102U));
    TEST_ASSERT_FALSE(m.de_high);
    TEST_ASSERT_EQUAL_UINT32(0U, m.de_drops_before_tc);

    /* Next frame stalls (no TC ISR) -> poll watchdog forces DE=0 after 50 ms. */
    m.now_ms = 110U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_enqueue_frame(&port, f2, l2, ODX_RS485_PRIO_AUTO));
    TEST_ASSERT_TRUE(m.de_high);
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_poll(&port, 159U));
    TEST_ASSERT_TRUE(m.de_high);
    m.dma_active = false;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_poll(&port, 160U));
    TEST_ASSERT_FALSE(m.de_high);
    TEST_ASSERT_EQUAL_INT(ODX_RS485_STATE_RX_LISTEN, port.state);
    TEST_ASSERT_EQUAL_UINT32(1U, port.stats.tx_tc_timeouts);
}

static void wire_finish_and_broadcast(odx_rs485_t ports[5], rs485_mock_t mocks[5], size_t sender, uint32_t now_ms) {
    uint8_t burst[1024];
    uint16_t blen = mocks[sender].wire_tx_len;
    memcpy(burst, mocks[sender].wire_tx, blen);
    mocks[sender].dma_active = false;
    for (size_t i = 0U; i < 5U; ++i) {
        mocks[i].now_ms = now_ms;
    }
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_on_uart_tc(&ports[sender], now_ms));
    for (size_t i = 0U; i < 5U; ++i) {
        TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_feed_rx(&ports[i], burst, blen));
    }
}

static void test_multidrop_1_master_4_slaves_piggyback_priority_and_echo(void) {
    odx_rs485_hw_t hw = {mock_set_de, mock_dma_tx_start, mock_now_ms, NULL};
    odx_rs485_t ports[5];
    rs485_mock_t mocks[5];
    uint8_t txq[5][1024], rxraw[5][1024];
    init_mock_port(&ports[0], &mocks[0], &hw, ODX_RS485_MODE_RS485_MASTER, 10U, txq[0], 1024U, rxraw[0], 1024U, NULL,
                   0U, true);
    for (size_t s = 1U; s <= 4U; ++s) {
        init_mock_port(&ports[s], &mocks[s], &hw, ODX_RS485_MODE_RS485_SLAVE, (uint16_t)s, txq[s], 1024U, rxraw[s],
                       1024U, NULL, 0U, true);
    }

    /* Queue unaddressed telemetry on all 4 slaves -> 0 spontaneous TX collisions. */
    uint8_t fbuf[128];
    const uint8_t tpay[8] = {0x11U, 0x22U, 0x33U, 0x44U, 0x55U, 0x66U, 0x77U, 0x88U};
    for (size_t s = 1U; s <= 4U; ++s) {
        for (uint32_t k = 0U; k < 2U; ++k) {
            uint16_t fl =
                make_frame(ODX_MSG_TELEMETRY_BATCH, (uint16_t)s, 0U, k + 1U, tpay, 8U, 0U, fbuf, sizeof(fbuf));
            TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_enqueue_frame(&ports[s], fbuf, fl, ODX_RS485_PRIO_AUTO));
            TEST_ASSERT_EQUAL_UINT32(0U, mocks[s].tx_kicks);
        }
    }

    /* Enqueue a high-priority RPC reply on Slave 1 and verify it preempts queued telemetry. */
    uint16_t rpc_len = make_frame(ODX_MSG_ACK, 1U, 10U, 99U, tpay, 2U, ODX_FLAG_IS_RESPONSE, fbuf, sizeof(fbuf));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_enqueue_frame(&ports[1], fbuf, rpc_len, ODX_RS485_PRIO_CONTROL));

    /* Master polls Slaves 1..4 sequentially. */
    uint32_t clk = 200U;
    for (uint16_t s = 1U; s <= 4U; ++s) {
        clk += 2U;
        uint16_t req_len = make_frame(ODX_MSG_CMD_EXEC, 10U, s, s, tpay, 2U, 0U, fbuf, sizeof(fbuf));
        TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_enqueue_frame(&ports[0], fbuf, req_len, ODX_RS485_PRIO_CONTROL));
        wire_finish_and_broadcast(ports, mocks, 0U, clk);
        TEST_ASSERT_TRUE(mocks[s].dma_active);
        for (size_t o = 1U; o <= 4U; ++o) {
            if (o != s) { TEST_ASSERT_FALSE(mocks[o].dma_active); }
        }
        clk += 1U;
        wire_finish_and_broadcast(ports, mocks, s, clk);
        TEST_ASSERT_EQUAL_INT(ODX_RS485_STATE_RX_LISTEN, ports[0].state);
    }

    /* Master should have received 1 RPC ACK + 8 piggybacked telemetry frames (all addressed to 10).
     */
    TEST_ASSERT_EQUAL_UINT32(9U, mocks[0].rx_cnt);
    TEST_ASSERT_EQUAL_UINT8(ODX_MSG_ACK, mocks[0].rx_hdrs[0].msg_type);
    TEST_ASSERT_EQUAL_UINT16(10U, mocks[0].rx_dsts[0]);
    for (size_t i = 1U; i < mocks[0].rx_cnt; ++i) {
        TEST_ASSERT_EQUAL_UINT8(ODX_MSG_TELEMETRY_BATCH, mocks[0].rx_hdrs[i].msg_type);
        TEST_ASSERT_EQUAL_UINT16(10U, mocks[0].rx_dsts[i]);
    }
    TEST_ASSERT_GREATER_THAN_UINT32(0U, ports[1].stats.piggyback_tx);
    TEST_ASSERT_GREATER_THAN_UINT32(0U, ports[2].stats.frames_foreign_skipped);
    TEST_ASSERT_GREATER_THAN_UINT32(0U, ports[0].stats.echo_bytes_suppressed);

    /* Priority eviction: fill tight queue with telemetry, then insert CONTROL without evicting
     * CONTROL. */
    uint8_t tiny_txq[160];
    odx_rs485_t p_tight;
    rs485_mock_t m_tight;
    memset(&m_tight, 0, sizeof(m_tight));
    m_tight.now_ms = 100U;
    odx_rs485_cfg_t tcfg;
    odx_rs485_cfg_init(&tcfg);
    tcfg.mode = ODX_RS485_MODE_RS485_SLAVE;
    tcfg.local_node_id = 5U;
    tcfg.max_frame_size = 128U;
    tcfg.hw = &hw;
    tcfg.hw_ctx = &m_tight;
    tcfg.on_frame = mock_on_frame;
    tcfg.app_ctx = &m_tight;
    tcfg.tx_queue_buf = tiny_txq;
    tcfg.tx_queue_cap = sizeof(tiny_txq);
    tcfg.rx_raw_buf = rxraw[0];
    tcfg.rx_raw_cap = 1024U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_init(&p_tight, &tcfg));
    uint16_t tl = make_frame(ODX_MSG_TELEMETRY_BATCH, 5U, 0U, 1U, tpay, 8U, 0U, fbuf, sizeof(fbuf));
    for (int i = 0; i < 5; ++i) {
        TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_enqueue_frame(&p_tight, fbuf, tl, ODX_RS485_PRIO_AUTO));
    }
    TEST_ASSERT_GREATER_THAN_UINT32(0U, p_tight.stats.tx_queue_drops_telem);
    uint16_t cl = make_frame(ODX_MSG_ACK, 5U, 10U, 7U, tpay, 2U, ODX_FLAG_IS_RESPONSE, fbuf, sizeof(fbuf));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_enqueue_frame(&p_tight, fbuf, cl, ODX_RS485_PRIO_CONTROL));
    TEST_ASSERT_EQUAL_UINT8((uint8_t)ODX_RS485_PRIO_CONTROL, tiny_txq[2]);
}

static void test_dma_ring_wraparound_hybrid_demux_and_sanitized_text_tap(void) {
    odx_rs485_hw_t hw = {mock_set_de, mock_dma_tx_start, mock_now_ms, NULL};
    odx_rs485_t port;
    rs485_mock_t m;
    uint8_t txq[520], rxraw[512];
    char tap_buf[64];
    init_mock_port(&port, &m, &hw, ODX_RS485_MODE_RS422_FULL_DUPLEX, 1U, txq, sizeof(txq), rxraw, sizeof(rxraw),
                   tap_buf, sizeof(tap_buf), false);

    uint8_t dma_ring[128];
    size_t wpos = 100U;
    port.dma_last_pos = 100U;

    uint8_t frame[128];
    const uint8_t fpay[4] = {0xDEU, 0xADU, 0xBEU, 0xEFU};
    uint16_t flen = make_frame(ODX_MSG_TELEMETRY_BATCH, 2U, 1U, 42U, fpay, 4U, 0U, frame, sizeof(frame));

    /* Construct stream: ANSI + frame across ring wrap + UTF-8 + invalid UTF-8/ctrl + OX text +
     * tail. */
    uint8_t stream[512];
    size_t slen = 0U;
    const uint8_t s1[] = "\x1b[31mERR:\x1b[0m overcurrent\r\n";
    memcpy(stream + slen, s1, sizeof(s1) - 1U);
    slen += sizeof(s1) - 1U;
    memcpy(stream + slen, frame, flen);
    slen += flen;
    const uint8_t s2[] = "Temp: 42 \xC2\xB0"
                         "C\n"
                         "Bad\xC0\xAF\xED\xA0\x80\xF5\x80\x80\x80\x01\x07OK\r\n"
                         "\x1b[31m\x1b[0m\r\n"
                         "OX_TEXT\r\n";
    memcpy(stream + slen, s2, sizeof(s2) - 1U);
    slen += sizeof(s2) - 1U;
    memcpy(stream + slen, frame, flen);
    slen += flen;
    const uint8_t s3[] = "tail_no_eol";
    memcpy(stream + slen, s3, sizeof(s3) - 1U);
    slen += sizeof(s3) - 1U;

    /* Feed via circular DMA ring in chunks causing repeated wraparound. */
    size_t off = 0U;
    while (off < slen) {
        size_t chunk = ((slen - off) > 37U) ? 37U : (slen - off);
        for (size_t i = 0U; i < chunk; ++i) {
            dma_ring[wpos] = stream[off + i];
            wpos = (wpos + 1U) % sizeof(dma_ring);
        }
        TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_ingest_dma_ring(&port, dma_ring, sizeof(dma_ring), wpos));
        off += chunk;
    }
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_tap_flush(&port));

    TEST_ASSERT_EQUAL_UINT32(2U, m.rx_cnt);
    TEST_ASSERT_EQUAL_UINT32(42U, m.rx_hdrs[0].seq_or_req_id);
    TEST_ASSERT_EQUAL_UINT32(42U, m.rx_hdrs[1].seq_or_req_id);
    TEST_ASSERT_EQUAL_UINT32(5U, m.tap_cnt);
    TEST_ASSERT_EQUAL_STRING("ERR: overcurrent", m.tap_lines[0]);
    TEST_ASSERT_EQUAL_STRING("Temp: 42 \xC2\xB0"
                             "C",
                             m.tap_lines[1]);
    TEST_ASSERT_EQUAL_STRING("BadOK", m.tap_lines[2]);
    TEST_ASSERT_EQUAL_STRING("OX_TEXT", m.tap_lines[3]);
    TEST_ASSERT_EQUAL_STRING("tail_no_eol", m.tap_lines[4]);
    TEST_ASSERT_GREATER_THAN_UINT32(0U, port.stats.tap_ansi_stripped);
    TEST_ASSERT_GREATER_THAN_UINT32(0U, port.stats.tap_ctrl_stripped);
}

static void test_slave_hd6_oversize_no_clobber_and_split_burst(void) {
    odx_rs485_hw_t hw = {mock_set_de, mock_dma_tx_start, mock_now_ms, NULL};
    odx_rs485_t pm, ps;
    rs485_mock_t mm, ms;
    uint8_t m_txq[1024], m_rx[1024], s_txq[2048], s_rx[1024];
    init_mock_port(&pm, &mm, &hw, ODX_RS485_MODE_RS485_MASTER, 10U, m_txq, sizeof(m_txq), m_rx, sizeof(m_rx), NULL, 0U,
                   false);
    init_mock_port(&ps, &ms, &hw, ODX_RS485_MODE_RS485_SLAVE, 1U, s_txq, sizeof(s_txq), s_rx, sizeof(s_rx), NULL, 0U,
                   false);
    pm.cfg.max_frame_size = 1024U;
    pm.eff_max_frame = 1024U;
    ps.cfg.max_frame_size = 1024U;
    ps.eff_max_frame = 1024U;

    /* Enqueue unaddressed 658B frame with STRICT_HD6 (exceeds 659B when +2B addr added). */
    uint8_t big_pay[630], big_f[700];
    memset(big_pay, 0x3AU, sizeof(big_pay));
    odx_hdr_t bh = {ODX_FRAME_MAGIC, 1U, ODX_MSG_TELEMETRY_BATCH, 1U, ODX_FLAG_STRICT_HD6, 1U, 0U, 0U, 0U, 630U};
    uint16_t big_len = 0U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_frame_encode_addressed(ODX_CHANNEL_UNIFIED, 1024U, &bh, 0U, big_pay, big_f,
                                                             sizeof(big_f), &big_len, NULL));
    TEST_ASSERT_EQUAL_UINT16(658U, big_len);
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_enqueue_frame(&ps, big_f, big_len, ODX_RS485_PRIO_TELEMETRY));

    /* Queue valid 40B telemetry right behind it -> must discard 658B record without wedging or
     * clobbering. */
    uint8_t fbuf[128];
    const uint8_t p[4] = {1U, 2U, 3U, 4U};
    uint16_t tl1 = make_frame(ODX_MSG_TELEMETRY_BATCH, 1U, 0U, 10U, p, 4U, 0U, fbuf, sizeof(fbuf));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_enqueue_frame(&ps, fbuf, tl1, ODX_RS485_PRIO_AUTO));

    uint16_t req = make_frame(ODX_MSG_CMD_EXEC, 10U, 1U, 1U, p, 2U, 0U, fbuf, sizeof(fbuf));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_enqueue_frame(&pm, fbuf, req, ODX_RS485_PRIO_CONTROL));
    mm.dma_active = false;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_on_uart_tc(&pm, 105U));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_feed_rx(&ps, mm.wire_tx, mm.wire_tx_len));
    TEST_ASSERT_TRUE(ms.dma_active);
    ms.dma_active = false;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_on_uart_tc(&ps, 106U));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_feed_rx(&pm, ms.wire_tx, ms.wire_tx_len));
    TEST_ASSERT_EQUAL_UINT32(1U, mm.rx_cnt);
    TEST_ASSERT_EQUAL_UINT32(10U, mm.rx_hdrs[0].seq_or_req_id);
    TEST_ASSERT_EQUAL_UINT32(0U, (uint32_t)ps.tx_queue_used);

    /* Split 3-frame burst across 2 feed_rx calls while Master Poll 2 is queued. */
    mm.rx_cnt = 0U;
    uint8_t poll1[128], poll2[128], b0[128], b1[128], b2[128], combined[384];
    uint16_t l_p1 = make_frame(ODX_MSG_CMD_EXEC, 10U, 1U, 2U, p, 2U, 0U, poll1, sizeof(poll1));
    uint16_t l_p2 = make_frame(ODX_MSG_CMD_EXEC, 10U, 2U, 3U, p, 2U, 0U, poll2, sizeof(poll2));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_enqueue_frame(&pm, poll1, l_p1, ODX_RS485_PRIO_CONTROL));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_enqueue_frame(&pm, poll2, l_p2, ODX_RS485_PRIO_CONTROL));
    mm.dma_active = false;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_on_uart_tc(&pm, 110U));
    TEST_ASSERT_EQUAL_INT(ODX_RS485_STATE_MASTER_WAIT_SLAVE, pm.state);

    uint16_t lb0 = make_frame(ODX_MSG_ACK, 1U, 10U, 2U, p, 2U, ODX_FLAG_IS_RESPONSE, b0, sizeof(b0));
    uint16_t lb1 = make_frame(ODX_MSG_TELEMETRY_BATCH, 1U, 10U, 21U, p, 4U, 0U, b1, sizeof(b1));
    uint16_t lb2 = make_frame(ODX_MSG_TELEMETRY_BATCH, 1U, 10U, 22U, p, 4U, 0U, b2, sizeof(b2));
    memcpy(combined, b0, lb0);
    memcpy(combined + lb0, b1, lb1);
    memcpy(combined + lb0 + lb1, b2, lb2);
    size_t split = (size_t)lb0 + 10U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_feed_rx(&pm, combined, split));
    TEST_ASSERT_FALSE(mm.dma_active); /* Must NOT transmit Poll 2 mid-burst! */
    TEST_ASSERT_EQUAL_INT(ODX_RS485_STATE_MASTER_WAIT_SLAVE, pm.state);
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_feed_rx(&pm, combined + split, (size_t)(lb0 + lb1 + lb2) - split));
    TEST_ASSERT_EQUAL_UINT32(3U, mm.rx_cnt);
    TEST_ASSERT_TRUE(mm.dma_active); /* Poll 2 starts ONLY after full burst finishes. */
}

static void test_tc_before_idle_echo_and_zero_echo_prefix_guard(void) {
    odx_rs485_hw_t hw = {mock_set_de, mock_dma_tx_start, mock_now_ms, NULL};
    odx_rs485_t pm;
    rs485_mock_t mm;
    uint8_t m_txq[1024], m_rx[1024];
    init_mock_port(&pm, &mm, &hw, ODX_RS485_MODE_RS485_MASTER, 10U, m_txq, sizeof(m_txq), m_rx, sizeof(m_rx), NULL, 0U,
                   true);

    uint8_t f1[128], f2[128], peer_f[128];
    const uint8_t p[4] = {9U, 8U, 7U, 6U};
    uint16_t l1 = make_frame(ODX_MSG_HEARTBEAT, 10U, 0U, 1U, p, 4U, 0U, f1, sizeof(f1));
    uint16_t l2 = make_frame(ODX_MSG_HEARTBEAT, 10U, 0U, 2U, p, 4U, 0U, f2, sizeof(f2));
    uint16_t lp = make_frame(ODX_MSG_HEARTBEAT, 2U, 10U, 77U, p, 4U, 0U, peer_f, sizeof(peer_f));

    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_enqueue_frame(&pm, f1, l1, ODX_RS485_PRIO_CONTROL));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_enqueue_frame(&pm, f2, l2, ODX_RS485_PRIO_CONTROL));
    TEST_ASSERT_EQUAL_UINT32(1U, mm.tx_kicks);

    /* TC fires BEFORE RX IDLE delivers F1 echo -> F2 must wait for echo drain. */
    mm.dma_active = false;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_on_uart_tc(&pm, 105U));
    TEST_ASSERT_EQUAL_UINT32(1U, mm.tx_kicks);
    TEST_ASSERT_TRUE(pm.echo_drain_pending);

    /* Deliver F1 echo -> stripped 100%, F2 immediately transmits cleanly. */
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_feed_rx(&pm, f1, l1));
    TEST_ASSERT_EQUAL_UINT32(l1, pm.stats.echo_bytes_suppressed);
    TEST_ASSERT_EQUAL_UINT32(0U, mm.rx_cnt);
    TEST_ASSERT_EQUAL_UINT32(2U, mm.tx_kicks);
    TEST_ASSERT_EQUAL_UINT16(l2, mm.wire_tx_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(f2, mm.wire_tx, l2);

    /* Now TC fires on F2 with 0 echo bytes on wire; peer's 0x4F 0x58 0x01 reply must arrive intact.
     */
    mm.dma_active = false;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_on_uart_tc(&pm, 108U));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_feed_rx(&pm, peer_f, lp));
    TEST_ASSERT_EQUAL_UINT32(1U, mm.rx_cnt);
    TEST_ASSERT_EQUAL_UINT32(77U, mm.rx_hdrs[0].seq_or_req_id);
}

static void test_slave_bad_queue_records_and_rs422_unicast_vs_broadcast(void) {
    odx_rs485_hw_t hw = {mock_set_de, mock_dma_tx_start, mock_now_ms, NULL};
    odx_rs485_t p;
    rs485_mock_t m;
    uint8_t txq[520], rx[520];
    init_mock_port(&p, &m, &hw, ODX_RS485_MODE_RS422_FULL_DUPLEX, 1U, txq, sizeof(txq), rx, sizeof(rx), NULL, 0U,
                   false);
    const uint8_t pay[4] = {1U, 2U, 3U, 4U};
    uint8_t f[96];
    uint16_t lf = make_frame(ODX_MSG_ACK, 1U, 5U, 1U, pay, 2U, ODX_FLAG_IS_RESPONSE, f, sizeof(f));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_enqueue_frame(&p, f, lf, ODX_RS485_PRIO_CONTROL));
    lf = make_frame(ODX_MSG_ACK, 1U, ODX_NODE_ID_BROADCAST, 2U, pay, 2U, ODX_FLAG_IS_RESPONSE, f, sizeof(f));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_enqueue_frame(&p, f, lf, ODX_RS485_PRIO_CONTROL));
    m.dma_active = false;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_on_uart_tc(&p, 5U));

    /* Slave queue: other dst + normal ACK */
    init_mock_port(&p, &m, &hw, ODX_RS485_MODE_RS485_SLAVE, 2U, txq, sizeof(txq), rx, sizeof(rx), NULL, 0U, false);
    lf = make_frame(ODX_MSG_ACK, 2U, 99U, 3U, pay, 2U, ODX_FLAG_IS_RESPONSE, f, sizeof(f));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_enqueue_frame(&p, f, lf, ODX_RS485_PRIO_TELEMETRY));
    lf = make_frame(ODX_MSG_ACK, 2U, 10U, 4U, pay, 2U, ODX_FLAG_IS_RESPONSE, f, sizeof(f));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_enqueue_frame(&p, f, lf, ODX_RS485_PRIO_TELEMETRY));
    p.grant_pending = true;
    p.grant_master_id = 10U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_rs485_poll(&p, 200U));
    TEST_ASSERT_TRUE(m.dma_active);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_de_tc_lifetime_and_tc_watchdog_failsafe);
    RUN_TEST(test_multidrop_1_master_4_slaves_piggyback_priority_and_echo);
    RUN_TEST(test_dma_ring_wraparound_hybrid_demux_and_sanitized_text_tap);
    RUN_TEST(test_slave_hd6_oversize_no_clobber_and_split_burst);
    RUN_TEST(test_tc_before_idle_echo_and_zero_echo_prefix_guard);
    RUN_TEST(test_slave_bad_queue_records_and_rs422_unicast_vs_broadcast);
    return UNITY_END();
}
