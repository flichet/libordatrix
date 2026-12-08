/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_arq.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"
#include "unity.h"

#include <string.h>

void setUp(void) {}
void tearDown(void) {}

typedef struct {
    uint8_t raw[4096];
    size_t raw_len;
    size_t max_chunk;
    uint32_t now_ms;
    uint8_t rx_stream[4096];
    size_t rx_len;
    uint32_t err_cnt;
    odx_status_t last_err;
    odx_arq_t *peer;
} arq_ep_t;

static int32_t mock_raw_send(void *ctx, const uint8_t *data, uint16_t len) {
    arq_ep_t *ep = (arq_ep_t *)ctx;
    uint16_t n = ((ep->max_chunk > 0U) && ((size_t)len > ep->max_chunk)) ? (uint16_t)ep->max_chunk : len;
    if ((ep->raw_len + n) > sizeof(ep->raw)) { return (int32_t)ODX_ERR_TX_BUSY; }
    memcpy(ep->raw + ep->raw_len, data, n);
    ep->raw_len += n;
    return (int32_t)n;
}

static uint32_t mock_tick_ms(void *ctx) { return ((const arq_ep_t *)ctx)->now_ms; }

static uint32_t mock_custom_crc(odx_crc_profile_t prof, const void *data, size_t len) {
    return odx_crc_compute(prof, data, len) ^ 0x5A3C9612U;
}

static void mock_deliver(void *ctx, const uint8_t *data, size_t len) {
    arq_ep_t *ep = (arq_ep_t *)ctx;
    TEST_ASSERT_TRUE((ep->rx_len + len) <= sizeof(ep->rx_stream));
    memcpy(ep->rx_stream + ep->rx_len, data, len);
    ep->rx_len += len;
}

static void mock_err(void *ctx, odx_status_t err) {
    arq_ep_t *ep = (arq_ep_t *)ctx;
    ep->err_cnt++;
    ep->last_err = err;
}

static void init_arq_ep(odx_arq_t *arq, arq_ep_t *ep, odx_pipe_io_t *io, uint8_t *txs, uint8_t *rxs, uint8_t *rxraw,
                        size_t rxcap, uint8_t *txraw, size_t txcap, uint8_t w, uint16_t mtu, odx_crc_profile_t prof,
                        uint32_t boot_id) {
    memset(ep, 0, sizeof(*ep));
    memset(io, 0, sizeof(*io));
    io->send_bytes = mock_raw_send;
    io->get_tick_ms = mock_tick_ms;

    odx_arq_cfg_t cfg;
    odx_arq_cfg_init(&cfg);
    cfg.raw_io = io;
    cfg.raw_io_ctx = ep;
    cfg.on_deliver_bytes = mock_deliver;
    cfg.on_error = mock_err;
    cfg.app_ctx = ep;
    cfg.tx_slots_buf = txs;
    cfg.tx_slots_cap = (size_t)w * (size_t)mtu;
    cfg.rx_slots_buf = rxs;
    cfg.rx_slots_cap = (size_t)w * (size_t)mtu;
    cfg.raw_rx_buf = rxraw;
    cfg.raw_rx_cap = rxcap;
    cfg.raw_tx_buf = txraw;
    cfg.raw_tx_cap = txcap;
    cfg.window_size = w;
    cfg.slot_mtu = mtu;
    cfg.crc_profile = prof;
    cfg.boot_id = boot_id;
    cfg.ack_delay_ms = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_init(arq, &cfg));
}

static void test_config_validation_and_profiles(void) {
    odx_arq_t a;
    arq_ep_t ep;
    odx_pipe_io_t io = {mock_raw_send, mock_tick_ms, NULL};
    uint8_t b1[2048], b2[2048], b3[2048], b4[512];
    odx_arq_cfg_t cfg;
    odx_arq_cfg_init(&cfg);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(NULL, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&a, &cfg));

    cfg.raw_io = &io;
    cfg.raw_io_ctx = &ep;
    cfg.on_deliver_bytes = mock_deliver;
    cfg.app_ctx = &ep;
    cfg.tx_slots_buf = b1;
    cfg.tx_slots_cap = sizeof(b1);
    cfg.rx_slots_buf = b2;
    cfg.rx_slots_cap = sizeof(b2);
    cfg.raw_rx_buf = b3;
    cfg.raw_rx_cap = sizeof(b3);
    cfg.raw_tx_buf = b4;
    cfg.raw_tx_cap = sizeof(b4);
    cfg.slot_mtu = 64U;
    cfg.window_size = 0U;
    cfg.boot_id = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&a, &cfg));
    cfg.window_size = ODX_ARQ_MAX_WINDOW + 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&a, &cfg));
    cfg.window_size = 4U;
    cfg.boot_id = 0U;
    cfg.epoch_id = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&a, &cfg));

    static const odx_crc_profile_t profs[4] = {ODX_CRC32C, ODX_CRC8_FAST, ODX_CRC16_K4, ODX_CRC32_K6};
    for (size_t i = 0U; i < 4U; ++i) {
        odx_arq_t x, y;
        arq_ep_t ex, ey;
        odx_pipe_io_t ix, iy;
        uint8_t x1[512], x2[512], x3[512], x4[128], y1[512], y2[512], y3[512], y4[128];
        init_arq_ep(&x, &ex, &ix, x1, x2, x3, sizeof(x3), x4, sizeof(x4), 4U, 32U, profs[i], 0xAAU);
        init_arq_ep(&y, &ey, &iy, y1, y2, y3, sizeof(y3), y4, sizeof(y4), 4U, 32U, profs[i], 0xBBU);
        ix.crc = mock_custom_crc;
        iy.crc = mock_custom_crc;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_init(&x, &x.cfg));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_init(&y, &y.cfg));

        /* Warm Bip-Buffer offsets near ring wrap, prepend noise + partial 3 B writes */
        ex.max_chunk = 3U;
        uint8_t msg[80];
        for (size_t k = 0U; k < sizeof(msg); ++k) {
            msg[k] = (uint8_t)(k ^ (i * 19U));
        }
        for (size_t loop = 0U; loop < 3U; ++loop) {
            uint8_t noise[3] = {0x41U, 0xFFU, 0x00U};
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&y, noise, sizeof(noise)));
            TEST_ASSERT_EQUAL_INT32((int32_t)sizeof(msg), odx_arq_write(&x, msg, sizeof(msg)));
            for (int tick = 0; tick < 200 && ((ey.rx_len < (loop + 1U) * sizeof(msg)) || (ex.raw_len > 0U)); ++tick) {
                TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_poll(&x, (uint32_t)(tick + 1)));
                for (size_t b = 0U; b < ex.raw_len; ++b) {
                    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&y, &ex.raw[b], 1U));
                }
                ex.raw_len = 0U;
                if (ey.raw_len > 0U) {
                    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&x, ey.raw, ey.raw_len));
                    ey.raw_len = 0U;
                }
            }
        }
        TEST_ASSERT_EQUAL_UINT32((uint32_t)(3U * sizeof(msg)), (uint32_t)ey.rx_len);
        for (size_t loop = 0U; loop < 3U; ++loop) {
            TEST_ASSERT_EQUAL_MEMORY(msg, ey.rx_stream + loop * sizeof(msg), sizeof(msg));
        }
    }
}

static size_t split_packets(const uint8_t *buf, size_t total, size_t off_out[16], size_t len_out[16]) {
    size_t cnt = 0U;
    size_t pos = 0U;
    while ((pos + ODX_ARQ_HDR_SIZE) <= total && (cnt < 16U)) {
        uint16_t plen = odx_le_read_u16(&buf[pos + 8]);
        size_t flen = (size_t)ODX_ARQ_HDR_SIZE + (size_t)plen + 4U;
        if ((pos + flen) > total) { break; }
        off_out[cnt] = pos;
        len_out[cnt] = flen;
        cnt++;
        pos += flen;
    }
    return cnt;
}

static void test_selective_repeat_sack_precision_and_wraparound(void) {
    odx_arq_t tx, rx;
    arq_ep_t etx, erx;
    odx_pipe_io_t itx, irx;
    uint8_t b[8][512];
    init_arq_ep(&tx, &etx, &itx, b[0], b[1], b[2], sizeof(b[2]), b[3], sizeof(b[3]), 8U, 16U, ODX_CRC32C, 11U);
    init_arq_ep(&rx, &erx, &irx, b[4], b[5], b[6], sizeof(b[6]), b[7], sizeof(b[7]), 8U, 16U, ODX_CRC32C, 22U);

    uint8_t data[96];
    for (size_t i = 0U; i < sizeof(data); ++i) {
        data[i] = (uint8_t)(i + 1U);
    }
    TEST_ASSERT_EQUAL_INT32(96, odx_arq_write(&tx, data, sizeof(data)));

    size_t offs[16], lens[16];
    TEST_ASSERT_EQUAL_UINT32(6U, (uint32_t)split_packets(etx.raw, etx.raw_len, offs, lens));

    /* Deliver #0, drop #1, deliver #2, drop #3, deliver #4 and #5 -> fast SACK retx ONLY #1 & #3 */
    uint8_t wire_copy[512];
    memcpy(wire_copy, etx.raw, etx.raw_len);
    etx.raw_len = 0U;

    const size_t order[4] = {0U, 2U, 4U, 5U};
    for (size_t i = 0U; i < 4U; ++i) {
        size_t k = order[i];
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&rx, wire_copy + offs[k], lens[k]));
    }
    TEST_ASSERT_EQUAL_UINT32(16U, (uint32_t)erx.rx_len);

    /* Feed generated ACKs back to TX (includes SACK bits for #2, #4, #5) */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&tx, erx.raw, erx.raw_len));
    erx.raw_len = 0U;

    odx_arq_stats_t tst;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_get_stats(&tx, &tst));
    TEST_ASSERT_EQUAL_UINT32(2U, tst.data_retx_fast_sack);
    TEST_ASSERT_EQUAL_UINT32(0U, tst.data_retx_timeout);

    /* Retransmit capture must contain ONLY seq #1 and seq #3 (not #2, #4, #5) */
    size_t rcnt = split_packets(etx.raw, etx.raw_len, offs, lens);
    TEST_ASSERT_EQUAL_UINT32(2U, (uint32_t)rcnt);
    TEST_ASSERT_EQUAL_UINT8(1U, etx.raw[offs[0] + 3U]);
    TEST_ASSERT_EQUAL_UINT8(3U, etx.raw[offs[1] + 3U]);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&rx, etx.raw, etx.raw_len));
    etx.raw_len = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&tx, erx.raw, erx.raw_len));
    erx.raw_len = 0U;
    TEST_ASSERT_EQUAL_UINT32(96U, (uint32_t)erx.rx_len);
    TEST_ASSERT_EQUAL_MEMORY(data, erx.rx_stream, sizeof(data));

    /* Sequence wraparound 250..255..0..5 under packet drop + OOO recovery */
    tx.snd_una = 250U;
    tx.snd_nxt = 250U;
    rx.rcv_nxt = 250U;
    erx.rx_len = 0U;
    TEST_ASSERT_EQUAL_INT32(96, odx_arq_write(&tx, data, sizeof(data)));
    TEST_ASSERT_EQUAL_UINT32(6U, (uint32_t)split_packets(etx.raw, etx.raw_len, offs, lens));
    memcpy(wire_copy, etx.raw, etx.raw_len);
    etx.raw_len = 0U;
    const size_t worder[6] = {1U, 2U, 3U, 4U, 5U, 0U};
    for (size_t i = 0U; i < 6U; ++i) {
        size_t k = worder[i];
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&rx, wire_copy + offs[k], lens[k]));
    }
    TEST_ASSERT_EQUAL_UINT32(96U, (uint32_t)erx.rx_len);
    TEST_ASSERT_EQUAL_MEMORY(data, erx.rx_stream, sizeof(data));
}

static void test_jacobson_karels_karn_backoff_abort_stall_and_epoch(void) {
    odx_arq_t tx, rx;
    arq_ep_t etx, erx;
    odx_pipe_io_t itx, irx;
    uint8_t b[8][512];
    init_arq_ep(&tx, &etx, &itx, b[0], b[1], b[2], sizeof(b[2]), b[3], sizeof(b[3]), 4U, 32U, ODX_CRC32C, 0x1001U);
    init_arq_ep(&rx, &erx, &irx, b[4], b[5], b[6], sizeof(b[6]), b[7], sizeof(b[7]), 4U, 32U, ODX_CRC32C, 0x2002U);

    /* Converge SRTT toward 20 ms from unambiguous samples */
    for (int i = 0; i < 6; ++i) {
        uint8_t byte = (uint8_t)i;
        TEST_ASSERT_EQUAL_INT32(1, odx_arq_write(&tx, &byte, 1U));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&rx, etx.raw, etx.raw_len));
        etx.raw_len = 0U;
        etx.now_ms += 20U;
        erx.now_ms += 20U;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&tx, erx.raw, erx.raw_len));
        erx.raw_len = 0U;
    }
    odx_arq_stats_t tst;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_get_stats(&tx, &tst));
    TEST_ASSERT_UINT32_WITHIN(3U, 20U, tst.srtt_ms);

    /* Karn's algorithm: retransmitted segment ACK after 150 ms must not pull srtt_ms */
    uint32_t srtt_before = tst.srtt_ms;
    uint8_t drop_byte = 0xAAU;
    TEST_ASSERT_EQUAL_INT32(1, odx_arq_write(&tx, &drop_byte, 1U));
    etx.raw_len = 0U;
    etx.now_ms += tx.stats.rto_ms + 5U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_poll(&tx, etx.now_ms));
    TEST_ASSERT_TRUE(etx.raw_len > 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&rx, etx.raw, etx.raw_len));
    etx.raw_len = 0U;
    etx.now_ms += 150U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&tx, erx.raw, erx.raw_len));
    erx.raw_len = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_get_stats(&tx, &tst));
    TEST_ASSERT_EQUAL_UINT32(srtt_before, tst.srtt_ms);

    /* Stalled partial raw header recovers after 500 ms rx_assembly_timeout_ms */
    uint8_t partial[5] = {0x41U, 0x51U, 0x00U, 0x00U, 0x00U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&rx, partial, sizeof(partial)));
    erx.now_ms += 500U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_poll(&rx, erx.now_ms));
    TEST_ASSERT_EQUAL_UINT32(0U, (uint32_t)rx.raw_rx_count);

    /* Peer reboot (new epoch_id) resets sequence state cleanly */
    erx.rx_len = 0U;
    odx_arq_t rx2;
    uint8_t c[4][512];
    init_arq_ep(&rx2, &erx, &irx, c[0], c[1], c[2], sizeof(c[2]), c[3], sizeof(c[3]), 4U, 32U, ODX_CRC32C, 0x9999U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_send_reset(&rx2));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&tx, erx.raw, erx.raw_len));
    erx.raw_len = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_get_stats(&tx, &tst));
    TEST_ASSERT_EQUAL_UINT32(1U, tst.epoch_resets);

    /* Exponential backoff + max_retries abort fires on_error(ODX_ERR_TIMEOUT) */
    tx.cfg.max_retries = 3U;
    tx.cfg.initial_rto_ms = 20U;
    tx.stats.rto_ms = 20U;
    TEST_ASSERT_EQUAL_INT32(1, odx_arq_write(&tx, &drop_byte, 1U));
    etx.raw_len = 0U;
    for (int r = 0; r < 5 && etx.err_cnt == 0U; ++r) {
        etx.now_ms += tx.stats.rto_ms + 1U;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_poll(&tx, etx.now_ms));
        etx.raw_len = 0U;
    }
    TEST_ASSERT_EQUAL_UINT32(1U, etx.err_cnt);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, etx.last_err);
    TEST_ASSERT_EQUAL_UINT32(1U, tx.stats.timeout_aborts);
}

static int32_t fail_io_send(void *ctx, const uint8_t *data, uint16_t len) {
    (void)ctx;
    (void)data;
    (void)len;
    return (int32_t)ODX_ERR_IO;
}

static void test_wrap_custom_crc_partial_reset_and_fatal_err(void) {
    odx_arq_t x, y;
    arq_ep_t ex, ey;
    odx_pipe_io_t ix, iy;
    uint8_t x1[256], x2[256], rx128[128], x4[64], y1[256], y2[256], y3[256], y4[64];
    init_arq_ep(&x, &ex, &ix, x1, x2, rx128, sizeof(rx128), x4, sizeof(x4), 4U, 32U, ODX_CRC32C, 1U);
    init_arq_ep(&y, &ey, &iy, y1, y2, y3, sizeof(y3), y4, sizeof(y4), 4U, 32U, ODX_CRC32C, 2U);
    ix.crc = mock_custom_crc;
    iy.crc = mock_custom_crc;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_init(&x, &x.cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_init(&y, &y.cfg));

    /* Advance x.raw_rx_off to 96 inside 128B ring (seg_a=32 satisfies 12 <= seg_a < 44 body_len) */
    uint8_t dummy[32] = {1U}, m1[32], m2[16];
    memset(m1, 0x3AU, sizeof(m1));
    memset(m2, 0x7BU, sizeof(m2));
    TEST_ASSERT_EQUAL_INT32(32, odx_arq_write(&y, dummy, 32U));
    TEST_ASSERT_EQUAL_INT32(32, odx_arq_write(&y, dummy, 32U));
    TEST_ASSERT_EQUAL_INT32(32, odx_arq_write(&y, m1, sizeof(m1)));
    TEST_ASSERT_EQUAL_INT32(16, odx_arq_write(&y, m2, sizeof(m2)));
    TEST_ASSERT_EQUAL_UINT32(176U, (uint32_t)ey.raw_len);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&x, ey.raw, 97U));
    TEST_ASSERT_EQUAL_UINT32(1U, (uint32_t)x.raw_rx_count);
    TEST_ASSERT_EQUAL_UINT32(96U, (uint32_t)x.raw_rx_off);

    ex.rx_len = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&x, ey.raw + 97U, ey.raw_len - 97U));
    ey.raw_len = 0U;
    TEST_ASSERT_EQUAL_UINT32(48U, (uint32_t)ex.rx_len);
    TEST_ASSERT_EQUAL_MEMORY(m1, ex.rx_stream, sizeof(m1));
    TEST_ASSERT_EQUAL_MEMORY(m2, ex.rx_stream + sizeof(m1), sizeof(m2));
    TEST_ASSERT_EQUAL_UINT32(0U, x.stats.bad_crc_drops);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&y, ex.raw, ex.raw_len));
    ex.raw_len = 0U;

    /* Partial 3 B raw writes during RST_SYN/RST_ACK must emit exactly one 16 B frame each */
    ex.max_chunk = 3U;
    ey.max_chunk = 3U;
    ex.raw_len = 0U;
    ey.raw_len = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_send_reset(&x));
    for (int t = 1; t <= 10; ++t) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_poll(&x, (uint32_t)(500 + t)));
    }
    TEST_ASSERT_EQUAL_UINT32(16U, (uint32_t)ex.raw_len);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&y, ex.raw, ex.raw_len));
    ex.raw_len = 0U;
    for (int t = 1; t <= 10; ++t) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_poll(&y, (uint32_t)(520 + t)));
    }
    TEST_ASSERT_EQUAL_UINT32(16U, (uint32_t)ey.raw_len);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&x, ey.raw, ey.raw_len));
    ey.raw_len = 0U;

    /* Out-of-order SACK queued while raw_tx_buf is busy must flush when raw_tx drains */
    ex.max_chunk = 2U;
    TEST_ASSERT_EQUAL_INT32(32, odx_arq_write(&x, m1, sizeof(m1)));
    TEST_ASSERT_TRUE(x.raw_tx_len > 0U);
    ex.raw_len = 0U;
    ey.max_chunk = 0U;
    TEST_ASSERT_EQUAL_INT32(32, odx_arq_write(&y, m1, sizeof(m1)));
    TEST_ASSERT_EQUAL_INT32(32, odx_arq_write(&y, m1, sizeof(m1)));
    size_t o0[16], l0[16];
    TEST_ASSERT_EQUAL_UINT32(2U, (uint32_t)split_packets(ey.raw, ey.raw_len, o0, l0));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&x, ey.raw + o0[1], l0[1]));
    TEST_ASSERT_TRUE(x.ack_pending);
    ex.max_chunk = 0U;
    ex.raw_len = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_poll(&x, 600U));
    TEST_ASSERT_FALSE(x.ack_pending);
    TEST_ASSERT_TRUE(ex.raw_len >= 16U);

    ix.send_bytes = fail_io_send;
    x.raw_tx_len = 0U;
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_IO, odx_arq_write(&x, dummy, 8U));
}

static void test_brownout_reboot_colliding_epoch_and_karn_hol(void) {
    odx_arq_t a, b, b_new;
    arq_ep_t ea, eb, eb2;
    odx_pipe_io_t ia, ib, ib2;
    uint8_t s[12][512];
    init_arq_ep(&a, &ea, &ia, s[0], s[1], s[2], sizeof(s[2]), s[3], sizeof(s[3]), 8U, 16U, ODX_CRC32C, 0x1010U);
    init_arq_ep(&b, &eb, &ib, s[4], s[5], s[6], sizeof(s[6]), s[7], sizeof(s[7]), 8U, 16U, ODX_CRC32C, 0x2020U);

    uint8_t warm[6] = {1U, 2U, 3U, 4U, 5U, 6U};
    for (int i = 0; i < 6; ++i) {
        TEST_ASSERT_EQUAL_INT32(1, odx_arq_write(&a, &warm[i], 1U));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&b, ea.raw, ea.raw_len));
        ea.raw_len = 0U;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&a, eb.raw, eb.raw_len));
        eb.raw_len = 0U;
    }

    init_arq_ep(&b_new, &eb2, &ib2, s[8], s[9], s[10], sizeof(s[10]), s[11], sizeof(s[11]), 8U, 16U, ODX_CRC32C,
                0x3030U);
    const uint8_t stale[3] = {'O', 'L', 'D'};
    TEST_ASSERT_EQUAL_INT32(3, odx_arq_write(&a, stale, sizeof(stale)));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&b_new, ea.raw, ea.raw_len));
    ea.raw_len = 0U;
    TEST_ASSERT_EQUAL_UINT32(0U, (uint32_t)eb2.rx_len);
    TEST_ASSERT_TRUE(eb2.raw_len >= 16U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&a, eb2.raw, eb2.raw_len));
    eb2.raw_len = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&b_new, ea.raw, ea.raw_len));
    ea.raw_len = 0U;

    const uint8_t fresh[4] = {'N', 'E', 'W', '!'};
    TEST_ASSERT_EQUAL_INT32(4, odx_arq_write(&a, fresh, sizeof(fresh)));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&b_new, ea.raw, ea.raw_len));
    ea.raw_len = 0U;
    TEST_ASSERT_EQUAL_UINT32(sizeof(fresh), (uint32_t)eb2.rx_len);
    TEST_ASSERT_EQUAL_MEMORY(fresh, eb2.rx_stream, sizeof(fresh));

    uint8_t rst_raw[16];
    odx_le_write_u16(&rst_raw[0], ODX_ARQ_MAGIC);
    rst_raw[2] = (uint8_t)(ODX_ARQ_PKT_RST_SYN | (ODX_CRC32C << ODX_ARQ_CRC_SHIFT));
    rst_raw[3] = 0U;
    rst_raw[4] = 0U;
    rst_raw[5] = 0U;
    rst_raw[10] = 0U;
    odx_le_write_u16(&rst_raw[6], b_new.local_epoch_id);
    odx_le_write_u16(&rst_raw[8], 0U);
    rst_raw[11] = odx_crc8_fast(rst_raw, 11U);
    odx_le_write_u32(&rst_raw[12], odx_crc_compute(ODX_CRC32C, rst_raw, 12U));
    uint32_t prev_resets = a.stats.epoch_resets;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&a, rst_raw, sizeof(rst_raw)));
    TEST_ASSERT_EQUAL_UINT32(prev_resets + 1U, a.stats.epoch_resets);
    ea.raw_len = 0U;

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&b_new, ea.raw, ea.raw_len));
    ea.raw_len = 0U;
    eb2.raw_len = 0U;
    for (int i = 0; i < 4; ++i) {
        uint8_t v = (uint8_t)i;
        TEST_ASSERT_EQUAL_INT32(1, odx_arq_write(&a, &v, 1U));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&b_new, ea.raw, ea.raw_len));
        ea.raw_len = 0U;
        ea.now_ms += 20U;
        eb2.now_ms += 20U;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&a, eb2.raw, eb2.raw_len));
        eb2.raw_len = 0U;
    }
    uint32_t srtt_saved = a.stats.srtt_ms;
    uint8_t p0 = 0x11U, p1 = 0x22U;
    TEST_ASSERT_EQUAL_INT32(1, odx_arq_write(&a, &p0, 1U));
    ea.raw_len = 0U;
    ea.now_ms += 5U;
    TEST_ASSERT_EQUAL_INT32(1, odx_arq_write(&a, &p1, 1U));
    uint8_t pkt1_wire[64];
    size_t pkt1_len = ea.raw_len;
    memcpy(pkt1_wire, ea.raw, pkt1_len);
    ea.raw_len = 0U;
    ea.now_ms += a.stats.rto_ms + 5U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_poll(&a, ea.now_ms));
    ea.now_ms += 120U;
    eb2.now_ms = ea.now_ms;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&b_new, ea.raw, ea.raw_len));
    ea.raw_len = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&b_new, pkt1_wire, pkt1_len));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&a, eb2.raw, eb2.raw_len));
    TEST_ASSERT_EQUAL_UINT32(srtt_saved, a.stats.srtt_ms);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_config_validation_and_profiles);
    RUN_TEST(test_selective_repeat_sack_precision_and_wraparound);
    RUN_TEST(test_jacobson_karels_karn_backoff_abort_stall_and_epoch);
    RUN_TEST(test_wrap_custom_crc_partial_reset_and_fatal_err);
    RUN_TEST(test_brownout_reboot_colliding_epoch_and_karn_hol);
    return UNITY_END();
}
