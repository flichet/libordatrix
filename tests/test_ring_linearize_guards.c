/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"

#include <string.h>

#include "ordatrix/odx_arq.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_link.h"
#include "ordatrix/odx_router.h"
#include "ordatrix/odx_rs485.h"
#include "ordatrix/odx_session.h"
#include "ordatrix/odx_xfer.h"

void setUp(void) {}
void tearDown(void) {}

typedef struct {
    uint32_t now_ms;
    int32_t pipe_rc;
    int32_t dgram_rc;
    uint32_t errs;
    uint32_t frames;
    uint32_t deliv;
    odx_session_t *reinit_sess;
    odx_session_cfg_t *reinit_scfg;
    bool reinit_now;
    bool trigger_bad_reinit;
} g3_ctx_t;

static int32_t g3_pipe(void *c, const uint8_t *d, uint16_t l) {
    (void)d;
    g3_ctx_t *x = (g3_ctx_t *)c;
    return (x->pipe_rc < 0) ? x->pipe_rc : (int32_t)l;
}
static int32_t g3_dgram(void *c, const uint8_t *d, uint16_t l) {
    (void)d;
    g3_ctx_t *x = (g3_ctx_t *)c;
    return (x->dgram_rc < 0) ? x->dgram_rc : (int32_t)l;
}
static void g3_done(void *c, const odx_cmd_result_t *r) {
    (void)c;
    (void)r;
}
static uint32_t g3_tick(void *c) { return ((g3_ctx_t *)c)->now_ms; }
static odx_status_t g3_rtr_send(void *c, const uint8_t *f, size_t l) {
    (void)c;
    (void)f;
    (void)l;
    return ODX_OK;
}
static void g3_rs_de(void *c, bool en) {
    (void)c;
    (void)en;
}
static odx_status_t g3_rs_tx(void *c, const uint8_t *d, uint16_t l) {
    (void)c;
    (void)d;
    (void)l;
    return ODX_OK;
}
static void g3_deliv(void *c, const uint8_t *d, size_t l) {
    (void)d;
    ((g3_ctx_t *)c)->deliv += (uint32_t)l;
}
static void g3_rs_rx(void *c, const uint8_t *f, uint16_t l, const odx_hdr_t *h, uint16_t d) {
    (void)f;
    (void)l;
    (void)h;
    (void)d;
    ((g3_ctx_t *)c)->frames++;
}
static void g3_rtr_rx(void *c, uint8_t p, const odx_hdr_t *h, uint16_t d, const uint8_t *f, size_t l) {
    (void)p;
    (void)h;
    (void)d;
    (void)f;
    (void)l;
    ((g3_ctx_t *)c)->frames++;
}
static uint32_t g3_crc_sw(odx_crc_profile_t p, const void *d, size_t l) { return odx_crc_compute(p, d, l); }
static void g3_on_err(void *c, odx_status_t e, const odx_hdr_t *h) {
    (void)e;
    (void)h;
    ((g3_ctx_t *)c)->errs++;
}
static void g3_on_tel(void *c, const odx_hdr_t *h, const uint8_t *r, uint16_t rs) {
    (void)h;
    (void)r;
    (void)rs;
    g3_ctx_t *x = (g3_ctx_t *)c;
    x->frames++;
    if (x->reinit_now && (x->reinit_sess != NULL)) {
        x->reinit_now = false;
        (void)odx_session_init(x->reinit_sess, x->reinit_scfg);
    }
}

static uint16_t mk_hdr_f(odx_crc_profile_t crc, odx_msg_type_t tp, bool addr, uint16_t src, uint16_t dst, uint32_t seq,
                         uint16_t plen, uint8_t *out, uint16_t cap) {
    uint8_t pld[64];
    memset(pld, 0x3C, sizeof(pld));
    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = ODX_PROTO_VERSION;
    h.msg_type = tp;
    h.flags = odx_flags_with_crc_profile(ODX_FLAG_NONE, crc);
    h.node_id = src;
    h.boot_id = 0x55U;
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

void test_single_batch_linearize_buf_reverse_all_four_rings(void) {
    g3_ctx_t ctx = {0};
    uint8_t f40[64], f64[80], fz0[64], batch[256], tail[256];
    uint16_t l40 = mk_hdr_f(ODX_CRC32C, ODX_MSG_TELEMETRY_BATCH, false, 2U, 0U, 1U, 12U, f40, sizeof(f40));
    uint16_t l64 = mk_hdr_f(ODX_CRC32C, ODX_MSG_TELEMETRY_BATCH, false, 2U, 0U, 2U, 36U, f64, sizeof(f64));
    TEST_ASSERT_EQUAL_UINT16(40U, l40);
    TEST_ASSERT_EQUAL_UINT16(64U, l64);
    /* batch1 = [f40][f40][48B prefix of f64] (128B); tail1 = [16B rest of f64][f40][f40] (96B) */
    memcpy(batch, f40, 40U);
    memcpy(batch + 40U, f40, 40U);
    memcpy(batch + 80U, f64, 48U);
    memcpy(tail, f64 + 48U, 16U);
    memcpy(tail + 16U, f40, 40U);
    memcpy(tail + 56U, f40, 40U);

    /* 1. Session with custom CRC + zero-dst addressed frame + staged CRC + reinit abort */
    const odx_pipe_io_t pio = {g3_pipe, g3_tick, g3_crc_sw};
    odx_app_callbacks_t cbs = {0};
    cbs.on_telemetry = g3_on_tel;
    cbs.on_comm_error = g3_on_err;
    odx_session_t sess;
    odx_session_cfg_t scfg = {0};
    uint8_t srx[128], stx[128];
    scfg.io = &pio;
    scfg.io_ctx = &ctx;
    scfg.callbacks = &cbs;
    scfg.app_ctx = &ctx;
    scfg.rx_buf = srx;
    scfg.rx_buf_cap = sizeof(srx);
    scfg.tx_buf = stx;
    scfg.tx_buf_cap = sizeof(stx);
    scfg.node_id = 1U;
    scfg.expected_node_id = 2U;
    scfg.boot_id = 1U;
    scfg.max_frame_size = 64U;
    scfg.allow_dgram_frames = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&sess, &scfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&sess, batch, 128U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&sess, tail, 96U));
    uint16_t lz = mk_hdr_f(ODX_CRC32C, ODX_MSG_HEARTBEAT, true, 2U, 1U, 3U, 0U, fz0, sizeof(fz0));
    odx_le_write_u16(fz0 + ODX_HDR_SIZE, 0U);
    odx_le_write_u32(fz0 + ODX_HDR_SIZE + ODX_ADDR_SIZE, odx_crc32c(fz0, ODX_HDR_SIZE + ODX_ADDR_SIZE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&sess, fz0, lz));
    TEST_ASSERT_TRUE(sess.stats.frames_bad_node >= 1U);
    /* Also trigger seg_a < ODX_HDR_SIZE wrap (offset = 120: feed 3x 40B + 8B prefix, then rest) */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&sess, &scfg));
    uint8_t w128[128];
    memcpy(w128, f40, 40U);
    memcpy(w128 + 40U, f40, 40U);
    memcpy(w128 + 80U, f40, 40U);
    memcpy(w128 + 120U, f64, 8U);
    ctx.reinit_sess = &sess;
    ctx.reinit_scfg = &scfg;
    ctx.reinit_now = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&sess, w128, 128U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&sess, f64 + 8U, 56U));
    /* Test staged CRC commit on first non-HB frame + reinit stopping rx_parsing */
    sess.crc_neg_staged = true;
    sess.crc_neg_profile = (uint8_t)ODX_CRC8_FAST;
    ctx.reinit_now = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&sess, f40, 40U));

    /* 2. Router single-batch buf_reverse + seg_a < HDR wrap + 1B/2B CRC across wrap */
    uint8_t fa40[64], fa64[80];
    uint16_t la40 = mk_hdr_f(ODX_CRC32C, ODX_MSG_CMD_EXEC, true, 10U, 1U, 1U, 10U, fa40, sizeof(fa40));
    uint16_t la64 = mk_hdr_f(ODX_CRC32C, ODX_MSG_CMD_EXEC, true, 10U, 1U, 2U, 34U, fa64, sizeof(fa64));
    memcpy(batch, fa40, la40);
    memcpy(batch + 40U, fa40, la40);
    memcpy(batch + 80U, fa64, 48U);
    memcpy(tail, fa64 + 48U, (size_t)(la64 - 48U));
    memcpy(tail + 16U, fa40, la40);
    odx_router_t rtr;
    odx_router_cfg_t rcfg = {0};
    odx_router_port_cfg_t pcfg[2] = {0};
    odx_router_port_t pobj[2];
    odx_router_route_t rts[2];
    uint8_t rx0[128], rx1[128];
    pcfg[0].channel_mode = ODX_CHANNEL_UNIFIED;
    pcfg[0].max_frame_size = 64U;
    pcfg[0].rx_buf = rx0;
    pcfg[0].rx_buf_cap = 128U;
    pcfg[0].send_bytes = g3_rtr_send;
    pcfg[1].channel_mode = ODX_CHANNEL_UNIFIED;
    pcfg[1].max_frame_size = 64U;
    pcfg[1].rx_buf = rx1;
    pcfg[1].rx_buf_cap = 128U;
    pcfg[1].send_bytes = g3_rtr_send;
    rcfg.port_cfgs = pcfg;
    rcfg.ports = pobj;
    rcfg.port_count = 2U;
    rcfg.routes = rts;
    rcfg.route_cap = 2U;
    rcfg.local_node_id = 1U;
    rcfg.on_local_frame = g3_rtr_rx;
    rcfg.local_ctx = &ctx;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_init(&rtr, &rcfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, batch, 128U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, tail, 56U));
    memcpy(w128, fa40, 40U);
    memcpy(w128 + 40U, fa40, 40U);
    memcpy(w128 + 80U, fa40, 40U);
    memcpy(w128 + 120U, fa64, 8U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_init(&rtr, &rcfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, w128, 128U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, fa64 + 8U, 56U));

    /* 3. RS-485 single-batch wrap -> linearize! */
    odx_rs485_t rs;
    odx_rs485_cfg_t r4cfg;
    const odx_rs485_hw_t rhw = {g3_rs_de, g3_rs_tx, g3_tick, NULL};
    uint8_t rtx[128], rrx[128];
    odx_rs485_cfg_init(&r4cfg);
    r4cfg.mode = ODX_RS485_MODE_RS422_FULL_DUPLEX;
    r4cfg.local_node_id = 1U;
    r4cfg.hw = &rhw;
    r4cfg.hw_ctx = &ctx;
    r4cfg.tx_queue_buf = rtx;
    r4cfg.tx_queue_cap = 128U;
    r4cfg.rx_raw_buf = rrx;
    r4cfg.rx_raw_cap = 128U;
    r4cfg.max_frame_size = 64U;
    r4cfg.on_frame = g3_rs_rx;
    r4cfg.app_ctx = &ctx;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&rs, &r4cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&rs, batch, 128U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&rs, tail, 56U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&rs, &r4cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&rs, w128, 128U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&rs, fa64 + 8U, 56U));

    /* 4. ARQ single-batch buf_reverse + seg_a < HDR wrap */
    odx_arq_t arq;
    odx_arq_cfg_t acfg;
    uint8_t ts[4U * 48U], rxs[4U * 48U], arx[128], atx[64], aq0[48], aq2[64];
    odx_arq_cfg_init(&acfg);
    acfg.raw_io = &pio;
    acfg.raw_io_ctx = &ctx;
    acfg.on_deliver_bytes = g3_deliv;
    acfg.app_ctx = &ctx;
    acfg.tx_slots_buf = ts;
    acfg.tx_slots_cap = sizeof(ts);
    acfg.rx_slots_buf = rxs;
    acfg.rx_slots_cap = sizeof(rxs);
    acfg.raw_rx_buf = arx;
    acfg.raw_rx_cap = 128U;
    acfg.raw_tx_buf = atx;
    acfg.raw_tx_cap = 64U;
    acfg.window_size = 4U;
    acfg.slot_mtu = 48U;
    acfg.epoch_id = 0x1111U;
    acfg.crc_profile = ODX_CRC32C;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_init(&arq, &acfg));
    for (int i = 0; i < 2; ++i) {
        uint8_t *b = (i == 0) ? aq0 : aq2;
        uint16_t pl = (i == 0) ? 24U : 48U;
        memset(b, 0, ODX_ARQ_HDR_SIZE + pl + 4U);
        b[0] = 0x41U;
        b[1] = 0x51U;
        b[2] = (uint8_t)(ODX_ARQ_PKT_DATA | ((uint8_t)ODX_CRC32C << ODX_ARQ_CRC_SHIFT));
        b[3] = (uint8_t)i;
        odx_le_write_u16(&b[6], 0x2222U);
        odx_le_write_u16(&b[8], pl);
        b[11] = odx_crc8_fast(b, 11U);
        uint32_t c = odx_crc_compute(ODX_CRC32C, b, (size_t)ODX_ARQ_HDR_SIZE + pl);
        odx_le_write_u32(b + ODX_ARQ_HDR_SIZE + pl, c);
    }
    memcpy(batch, aq0, 40U);
    memcpy(batch + 40U, aq0, 40U);
    memcpy(batch + 80U, aq2, 48U);
    memcpy(tail, aq2 + 48U, 16U);
    memcpy(tail + 16U, aq0, 40U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&arq, batch, 128U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&arq, tail, 56U));
}

void test_link_ctrl_next_wait_hello_caps_and_single_buf_saturation(void) {
    g3_ctx_t ctx = {0};
    const odx_pipe_io_t pio = {g3_pipe, g3_tick, NULL};
    const odx_dgram_io_t dio = {g3_dgram, g3_tick, NULL};
    odx_link_t lnk;
    odx_link_cfg_t cfg;
    odx_link_entry_t ents[4];
    uint8_t ptx[256], prx[512], dtx[128], rxbuf[32];

    /* Unified pipe-only + tight pipe caps + periodic stream TX_BUSY/IO + 4 pending_singles +
     * next_wait timers */
    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.pipe_max_frame = 128U;
    cfg.pipe_io = &pio;
    cfg.pipe_io_ctx = &ctx;
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = 200U;
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = 300U;
    cfg.crc_profile = ODX_CRC16_K4;
    cfg.strict_hd6 = false;
    cfg.pipe_sbo_ttl_ms = 200U;
    cfg.pipe_hb_interval_ms = 50U;
    cfg.pipe_hb_timeout_ms = 25U;
    cfg.entries = ents;
    cfg.entries_cap = 4U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    uint32_t strm = 42U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex(&lnk, 100U, "s", 10U, 0U, ODX_RO, ODX_VAL_U32, &strm));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_buf_bind(&lnk, 101U, "b", rxbuf, sizeof(rxbuf), ODX_RW, NULL, NULL));

    /* Pipe-only periodic stream hitting TX_BUSY & IO -> note_congestion! */
    ctx.pipe_rc = ODX_ERR_TX_BUSY;
    (void)odx_link_poll(&lnk, 15U);
    ctx.pipe_rc = ODX_ERR_IO;
    (void)odx_link_poll(&lnk, 30U);
    ctx.pipe_rc = 0;

    /* Populate active timers to hit all branches of odx_link_next_wait */
    lnk.session.hb_waiting_ack = true;
    lnk.session.sbo_armed = true;
    lnk.session.sbo_armed_ms = 10U;
    lnk.session.sbo_ttl_ms = 100U;
    lnk.tx_xfer.active = true;
    lnk.tx_xfer.timeout_ms = 50U;
    lnk.pending_singles[0].active = true;
    lnk.pending_singles[0].timeout_ms = 40U;
    TEST_ASSERT_TRUE(odx_link_next_wait(&lnk, 20U) <= 50U);

    /* Saturate 4 pending_singles slots + send zero-len buf */
    lnk.tx_xfer.active = false;
    uint8_t tiny[4] = {1, 2, 3, 4};
    for (int i = 0; i < 4; ++i) {
        lnk.pending_singles[i].active = false;
    }
    for (int i = 0; i < 4; ++i) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&lnk, 101U, tiny, sizeof(tiny), 0U, g3_done, &ctx));
    }
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_send_buf(&lnk, 101U, tiny, 0U, 0U, g3_done, &ctx));

    /* Dgram-only link poll + dgram_tx_buf_cap hello clamp */
    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.dgram_io = &dio;
    cfg.dgram_io_ctx = &ctx;
    cfg.dgram_tx_buf = dtx;
    cfg.dgram_tx_buf_cap = sizeof(dtx);
    cfg.dgram_max_frame = 128U;
    cfg.dgram_watchdog_timeout_ms = 100U;
    cfg.dgram_flush_interval_ms = 20U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    (void)odx_link_next_wait(&lnk, 5U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 10U));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_single_batch_linearize_buf_reverse_all_four_rings);
    RUN_TEST(test_link_ctrl_next_wait_hello_caps_and_single_buf_saturation);
    return UNITY_END();
}
