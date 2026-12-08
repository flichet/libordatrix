/* SPDX-License-Identifier: Apache-2.0 */
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ordatrix/odx_arq.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"

#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

typedef struct {
    int32_t send_rc;
    uint32_t tick;
    bool no_clock;
    uint8_t tx_buf[512];
    size_t tx_len;
    size_t rx_bytes;
    int err_cnt;
} arq_m_t;

static int32_t am_send(void *ctx, const uint8_t *d, uint16_t n) {
    arq_m_t *m = (arq_m_t *)ctx;
    if (m->send_rc < 0) return m->send_rc;
    if (m->send_rc > 0) return m->send_rc;
    if ((m->tx_len + n) <= sizeof(m->tx_buf)) {
        memcpy(m->tx_buf + m->tx_len, d, n);
        m->tx_len += n;
    }
    return (int32_t)n;
}
static uint32_t am_tick(void *ctx) { return ((arq_m_t *)ctx)->tick; }
static void am_deliver(void *ctx, const uint8_t *d, size_t n) {
    (void)d;
    ((arq_m_t *)ctx)->rx_bytes += n;
}
static void am_err(void *ctx, odx_status_t st) {
    (void)st;
    ((arq_m_t *)ctx)->err_cnt++;
}

typedef struct {
    odx_arq_t *arq;
    odx_arq_cfg_t cfg;
    int mode;
    int hits;
} arq_reent_t;

static void am_reent_deliver(void *ctx, const uint8_t *d, size_t n) {
    (void)d;
    (void)n;
    arq_reent_t *r = (arq_reent_t *)ctx;
    r->hits++;
    if (r->mode == 1) {
        r->mode = 0;
        uint8_t b = 0xAAU;
        (void)odx_arq_feed_raw(r->arq, &b, 1U);
    } else if (r->mode == 2) {
        r->mode = 0;
        (void)odx_arq_init(r->arq, &r->cfg);
    }
}

static size_t build_arq_pkt(uint8_t *out, odx_crc_profile_t prof, uint8_t type, uint8_t flags_extra, uint8_t seq,
                            uint8_t ack_seq, uint8_t sack_mask, uint16_t epoch_id, uint8_t peer_tag, const uint8_t *pay,
                            uint16_t pay_len) {
    uint8_t flags =
        (uint8_t)((type & ODX_ARQ_TYPE_MASK) | (((uint8_t)prof & 0x03U) << ODX_ARQ_CRC_SHIFT) | flags_extra);
    odx_le_write_u16(&out[0], ODX_ARQ_MAGIC);
    out[2] = flags;
    out[3] = seq;
    out[4] = ack_seq;
    out[5] = sack_mask;
    odx_le_write_u16(&out[6], epoch_id);
    odx_le_write_u16(&out[8], pay_len);
    out[10] = peer_tag;
    out[11] = odx_crc8_fast(out, 11U);
    if ((pay_len > 0U) && (pay != NULL)) { memcpy(out + ODX_ARQ_HDR_SIZE, pay, pay_len); }
    size_t span = (size_t)ODX_ARQ_HDR_SIZE + (size_t)pay_len;
    uint32_t crc = odx_crc_compute(prof, out, span);
    uint8_t csz = odx_crc_profile_size(prof);
    if (csz == 1U)
        out[span] = (uint8_t)(crc & 0xFFU);
    else if (csz == 2U)
        odx_le_write_u16(out + span, (uint16_t)(crc & 0xFFFFU));
    else
        odx_le_write_u32(out + span, crc);
    return span + csz;
}

static void init_arq_m(odx_arq_t *a, arq_m_t *m, odx_pipe_io_t *pio, uint8_t *txs, uint8_t *rxs, uint8_t *rrx,
                       size_t rrx_cap, uint8_t *rtx, size_t rtx_cap, uint8_t win, uint16_t mtu, bool no_clock) {
    pio->send_bytes = am_send;
    pio->get_tick_ms = no_clock ? NULL : am_tick;
    pio->crc = NULL;
    odx_arq_cfg_t cfg;
    odx_arq_cfg_init(&cfg);
    cfg.raw_io = pio;
    cfg.raw_io_ctx = m;
    cfg.on_deliver_bytes = am_deliver;
    cfg.on_error = am_err;
    cfg.app_ctx = m;
    cfg.tx_slots_buf = txs;
    cfg.tx_slots_cap = (size_t)win * mtu;
    cfg.rx_slots_buf = rxs;
    cfg.rx_slots_cap = (size_t)win * mtu;
    cfg.raw_rx_buf = rrx;
    cfg.raw_rx_cap = rrx_cap;
    cfg.raw_tx_buf = rtx;
    cfg.raw_tx_cap = rtx_cap;
    cfg.window_size = win;
    cfg.slot_mtu = mtu;
    cfg.crc_profile = ODX_CRC32C;
    cfg.epoch_id = 0x2222U;
    cfg.ack_delay_ms = 5U;
    TEST_ASSERT(odx_arq_init(a, &cfg) == ODX_OK);
}

static void test_arq_rx_edges(void) {
    arq_m_t m = {0, 100U, false, {0}, 0U, 0U, 0};
    odx_pipe_io_t pio;
    uint8_t txs[256], rxs[256], rrx[96], rtx[64], pkt[64];
    odx_arq_t a;
    init_arq_m(&a, &m, &pio, txs, rxs, rrx, sizeof(rrx), rtx, sizeof(rtx), 4U, 16U, true);

    /* Wrong CRC profile in flags + wrapping tail garbage resync + out-of-order + dup + diff>=128 */
    static const uint8_t d4[4] = {'a', 'b', 'c', 'd'};
    size_t n = build_arq_pkt(pkt, ODX_CRC8_FAST, ODX_ARQ_PKT_DATA, 0U, 0U, 0U, 0U, 0x3333U, 0U, d4, 4U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);
    uint8_t junk[80];
    memset(junk, 0x7EU, sizeof(junk));
    TEST_ASSERT(odx_arq_feed_raw(&a, junk, sizeof(junk)) == ODX_OK);
    TEST_ASSERT(odx_arq_feed_raw(&a, junk, 30U) == ODX_OK);

    /* Out-of-order seq=1, duplicate seq=1 (dup_rx++), then in-order seq=0 flushing seq=0..1 */
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_DATA, ODX_ARQ_FLAG_NEED_ACK, 1U, 0U, 0U, 0x3333U, 0U, d4, 4U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_DATA, 0U, 0U, 0U, 0U, 0x3333U, 0U, d4, 4U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);
    /* diff >= 128 behind window */
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_DATA, 0U, 200U, 0U, 0U, 0x3333U, 0U, d4, 4U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);
    odx_arq_stats_t stv;
    TEST_ASSERT(odx_arq_get_stats(&a, &stv) == ODX_OK);
    TEST_ASSERT((stv.dup_rx >= 1U) && (m.rx_bytes == 8U));
}

static void test_arq_tx_sack_and_rst(void) {
    arq_m_t m = {0, 10U, false, {0}, 0U, 0U, 0};
    odx_pipe_io_t pio;
    uint8_t txs[256], rxs[256], rrx[128], rtx[128], pkt[64];
    odx_arq_t a;
    init_arq_m(&a, &m, &pio, txs, rxs, rrx, sizeof(rrx), rtx, sizeof(rtx), 2U, 16U, false);
    /* Queue 2 packets (seq 0, 1) with window_size = 2 -> SACK bit0 triggers fast retransmit
     * (thresh=1) */
    static const uint8_t d4[4] = {1U, 2U, 3U, 4U};
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    size_t n =
        build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_ACK, ODX_ARQ_FLAG_ACK_VALID, 0U, 0U, 0x01U, 0x4444U, 0U, NULL, 0U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);
    /* ACK adv > in_flight + RST_SYN when active (epoch_resets++) */
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_ACK, ODX_ARQ_FLAG_ACK_VALID, 0U, 99U, 0U, 0x4444U, 0U, NULL, 0U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_RST_SYN, 0U, 0U, 0U, 0U, 0x5555U, 0U, NULL, 0U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);
    /* RST_SYN while clean resets peer_epoch_known */
    init_arq_m(&a, &m, &pio, txs, rxs, rrx, sizeof(rrx), rtx, sizeof(rtx), 2U, 16U, false);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);
    /* send_reset under TX_BUSY and IO error + fatal write error */
    m.send_rc = (int32_t)ODX_ERR_TX_BUSY;
    TEST_ASSERT(odx_arq_send_reset(&a) == ODX_OK);
    m.send_rc = (int32_t)ODX_ERR_IO;
    TEST_ASSERT(odx_arq_poll(&a, 20U) == ODX_ERR_IO);
    TEST_ASSERT(odx_arq_send_reset(&a) == ODX_ERR_IO);
    m.send_rc = 0;
    a.raw_tx_len = 0U;
    a.cfg.raw_tx_cap = ODX_ARQ_HDR_SIZE; /* too small for raw_tx */
    TEST_ASSERT(odx_arq_send_reset(&a) == ODX_ERR_BUFFER_TOO_SMALL);
    a.cfg.raw_tx_cap = sizeof(rtx);
    m.send_rc = (int32_t)ODX_ERR_IO;
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == (int32_t)ODX_ERR_IO);
    m.send_rc = (int32_t)ODX_ERR_INVALID_ARG;
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == (int32_t)ODX_ERR_INVALID_ARG);
    /* Delayed ACK firing + pending_tx slot enqueue + Karn skip on retransmitted slot + no-clock ACK
     */
    init_arq_m(&a, &m, &pio, txs, rxs, rrx, sizeof(rrx), rtx, sizeof(rtx), 4U, 16U, false);
    m.send_rc = (int32_t)ODX_ERR_TX_BUSY;
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4); /* sets pending_tx = true on slot 1 */
    m.send_rc = (int32_t)ODX_ERR_IO;
    TEST_ASSERT(odx_arq_poll(&a, 15U) == ODX_ERR_IO);
    m.send_rc = 0;
    TEST_ASSERT(odx_arq_poll(&a, 20U) == ODX_OK);
    a.tx_slots[0].retransmitted = true;
    a.tx_slots[1].sacked = true;
    a.tx_slots[1].retransmitted = true;
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_ACK, ODX_ARQ_FLAG_ACK_VALID, 0U, 2U, 0x01U, 0x4444U, 0U, NULL, 0U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);

    /* Clockless ACK + DATA piggybacking ACK via rx_contiguous_since_ack > 0 + delayed ACK IO error
     */
    init_arq_m(&a, &m, &pio, txs, rxs, rrx, sizeof(rrx), rtx, sizeof(rtx), 4U, 16U, true);
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_DATA, 0U, 0U, 0U, 0U, 0x4444U, 0U, d4, 4U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_ACK, ODX_ARQ_FLAG_ACK_VALID, 0U, 1U, 0U, 0x4444U, 0U, NULL, 0U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);

    init_arq_m(&a, &m, &pio, txs, rxs, rrx, sizeof(rrx), rtx, sizeof(rtx), 4U, 16U, false);
    a.ack_pending = true;
    a.ack_timer_armed = false;
    m.send_rc = (int32_t)ODX_ERR_IO;
    TEST_ASSERT(odx_arq_poll(&a, 10U) == ODX_ERR_IO);
    m.send_rc = 0;
    TEST_ASSERT(odx_arq_poll(&a, 10U) == ODX_OK);
    m.tick = 20U;
    TEST_ASSERT(odx_arq_poll(&a, 20U) == ODX_OK);

    /* Wrap resync pos>=cap (pos=cap-1 with 'A'!), window=2 repeated SACK, window=4 SACK thresh=2 */
    init_arq_m(&a, &m, &pio, txs, rxs, rrx, 64U, rtx, sizeof(rtx), 2U, 16U, false);
    a.raw_rx_off = 63U;
    uint8_t lead = 0x41U;
    TEST_ASSERT(odx_arq_feed_raw(&a, &lead, 1U) == ODX_OK);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_ACK, ODX_ARQ_FLAG_ACK_VALID, 0U, 0U, 0x01U, 0x4444U, 0U, NULL, 0U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK); /* skips fast_retx_done == true */

    /* window=4 SACK threshold >= 2 */
    init_arq_m(&a, &m, &pio, txs, rxs, rrx, sizeof(rrx), rtx, sizeof(rtx), 4U, 16U, false);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_ACK, ODX_ARQ_FLAG_ACK_VALID, 0U, 0U, 0x02U, 0x4444U, 0U, NULL, 0U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_ACK, ODX_ARQ_FLAG_ACK_VALID, 0U, 0U, 0x06U, 0x4444U, 0U, NULL, 0U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);

    /* Reentrant feed inside on_deliver_bytes + reset inside on_deliver_bytes */
    arq_reent_t rc = {&a, {0}, 1, 0};
    pio.send_bytes = am_send;
    pio.get_tick_ms = am_tick;
    odx_arq_cfg_init(&rc.cfg);
    rc.cfg.raw_io = &pio;
    rc.cfg.raw_io_ctx = &m;
    rc.cfg.on_deliver_bytes = am_reent_deliver;
    rc.cfg.app_ctx = &rc;
    rc.cfg.tx_slots_buf = txs;
    rc.cfg.tx_slots_cap = sizeof(txs);
    rc.cfg.rx_slots_buf = rxs;
    rc.cfg.rx_slots_cap = sizeof(rxs);
    rc.cfg.raw_rx_buf = rrx;
    rc.cfg.raw_rx_cap = sizeof(rrx);
    rc.cfg.raw_tx_buf = rtx;
    rc.cfg.raw_tx_cap = sizeof(rtx);
    rc.cfg.window_size = 4U;
    rc.cfg.slot_mtu = 16U;
    rc.cfg.epoch_id = 0x2222U;
    TEST_ASSERT(odx_arq_init(&a, &rc.cfg) == ODX_OK);
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_DATA, 0U, 0U, 0U, 0U, 0x4444U, 0U, d4, 4U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);
    rc.mode = 2;
    TEST_ASSERT(odx_arq_init(&a, &rc.cfg) == ODX_OK);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);
    TEST_ASSERT(rc.hits == 2);

    /* Uninitialized handle guards + zero-len calls + epoch 0xFFFF wrap + peer_tag 0xFFFF collision
     */
    odx_arq_t uninit;
    memset(&uninit, 0, sizeof(uninit));
    odx_arq_stats_t stv;
    TEST_ASSERT(odx_arq_send_reset(&uninit) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_arq_write(&uninit, d4, 4U) == (int32_t)ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_arq_feed_raw(&uninit, d4, 1U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_arq_poll(&uninit, 10U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_arq_get_stats(&uninit, &stv) == ODX_ERR_INVALID_ARG);

    init_arq_m(&a, &m, &pio, txs, rxs, rrx, sizeof(rrx), rtx, sizeof(rtx), 4U, 16U, false);
    TEST_ASSERT(odx_arq_write(&a, d4, 0U) == 0);
    TEST_ASSERT(odx_arq_feed_raw(&a, d4, 0U) == ODX_OK);
    a.local_epoch_id = 0xFFFFU;
    TEST_ASSERT(odx_arq_send_reset(&a) == ODX_OK);
    TEST_ASSERT(a.local_epoch_id != 0U);

    init_arq_m(&a, &m, &pio, txs, rxs, rrx, sizeof(rrx), rtx, sizeof(rtx), 4U, 16U, false);
    a.local_epoch_id = 0xFFFFU;
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_DATA, 0U, 0U, 0U, 0U, 0x4444U, 1U, d4, 4U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);
    TEST_ASSERT(a.local_epoch_id != 0U);

    /* Fresh RST_SYN (all 0 seq) vs ever_tx RST_SYN + peer_tag mismatch with ack_pending=true */
    init_arq_m(&a, &m, &pio, txs, rxs, rrx, sizeof(rrx), rtx, sizeof(rtx), 4U, 16U, false);
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_RST_SYN, 0U, 0U, 0U, 0U, 0x4444U, 0U, NULL, 0U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);
    TEST_ASSERT(a.peer_epoch_known);
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_DATA, 0U, 0U, 0U, 0U, 0x4444U, 0U, d4, 4U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK); /* sets ack_pending = true */
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_DATA, 0U, 0U, 0U, 0U, 0x4444U, 0x55U, d4, 4U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK); /* peer_tag mismatch while ack_pending */

    init_arq_m(&a, &m, &pio, txs, rxs, rrx, sizeof(rrx), rtx, sizeof(rtx), 4U, 16U, false);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_RST_SYN, 0U, 0U, 0U, 0U, 0x4444U, 0U, NULL, 0U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK); /* !peer_epoch_known && ever_tx */

    /* OOO diff >= 128U + duplicate OOO + DATA pay_len=0 & >slot_mtu + CRC straddling ring wrap */
    init_arq_m(&a, &m, &pio, txs, rxs, rrx, 64U, rtx, sizeof(rtx), 4U, 16U, false);
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_DATA, 0U, 200U, 0U, 0U, 0x4444U, 0U, d4, 4U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_DATA, 0U, 1U, 0U, 0U, 0x4444U, 0U, d4, 4U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK); /* dup OOO seq 1 */
    uint8_t bad_pkt[32];
    (void)build_arq_pkt(bad_pkt, ODX_CRC32C, ODX_ARQ_PKT_DATA, 0U, 0U, 0U, 0U, 0x4444U, 0U, d4, 4U);
    odx_le_write_u16(&bad_pkt[8], 0U);
    bad_pkt[11] = odx_crc8_fast(bad_pkt, 11U);
    TEST_ASSERT(odx_arq_feed_raw(&a, bad_pkt, 16U) == ODX_OK);
    odx_le_write_u16(&bad_pkt[8], 32U);
    bad_pkt[11] = odx_crc8_fast(bad_pkt, 11U);
    TEST_ASSERT(odx_arq_feed_raw(&a, bad_pkt, 16U) == ODX_OK);

    /* Force CRC wrap at tail of 64-byte ring (20B packet starting at off = 46 -> wraps inside CRC!)
     */
    init_arq_m(&a, &m, &pio, txs, rxs, rrx, 64U, rtx, sizeof(rtx), 4U, 16U, false);
    a.raw_rx_off = 46U;
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_DATA, 0U, 0U, 0U, 0U, 0x4444U, 0U, d4, 4U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);

    /* flush_raw_tx clamped n > raw_tx_len, send_reset ODX_ERR_IO, write pump_tx fail & multi-chunk
     * fail */
    init_arq_m(&a, &m, &pio, txs, rxs, rrx, sizeof(rrx), rtx, sizeof(rtx), 4U, 8U, false);
    m.send_rc = 200; /* larger than any single ARQ packet */
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    m.send_rc = (int32_t)ODX_ERR_IO;
    TEST_ASSERT(odx_arq_send_reset(&a) == ODX_ERR_IO);
    m.send_rc = (int32_t)ODX_ERR_TX_BUSY;
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    m.send_rc = (int32_t)ODX_ERR_IO;
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == (int32_t)ODX_ERR_IO);
    m.send_rc = (int32_t)ODX_ERR_INVALID_ARG;
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == (int32_t)ODX_ERR_INVALID_ARG); /* pump_tx I/O error */
    init_arq_m(&a, &m, &pio, txs, rxs, rrx, sizeof(rrx), rtx, sizeof(rtx), 4U, 4U, false);
    m.send_rc = (int32_t)ODX_ERR_IO;
    uint8_t d8[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    TEST_ASSERT(odx_arq_write(&a, d8, 8U) == (int32_t)ODX_ERR_IO);

    /* poll_tx_timeouts: retx IO error, timed_out_any && aborted (on_error=NULL), active slot sacked
     * & pending_tx */
    m.send_rc = 0;
    m.tick = 0U;
    init_arq_m(&a, &m, &pio, txs, rxs, rrx, sizeof(rrx), rtx, sizeof(rtx), 4U, 8U, false);
    a.cfg.on_error = NULL;
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    a.tx_slots[1].retries = a.cfg.max_retries;
    m.tick = 500U;
    TEST_ASSERT(odx_arq_poll(&a, 500U) == ODX_OK); /* seq 0 retx (timed_out_any=true), seq 1 aborts! */

    m.send_rc = 0;
    m.tick = 0U;
    init_arq_m(&a, &m, &pio, txs, rxs, rrx, sizeof(rrx), rtx, sizeof(rtx), 4U, 8U, false);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    a.tx_slots[1].sacked = true;
    m.tick = 500U;
    m.send_rc = (int32_t)ODX_ERR_IO;
    TEST_ASSERT(odx_arq_poll(&a, 500U) == ODX_ERR_IO);

    /* pump_tx ACK TX_BUSY + pending_tx timeout skip + rx ACK Karn retx + SACK skip pending/sacked
     */
    m.send_rc = 0;
    m.tick = 0U;
    init_arq_m(&a, &m, &pio, txs, rxs, rrx, sizeof(rrx), rtx, sizeof(rtx), 4U, 8U, false);
    a.ack_pending = true;
    a.ack_timer_armed = false;
    m.send_rc = (int32_t)ODX_ERR_TX_BUSY;
    TEST_ASSERT(odx_arq_poll(&a, 1U) == ODX_OK);
    a.ack_pending = true;
    a.ack_timer_armed = true;
    a.ack_pending_since_ms = 0U;
    m.send_rc = (int32_t)ODX_ERR_IO;
    TEST_ASSERT(odx_arq_poll(&a, 200U) == ODX_ERR_IO);
    m.send_rc = 0;
    TEST_ASSERT(odx_arq_poll(&a, 201U) == ODX_OK);

    init_arq_m(&a, &m, &pio, txs, rxs, rrx, sizeof(rrx), rtx, sizeof(rtx), 4U, 8U, false);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    a.tx_slots[0].retransmitted = true;
    a.tx_slots[2].sacked = true;
    a.tx_slots[2].retransmitted = true;
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_ACK, ODX_ARQ_FLAG_ACK_VALID, 0U, 2U, 0x01U, 0x4444U, 0U, NULL, 0U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    m.send_rc = (int32_t)ODX_ERR_TX_BUSY;
    a.tx_slots[a.snd_una % a.cfg.window_size].pending_tx = true;
    TEST_ASSERT(odx_arq_poll(&a, 500U) == ODX_OK);

    /* Clockless RTT guard on cumulative ACK + SACK (has_clock=false) and poll IO error on
     * standalone ACK */
    m.no_clock = true;
    pio.get_tick_ms = NULL;
    m.send_rc = 0;
    init_arq_m(&a, &m, &pio, txs, rxs, rrx, sizeof(rrx), rtx, sizeof(rtx), 4U, 8U, false);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_ACK, ODX_ARQ_FLAG_ACK_VALID, 0U, 1U, 0x01U, 0x4444U, 0U, NULL, 0U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);
    a.ack_pending = true;
    a.ack_timer_armed = false;
    m.send_rc = (int32_t)ODX_ERR_IO;
    TEST_ASSERT(odx_arq_poll(&a, 600U) == ODX_ERR_IO);

    /* ARQ poll error states, clockless SACK, rtt_sampled, and connected RST_SYN */
    m.no_clock = true;
    pio.get_tick_ms = NULL;
    m.send_rc = 0;
    init_arq_m(&a, &m, &pio, txs, rxs, rrx, sizeof(rrx), rtx, sizeof(rtx), 4U, 8U, false);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    /* No poll yet (has_clock=false) -> SACK for non-retransmitted slot hits has_clock==false */
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_ACK, ODX_ARQ_FLAG_ACK_VALID, 0U, 0U, 0x02U, 0x4444U, 0U, NULL, 0U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);
    /* Send RST_SYN while snd_nxt != 0 && peer_epoch_known == true */
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_RST_SYN, 0U, 0U, 0U, 0U, 0x4444U, 0U, NULL, 0U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);

    m.no_clock = false;
    pio.get_tick_ms = am_tick;
    m.tick = 10U;
    m.send_rc = 0;
    init_arq_m(&a, &m, &pio, txs, rxs, rrx, sizeof(rrx), rtx, sizeof(rtx), 4U, 8U, false);
    a.cfg.ack_delay_ms = 50U;
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    TEST_ASSERT(odx_arq_write(&a, d4, 4U) == 4);
    a.tx_slots[0].rtt_sampled = true;
    a.tx_slots[1].retransmitted = true;
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_ACK, ODX_ARQ_FLAG_ACK_VALID, 0U, 0U, 0x01U, 0x4444U, 0U, NULL, 0U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK); /* SACK retransmitted slot */
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_ACK, ODX_ARQ_FLAG_ACK_VALID, 0U, 1U, 0U, 0x4444U, 0U, NULL, 0U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK); /* cum ACK rtt_sampled */
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_ACK, ODX_ARQ_FLAG_ACK_VALID, 0U, 2U, 0U, 0x4444U, 0U, NULL, 0U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK); /* cum ACK retransmitted */
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_DATA, 0U, 0U, 2U, 0U, 0x4444U, 0U, d4, 4U);
    m.tick = 10U;
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK);
    m.tick = 20U;
    n = build_arq_pkt(pkt, ODX_CRC32C, ODX_ARQ_PKT_ACK, 0U, 0U, 2U, 0U, 0x4444U, 0U, NULL, 0U);
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK); /* ack timer < delay */
    m.tick = 100U;
    m.send_rc = (int32_t)ODX_ERR_IO;
    TEST_ASSERT(odx_arq_feed_raw(&a, pkt, n) == ODX_OK); /* delayed ack IO error */
    a.rtt_init = true;
    a.rttvar_x4 = 0U;
    m.send_rc = (int32_t)ODX_ERR_TX_BUSY;
    a.rst_syn_pending = true;
    TEST_ASSERT(odx_arq_poll(&a, 105U) == ODX_OK);
    m.send_rc = (int32_t)ODX_ERR_IO;
    TEST_ASSERT(odx_arq_poll(&a, 110U) == ODX_ERR_IO);
    a.rst_syn_pending = false;
    a.rst_ack_pending = true;
    m.send_rc = (int32_t)ODX_ERR_TX_BUSY;
    TEST_ASSERT(odx_arq_poll(&a, 112U) == ODX_OK);
    m.send_rc = (int32_t)ODX_ERR_IO;
    TEST_ASSERT(odx_arq_poll(&a, 115U) == ODX_ERR_IO);
    a.rst_ack_pending = false;
    a.ack_pending = true;
    a.ack_timer_armed = false;
    a.raw_tx_len = 0U;
    TEST_ASSERT(odx_arq_poll(&a, 118U) == ODX_ERR_IO);
    a.raw_tx_len = 4U;
    m.send_rc = 0;
    TEST_ASSERT(odx_arq_poll(&a, 120U) == ODX_OK);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_arq_rx_edges);
    RUN_TEST(test_arq_tx_sack_and_rst);
    return UNITY_END();
}
