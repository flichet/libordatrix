/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include <math.h>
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
    uint32_t tx_ok;
    int32_t force_tx_rc;
    uint32_t rx_deliv;
    uint32_t errs;
} a2_ctx_t;

static int32_t a2_raw_tx(void *c, const uint8_t *d, uint16_t len) {
    (void)d;
    a2_ctx_t *x = (a2_ctx_t *)c;
    if (x->force_tx_rc != 0) { return x->force_tx_rc; }
    x->tx_ok += len;
    return (int32_t)len;
}

static void a2_deliv(void *c, const uint8_t *d, size_t len) {
    (void)d;
    ((a2_ctx_t *)c)->rx_deliv += (uint32_t)len;
}

static void a2_err(void *c, odx_status_t st) {
    (void)st;
    ((a2_ctx_t *)c)->errs++;
}

static size_t mk_arq_pkt(odx_crc_profile_t prof, uint8_t flags_extra, uint8_t seq, uint8_t ack, uint8_t sack,
                         uint16_t epoch, uint8_t ptag, uint16_t plen, uint8_t *out) {
    memset(out, 0, ODX_ARQ_HDR_SIZE + plen + 4U);
    out[0] = 0x41U;
    out[1] = 0x51U;
    out[2] = (uint8_t)(flags_extra | ((uint8_t)prof << ODX_ARQ_CRC_SHIFT));
    out[3] = seq;
    out[4] = ack;
    out[5] = sack;
    odx_le_write_u16(&out[6], epoch);
    odx_le_write_u16(&out[8], plen);
    out[10] = ptag;
    out[11] = odx_crc8_fast(out, 11U);
    uint8_t csz = odx_crc_profile_size(prof);
    uint32_t c = odx_crc_compute(prof, out, (size_t)ODX_ARQ_HDR_SIZE + plen);
    if (csz == 1U) {
        out[ODX_ARQ_HDR_SIZE + plen] = (uint8_t)(c & 0xFFU);
    } else if (csz == 2U) {
        odx_le_write_u16(out + ODX_ARQ_HDR_SIZE + plen, (uint16_t)(c & 0xFFFFU));
    } else {
        odx_le_write_u32(out + ODX_ARQ_HDR_SIZE + plen, c);
    }
    return (size_t)ODX_ARQ_HDR_SIZE + plen + csz;
}

typedef struct {
    odx_status_t dma_rc;
    uint32_t foreign_or_rx;
    uint32_t tap_cnt;
} prs_ctx_t;

static void prs_de(void *c, bool en) {
    (void)c;
    (void)en;
}

static odx_status_t prs_dma(void *c, const uint8_t *d, uint16_t l) {
    (void)d;
    (void)l;
    return ((prs_ctx_t *)c)->dma_rc;
}

static uint32_t prs_tick(void *c) {
    (void)c;
    return 10U;
}

static void prs_rx_cb(void *c, const uint8_t *f, uint16_t l, const odx_hdr_t *h, uint16_t dst) {
    (void)f;
    (void)l;
    (void)h;
    (void)dst;
    ((prs_ctx_t *)c)->foreign_or_rx++;
}

static void prs_tap_cb(void *c, const char *ln, size_t l) {
    (void)ln;
    (void)l;
    ((prs_ctx_t *)c)->tap_cnt++;
}

static uint16_t prs_mk_addr(odx_msg_type_t tp, uint16_t src, uint16_t dst, uint8_t plen, uint8_t *out, uint16_t cap) {
    uint8_t p[80] = {0};
    odx_hdr_t h = {0};
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = ODX_PROTO_VERSION;
    h.msg_type = tp;
    h.node_id = src;
    h.boot_id = 1U;
    h.payload_len = plen;
    uint16_t fl = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode_addressed(ODX_CHANNEL_UNIFIED, cap, &h, dst, p, out, cap, &fl, NULL));
    return fl;
}

void test_arq_window_sack_fast_retx_crc16_and_rtr_stale(void) {
    odx_arq_t arq;
    odx_arq_cfg_t cfg;
    a2_ctx_t ctx = {0};
    const odx_pipe_io_t raw_no_tick = {a2_raw_tx, NULL, NULL};
    uint8_t tx_s[4U * 48U], rx_s[4U * 48U], rrx[128], rtx[64];

    odx_arq_cfg_init(&cfg);
    cfg.raw_io = &raw_no_tick;
    cfg.raw_io_ctx = &ctx;
    cfg.on_deliver_bytes = a2_deliv;
    cfg.on_error = a2_err;
    cfg.app_ctx = &ctx;
    cfg.tx_slots_buf = tx_s;
    cfg.tx_slots_cap = sizeof(tx_s);
    cfg.rx_slots_buf = rx_s;
    cfg.rx_slots_cap = sizeof(rx_s);
    cfg.raw_rx_buf = rrx;
    cfg.raw_rx_cap = sizeof(rrx);
    cfg.raw_tx_buf = rtx;
    cfg.raw_tx_cap = sizeof(rtx);
    cfg.window_size = 4U;
    cfg.slot_mtu = 48U;
    cfg.crc_profile = ODX_CRC16_K4;
    cfg.epoch_id = 0x2222U;
    cfg.min_rto_ms = 0U;
    cfg.max_rto_ms = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_init(&arq, &cfg));
    const odx_pipe_io_t *up = odx_arq_upper_pipe_io();
    uint8_t msg[32];
    memset(msg, 0x42, sizeof(msg));
    TEST_ASSERT_EQUAL_INT32(32, up->send_bytes(&arq, msg, 32U));
    TEST_ASSERT_EQUAL_INT32(32, up->send_bytes(&arq, msg, 32U));
    TEST_ASSERT_EQUAL_INT32(32, up->send_bytes(&arq, msg, 32U));
    /* SACK acknowledging seq 0 (adv=1) and bit1 -> seq 2 SACKed, triggering fast retransmit of seq
     * 1 */
    uint8_t ackp[32];
    size_t al = mk_arq_pkt(ODX_CRC16_K4, (uint8_t)(ODX_ARQ_PKT_ACK | ODX_ARQ_FLAG_ACK_VALID), 0U, 1U, 0x02U, 0x3333U,
                           (uint8_t)((0x2222U >> 8) ^ (0x2222U & 0xFFU)), 0U, ackp);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_poll(&arq, 15U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&arq, ackp, al));
    /* Trigger RST_SYN then RST_ACK_PENDING under TX_BUSY, then abort via timeout */
    size_t rl = mk_arq_pkt(ODX_CRC16_K4, ODX_ARQ_PKT_RST_SYN, 0U, 0U, 0U, 0x4444U, 0U, 0U, ackp);
    ctx.force_tx_rc = ODX_ERR_TX_BUSY;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&arq, ackp, rl));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_poll(&arq, 25U));
    ctx.force_tx_rc = 0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_poll(&arq, 30U));
    /* Stalled partial bytes in ARQ raw RX ring */
    const uint8_t partial_aq[3] = {0x41U, 0x51U, 0x00U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&arq, partial_aq, sizeof(partial_aq)));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_poll(&arq, 1000U));
    /* Wrap ODX_ARQ_HDR_SIZE split across 128B cap + max_retries abort */
    TEST_ASSERT_EQUAL_INT32(32, up->send_bytes(&arq, msg, 32U));
    for (uint32_t t = 2500U; t < 40000U; t += 2100U) {
        (void)odx_arq_poll(&arq, t);
    }
    TEST_ASSERT_TRUE(ctx.errs >= 1U);
}

void test_rs485_master_replies_kick_fail_slave_burst_and_upper_pipe(void) {
    prs_ctx_t ctx = {0};
    ctx.dma_rc = ODX_OK;
    const odx_rs485_hw_t hw = {prs_de, prs_dma, prs_tick, NULL};
    odx_rs485_t p;
    odx_rs485_cfg_t cfg;
    uint8_t txq[256], rxraw[128], fr[128];
    char tap[32];

    /* Master in WAIT_SLAVE receiving NACK, SCHEMA_RESP, CMD_PREPARE_ACK, foreign frame, echo drain,
     * DMA err */
    odx_rs485_cfg_init(&cfg);
    cfg.mode = ODX_RS485_MODE_RS485_MASTER;
    cfg.hw = &hw;
    cfg.hw_ctx = &ctx;
    cfg.local_node_id = 1U;
    cfg.max_frame_size = 64U;
    cfg.tx_queue_buf = txq;
    cfg.tx_queue_cap = sizeof(txq);
    cfg.rx_raw_buf = rxraw;
    cfg.rx_raw_cap = sizeof(rxraw);
    cfg.tap_line_buf = tap;
    cfg.tap_line_cap = sizeof(tap);
    cfg.on_frame = prs_rx_cb;
    cfg.on_text_line = prs_tap_cb;
    cfg.app_ctx = &ctx;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    uint16_t fl = prs_mk_addr(ODX_MSG_HEARTBEAT, 1U, 2U, 0U, fr, sizeof(fr));
    p.state = ODX_RS485_STATE_MASTER_WAIT_SLAVE;
    const odx_msg_type_t replies[4] = {ODX_MSG_NACK, ODX_MSG_SCHEMA_RESP, ODX_MSG_CMD_PREPARE_ACK, ODX_MSG_ACK};
    for (size_t i = 0U; i < 4U; ++i) {
        uint16_t rf = prs_mk_addr(replies[i], 2U, 1U, 0U, fr, sizeof(fr));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, fr, rf));
    }
    uint16_t ffor = prs_mk_addr(ODX_MSG_HEARTBEAT, 2U, 99U, 0U, fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, fr, ffor));
    TEST_ASSERT_TRUE(p.stats.frames_foreign_skipped >= 1U);

    /* Non-raw upper_send_pipe: short rem < 24, bad hdr, enqueue > max_frame, plus
     * echo_drain_pending timeout & kick fail */
    const odx_pipe_io_t *up = odx_rs485_upper_pipe_io();
    uint8_t bad_pipe[100];
    memset(bad_pipe, 0x11U, sizeof(bad_pipe));
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_BAD_LENGTH, up->send_bytes(&p, bad_pipe, 4U));
    TEST_ASSERT_TRUE(up->send_bytes(&p, bad_pipe, 30U) < 0);
    p.echo_drain_pending = true;
    p.echo_wait_ts_ms = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, 10U));
    ctx.dma_rc = ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_rs485_enqueue_frame(&p, fr, fl, ODX_RS485_PRIO_CONTROL));

    /* Slave burst edge cases: empty burst (foreign dst only), telemetry drop when full */
    ctx.dma_rc = ODX_OK;
    odx_rs485_cfg_init(&cfg);
    cfg.mode = ODX_RS485_MODE_RS485_SLAVE;
    cfg.hw = &hw;
    cfg.hw_ctx = &ctx;
    cfg.local_node_id = 2U;
    cfg.max_frame_size = 64U;
    cfg.tx_queue_buf = txq;
    cfg.tx_queue_cap = sizeof(txq);
    cfg.rx_raw_buf = rxraw;
    cfg.rx_raw_cap = sizeof(rxraw);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    uint16_t fdst99 = prs_mk_addr(ODX_MSG_HEARTBEAT, 2U, 99U, 0U, fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_enqueue_frame(&p, fr, fdst99, ODX_RS485_PRIO_TELEMETRY));
    /* Trigger grant from master id=1 -> burst only sees dst=99, returns packed==0 without DMA TX */
    uint16_t fm1 = prs_mk_addr(ODX_MSG_HEARTBEAT, 1U, 2U, 0U, fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, fr, fm1));
    /* Fill tx_queue with control frames then drop telemetry frames (tx_queue_drops_telem++) */
    for (int i = 0; i < 12; ++i) {
        (void)odx_rs485_enqueue_frame(&p, fr, fm1, ODX_RS485_PRIO_CONTROL);
    }
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_rs485_enqueue_frame(&p, fr, fm1, ODX_RS485_PRIO_TELEMETRY));
    TEST_ASSERT_TRUE(p.stats.tx_queue_drops_telem >= 1U);
}

void test_rs485_rs422_arq_send_pipe_errors(void) {
    prs_ctx_t ctx = {ODX_OK, 0U, 0U};
    static uint8_t txq[1024], rxraw[256];
    const odx_rs485_hw_t hw = {prs_de, prs_dma, prs_tick, NULL};
    odx_rs485_cfg_t cfg;
    odx_rs485_cfg_init(&cfg);
    cfg.mode = ODX_RS485_MODE_RS422_FULL_DUPLEX;
    cfg.hw = &hw;
    cfg.hw_ctx = &ctx;
    cfg.local_node_id = 1U;
    cfg.max_frame_size = 64U;
    cfg.tx_queue_buf = txq;
    cfg.tx_queue_cap = sizeof(txq);
    cfg.rx_raw_buf = rxraw;
    cfg.rx_raw_cap = sizeof(rxraw);
    odx_rs485_t p;
    memset(&p, 0, sizeof(p));

    const odx_pipe_io_t *up = odx_rs485_upper_pipe_io();
    uint8_t dummy[8] = {0x41U, 0x51U, 0U};
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_INVALID_ARG, up->send_bytes(NULL, dummy, 2U));
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_INVALID_ARG, up->send_bytes(&p, dummy, 2U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_INVALID_ARG, up->send_bytes(&p, NULL, 2U));

    /* Short ARQ header (< 12B) */
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_BAD_LENGTH, up->send_bytes(&p, dummy, 6U));

    /* Valid 1st ARQ packet followed by bad magic in 2nd packet -> returns offset of 1st */
    uint8_t pkt[128];
    size_t p1 = mk_arq_pkt(ODX_CRC32C, ODX_ARQ_PKT_DATA, 0U, 0U, 0U, 0x1234U, 0U, 4U, pkt);
    memcpy(pkt + p1, pkt, 12U);
    pkt[p1] = 0x99U;
    TEST_ASSERT_EQUAL_INT32((int32_t)p1, up->send_bytes(&p, pkt, (uint16_t)(p1 + 12U)));

    /* Single malformed ARQ packets: bad crc8, reserved flags, epoch==0, pkt_len > max_frame, trunc rem */
    pkt[11] ^= 0x55U;
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_BAD_CRC, up->send_bytes(&p, pkt, (uint16_t)p1));
    size_t p_res = mk_arq_pkt(ODX_CRC32C, 0x40U, 0U, 0U, 0U, 0x1234U, 0U, 4U, pkt);
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_BAD_LENGTH, up->send_bytes(&p, pkt, (uint16_t)p_res));
    size_t p_ep0 = mk_arq_pkt(ODX_CRC32C, ODX_ARQ_PKT_DATA, 0U, 0U, 0U, 0U, 0U, 4U, pkt);
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_BAD_LENGTH, up->send_bytes(&p, pkt, (uint16_t)p_ep0));
    size_t p_big = mk_arq_pkt(ODX_CRC32C, ODX_ARQ_PKT_DATA, 0U, 0U, 0U, 0x1234U, 0U, 80U, pkt);
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_MTU_EXCEEDED, up->send_bytes(&p, pkt, (uint16_t)p_big));
    size_t p_tr = mk_arq_pkt(ODX_CRC32C, ODX_ARQ_PKT_DATA, 0U, 0U, 0U, 0x1234U, 0U, 8U, pkt);
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_BAD_LENGTH, up->send_bytes(&p, pkt, (uint16_t)(p_tr - 1U)));

    /* Queue fill -> TX_BUSY partial accept */
    ctx.dma_rc = ODX_OK;
    for (int i = 0; i < 40; ++i) {
        if (up->send_bytes(&p, pkt, (uint16_t)p_tr) == (int32_t)ODX_ERR_TX_BUSY) { break; }
    }

    /* Non-ARQ pipe frame on RS422 valid & malformed, poll NULL, & RX byte timeout */
    odx_rs485_poll(NULL, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    uint8_t rf[96];
    uint16_t rfl = prs_mk_addr(ODX_MSG_HEARTBEAT, 1U, 2U, 4U, rf, sizeof(rf));
    TEST_ASSERT_EQUAL_INT32((int32_t)rfl, up->send_bytes(&p, rf, rfl));
    rf[rfl] = 0xAAU;
    TEST_ASSERT_EQUAL_INT32((int32_t)rfl, up->send_bytes(&p, rf, (uint16_t)(rfl + 1U)));

    /* RS485 RX idle byte timeout when rx_count > 0 && rx_has_byte_ms */
    cfg.mode = ODX_RS485_MODE_RS485_SLAVE;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    uint8_t partial[6] = {0x4FU, 0x58U, 0x01U, 0x01U, 0x00U, 0x00U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, partial, sizeof(partial)));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, 500U));
}

typedef struct {
    uint32_t raw_hits;
    odx_rs485_t *reinit_p;
    odx_rs485_cfg_t *reinit_cfg;
    bool do_reinit;
} rs_arq_rx_ctx_t;

static void rs_raw_rx_cb(void *c, const uint8_t *f, size_t l) {
    (void)f;
    (void)l;
    rs_arq_rx_ctx_t *x = (rs_arq_rx_ctx_t *)c;
    x->raw_hits++;
    if (x->do_reinit && (x->reinit_p != NULL)) {
        x->do_reinit = false;
        (void)odx_rs485_init(x->reinit_p, x->reinit_cfg);
    }
}

void test_rs422_rx_arq_crc_profiles_linearize_and_reinit(void) {
    static uint8_t txq[512], rxraw[64];
    rs_arq_rx_ctx_t rx_ctx = {0};
    prs_ctx_t pctx = {ODX_OK, 0U, 0U};
    const odx_rs485_hw_t hw = {prs_de, prs_dma, prs_tick, NULL};
    odx_rs485_cfg_t cfg;
    odx_rs485_cfg_init(&cfg);
    cfg.mode = ODX_RS485_MODE_RS422_FULL_DUPLEX;
    cfg.hw = &hw;
    cfg.hw_ctx = &pctx;
    cfg.local_node_id = 1U;
    cfg.max_frame_size = 64U;
    cfg.tx_queue_buf = txq;
    cfg.tx_queue_cap = sizeof(txq);
    cfg.rx_raw_buf = rxraw;
    cfg.rx_raw_cap = sizeof(rxraw);
    cfg.on_raw_rx = rs_raw_rx_cb;
    cfg.app_ctx = &rx_ctx;
    odx_rs485_t p;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    rx_ctx.reinit_p = &p;
    rx_ctx.reinit_cfg = &cfg;

    /* Incomplete 0x41, bad 2nd byte 0x99, incomplete < 12B, bad crc8 ARQ header */
    const uint8_t b41[1] = {0x41U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, b41, 1U));
    const uint8_t bad2[2] = {0x99U, 0x51U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, bad2, 2U));

    uint8_t pkt[64];
    size_t pl_bad = mk_arq_pkt(ODX_CRC8_FAST, ODX_ARQ_PKT_DATA, 0U, 0U, 0U, 0x1111U, 0U, 4U, pkt);
    pkt[11] ^= 0xFFU;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, pkt, 6U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, &pkt[6], (uint16_t)(pl_bad - 6U)));

    /* CRC8_FAST, CRC16_K4, CRC32C valid ARQ RX + bad CRC + wraparound linearize + reinit stop */
    const odx_crc_profile_t profs[3] = {ODX_CRC8_FAST, ODX_CRC16_K4, ODX_CRC32C};
    p.rx_off = sizeof(rxraw) - 5U;
    p.rx_count = 0U;
    for (int i = 0; i < 3; ++i) {
        size_t plen = mk_arq_pkt(profs[i], ODX_ARQ_PKT_DATA, (uint8_t)i, 0U, 0U, 0x2222U, 0U, 4U, pkt);
        pkt[plen - 1U] ^= 0x01U;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, pkt, (uint16_t)plen));
        plen = mk_arq_pkt(profs[i], ODX_ARQ_PKT_DATA, (uint8_t)i, 0U, 0U, 0x2222U, 0U, 4U, pkt);
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, pkt, (uint16_t)plen));
    }
    TEST_ASSERT_EQUAL_UINT32(3U, rx_ctx.raw_hits);
    TEST_ASSERT_TRUE(p.stats.crc_errors >= 3U);

    rx_ctx.do_reinit = true;
    size_t p_last = mk_arq_pkt(ODX_CRC32C, ODX_ARQ_PKT_DATA, 5U, 0U, 0U, 0x2222U, 0U, 4U, pkt);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, pkt, (uint16_t)p_last));
    TEST_ASSERT_EQUAL_UINT32(4U, rx_ctx.raw_hits);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_arq_window_sack_fast_retx_crc16_and_rtr_stale);
    RUN_TEST(test_rs485_master_replies_kick_fail_slave_burst_and_upper_pipe);
    RUN_TEST(test_rs485_rs422_arq_send_pipe_errors);
    RUN_TEST(test_rs422_rx_arq_crc_profiles_linearize_and_reinit);
    return UNITY_END();
}
