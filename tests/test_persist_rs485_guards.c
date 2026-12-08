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
    uint8_t slots[2][512];
    size_t slot_lens[2];
    bool corrupt_verify;
    odx_status_t force_rw;
} p2_nv_t;

static odx_status_t p2_nv_read(void *c, uint8_t slot, uint32_t off, uint8_t *dst, size_t len) {
    p2_nv_t *nv = (p2_nv_t *)c;
    if (nv->force_rw != ODX_OK) { return nv->force_rw; }
    memcpy(dst, &nv->slots[slot][off], len);
    if (nv->corrupt_verify && (off == 0U)) { dst[0] ^= 0xFFU; }
    return ODX_OK;
}

static odx_status_t p2_nv_write(void *c, uint8_t slot, const uint8_t *src, size_t len) {
    p2_nv_t *nv = (p2_nv_t *)c;
    memcpy(nv->slots[slot], src, len);
    nv->slot_lens[slot] = len;
    return ODX_OK;
}

typedef struct {
    uint32_t now_ms;
    bool de;
    uint32_t frames;
    uint8_t tx[512];
    size_t tx_len;
    bool reinit_on_frame;
    bool feed_small_on_frame;
    odx_rs485_t *port;
    odx_rs485_cfg_t *reinit_cfg;
} rs2_ctx_t;

static void rs2_de(void *c, bool en) { ((rs2_ctx_t *)c)->de = en; }

static odx_status_t rs2_tx(void *c, const uint8_t *d, uint16_t len) {
    rs2_ctx_t *x = (rs2_ctx_t *)c;
    if ((x->tx_len + len) <= sizeof(x->tx)) {
        memcpy(x->tx + x->tx_len, d, len);
        x->tx_len += len;
    }
    return ODX_OK;
}

static uint32_t rs2_tick(void *c) { return ((rs2_ctx_t *)c)->now_ms; }

static void rs2_on_frame(void *c, const uint8_t *f, uint16_t len, const odx_hdr_t *h, uint16_t dst) {
    (void)f;
    (void)len;
    (void)h;
    (void)dst;
    rs2_ctx_t *x = (rs2_ctx_t *)c;
    x->frames++;
    if (x->feed_small_on_frame) {
        x->feed_small_on_frame = false;
        const uint8_t extra[4] = {0x11U, 0x22U, 0x33U, 0x44U};
        (void)odx_rs485_feed_rx(x->port, extra, sizeof(extra));
    } else if (x->reinit_on_frame) {
        x->reinit_on_frame = false;
        (void)odx_rs485_init(x->port, x->reinit_cfg);
    }
}

static uint16_t mk_u(odx_crc_profile_t cp, odx_msg_type_t tp, bool addr, uint16_t src, uint16_t dst, uint32_t seq,
                     const uint8_t *p, uint16_t plen, uint8_t *out, uint16_t cap) {
    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = ODX_PROTO_VERSION;
    h.msg_type = tp;
    h.flags = odx_flags_with_crc_profile(ODX_FLAG_NONE, cp);
    h.node_id = src;
    h.boot_id = 9U;
    h.seq_or_req_id = seq;
    h.payload_len = plen;
    uint16_t ol = 0U;
    if (addr) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK,
                                odx_frame_encode_addressed(ODX_CHANNEL_UNIFIED, cap, &h, dst, p, out, cap, &ol, NULL));
    } else {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, cap, &h, p, out, cap, &ol, NULL));
    }
    return ol;
}

void test_persist_all_scalar_types_limits_and_corruption(void) {
    p2_nv_t nv;
    memset(&nv, 0xFF, sizeof(nv));
    nv.corrupt_verify = false;
    nv.force_rw = ODX_OK;
    uint8_t scratch[512];
    const odx_persist_nv_io_t nvio = {p2_nv_read, p2_nv_write, NULL};
    odx_persist_cfg_t pcfg = {&nvio, &nv, scratch, sizeof(scratch), 0U};
    odx_persist_t pst;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_init(&pst, &pcfg));

    odx_link_t lnk;
    odx_link_cfg_t lcfg;
    odx_link_entry_t ents[10];
    odx_link_cfg_init(&lcfg, 1U, 2U);
    lcfg.entries = ents;
    lcfg.entries_cap = 10U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &lcfg));

    bool vb = true;
    int32_t vi32 = -5;
    uint32_t vu32 = 50U;
    int64_t vi64 = -100;
    uint64_t vu64 = 200U;
    float vf32 = 1.5f;
    double vf64 = 2.5;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_bool(&lnk, 100U, "b", &vb, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_i32(&lnk, 101U, "i32", &vi32, -10, 10, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_u32(&lnk, 102U, "u32", &vu32, 10U, 100U, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_i64(&lnk, 103U, "i64", &vi64, -200, 200, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_u64(&lnk, 104U, "u64", &vu64, 50U, 500U, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f32(&lnk, 105U, "f32", &vf32, -5.0f, 5.0f, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f64(&lnk, 106U, "f64", &vf64, -5.0, 5.0, ODX_RW));
    /* Unbound (bound_ptr == NULL) + RO + CMD entries */
    uint32_t vnb = 5U;
    odx_link_val_t lo = {ODX_VAL_U32, {.u32 = 1U}}, hi = {ODX_VAL_U32, {.u32 = 9U}};
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_link_param_bind_val(&lnk, 107U, "nb", ODX_VAL_U32, &vnb, true, &lo, &hi, ODX_RW));
    ents[7].bound_ptr = NULL;
    ents[7].storage.v.u32 = 5U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_u32(&lnk, 108U, "ro", &vu32, ODX_RO));

    /* Neither slot valid yet -> NOT_FOUND */
    odx_persist_report_t rep;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FOUND, odx_persist_load(&pst, &lnk, &rep));

    /* Save across both slots cleanly so both are valid, with gen(slot0) > gen(slot1) after 3rd save
     */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_save(&pst, &lnk));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_save(&pst, &lnk));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_save(&pst, &lnk));
    vb = false;
    vi32 = 0;
    vu32 = 20U;
    vi64 = 0;
    vu64 = 60U;
    vf32 = 0.0f;
    vf64 = 0.0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_load(&pst, &lnk, &rep));
    TEST_ASSERT_EQUAL_UINT16(8U, rep.restored_count);
    TEST_ASSERT_TRUE(vb);
    TEST_ASSERT_EQUAL_INT32(-5, vi32);

    /* Command handler load + invalid args */
    odx_persist_cmd_binding_t bind = {&pst, &lnk};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_cmd_handler(&bind, 1));
    bind.persist = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_persist_cmd_handler(&bind, 0));

    /* Tighten bounds after snapshot so load skips ALL out-of-range types + test verify failure +
     * cmd save */
    ents[1].min_val.v.i32 = 0;       /* -5 < 0 skipped */
    ents[2].max_val.v.u32 = 10U;     /* 50 > 10 skipped */
    ents[3].min_val.v.i64 = 0;       /* -100 < 0 skipped */
    ents[4].max_val.v.u64 = 100U;    /* 200 > 100 skipped */
    ents[5].max_val.v.f32 = 1.0f;    /* 1.5 > 1.0 skipped */
    ents[6].min_val.v.f64 = 3.0;     /* 2.5 < 3.0 skipped */
    ents[0].id = 199U;               /* missing ID -> find NULL */
    ents[7].val_type = ODX_VAL_BOOL; /* type mismatch */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_load(&pst, &lnk, &rep));
    TEST_ASSERT_EQUAL_UINT16(8U, rep.skipped_count);

    /* Non-finite F32/F64 save check + verify CRC failure + too-small slot rejection */
    ents[0].id = 100U;
    ents[1].min_val.v.i32 = -10;
    ents[2].max_val.v.u32 = 100U;
    ents[3].min_val.v.i64 = -200;
    ents[4].max_val.v.u64 = 500U;
    ents[5].max_val.v.f32 = 5.0f;
    ents[6].min_val.v.f64 = -5.0;
    ents[7].val_type = ODX_VAL_U32;
    vf32 = (float)NAN;
    TEST_ASSERT_TRUE(odx_persist_save(&pst, &lnk) != ODX_OK);
    vf32 = 1.5f;
    vf64 = 2.5;
    nv.corrupt_verify = true;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_CRC, odx_persist_save(&pst, &lnk));
    nv.corrupt_verify = false;
    pst.eff_slot_cap = ODX_PERSIST_MIN_SCRATCH;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TOO_LARGE, odx_persist_save(&pst, &lnk));
}

void test_rs485_slave_burst_echo_and_wrap_linearize(void) {
    odx_rs485_t p;
    odx_rs485_cfg_t cfg;
    rs2_ctx_t ctx = {0};
    ctx.port = &p;
    ctx.reinit_cfg = &cfg;
    const odx_rs485_hw_t hw = {rs2_de, rs2_tx, rs2_tick, NULL};
    uint8_t txq[256], rxraw[128], p12[12], f40[64], f64[80], mix[128];

    odx_rs485_cfg_init(&cfg);
    cfg.mode = ODX_RS485_MODE_RS485_SLAVE;
    cfg.local_node_id = 5U;
    cfg.hw = &hw;
    cfg.hw_ctx = &ctx;
    cfg.tx_queue_buf = txq;
    cfg.tx_queue_cap = sizeof(txq);
    cfg.rx_raw_buf = rxraw;
    cfg.rx_raw_cap = sizeof(rxraw);
    cfg.max_frame_size = 64U;
    cfg.echo_suppress = true;
    cfg.turnaround_delay_ms = 5U;
    cfg.inter_frame_guard_ms = 2U;
    cfg.max_piggyback_frames = 2U;
    cfg.max_grant_bytes = 90U;
    cfg.rx_assembly_timeout_ms = 20U;
    cfg.on_frame = rs2_on_frame;
    cfg.app_ctx = &ctx;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));

    /* Slave queues: unaddressed frame (sealed), wrong-master frame (skipped), 2 frames exceeding
     * max_grant_bytes */
    memset(p12, 0x31, sizeof(p12));
    uint16_t lu = mk_u(ODX_CRC32C, ODX_MSG_TELEMETRY_BATCH, false, 5U, 0U, 1U, p12, 12U, f40, sizeof(f40));
    uint16_t lf = mk_u(ODX_CRC32C, ODX_MSG_TELEMETRY_BATCH, true, 5U, 99U, 2U, p12, 12U, f64, sizeof(f64));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_enqueue_frame(&p, f64, lf, ODX_RS485_PRIO_TELEMETRY));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_enqueue_frame(&p, f40, lu, ODX_RS485_PRIO_TELEMETRY));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_enqueue_frame(&p, f40, lu, ODX_RS485_PRIO_TELEMETRY));
    /* Master 1 sends CMD_EXEC granting turnaround window */
    uint8_t mcmd[80];
    uint16_t lmc = mk_u(ODX_CRC32C, ODX_MSG_CMD_EXEC, true, 1U, 5U, 10U, p12, 4U, mcmd, sizeof(mcmd));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, mcmd, lmc));
    ctx.now_ms = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, ctx.now_ms)); /* still turnaround */
    ctx.now_ms = 10U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, ctx.now_ms)); /* pack_slave_burst fires! */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_on_uart_tc(&p, ctx.now_ms));
    /* Partial echo chunk then mismatch on 2nd byte */
    if (ctx.tx_len > 4U) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, ctx.tx, 3U));
        uint8_t bad_echo[4] = {0xAAU, 0xBBU, 0xCCU, 0xDDU};
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, bad_echo, sizeof(bad_echo)));
    }
    /* Echo mismatch at byte 2 (cursor==0) + echo_drain_pending timeout */
    ctx.tx_len = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, mcmd, lmc));
    ctx.now_ms = 20U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, ctx.now_ms));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_on_uart_tc(&p, ctx.now_ms));
    ctx.now_ms = 500U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_poll(&p, ctx.now_ms));

    /* Switch to RS422 full duplex with small rxraw=128 to hit buf_reverse linearize + reentrant
     * feed + upper pipe errors */
    odx_rs485_cfg_init(&cfg);
    cfg.mode = ODX_RS485_MODE_RS422_FULL_DUPLEX;
    cfg.local_node_id = 5U;
    cfg.hw = &hw;
    cfg.hw_ctx = &ctx;
    cfg.tx_queue_buf = txq;
    cfg.tx_queue_cap = sizeof(txq);
    cfg.rx_raw_buf = rxraw;
    cfg.rx_raw_cap = sizeof(rxraw);
    cfg.max_frame_size = 64U;
    cfg.rx_assembly_timeout_ms = 20U;
    cfg.on_frame = rs2_on_frame;
    cfg.app_ctx = &ctx;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    const odx_pipe_io_t *up = odx_rs485_upper_pipe_io();
    uint8_t bad_up[32];
    memset(bad_up, 0, sizeof(bad_up));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, up->send_bytes(&p, bad_up, 4U));
    bad_up[0] = 0x58U;
    bad_up[1] = 0x4FU;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_CRC, up->send_bytes(&p, bad_up, 30U));
    uint8_t dma[16];
    memset(dma, 0x41, sizeof(dma));
    p.dma_last_pos = 32U; /* hit dma_last_pos >= ring_cap reset */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_ingest_dma_ring(&p, dma, sizeof(dma), 0U));

    /* Advance rx_off to 80 (2x 40B frames), wrap 64B frame + 40B frame -> buf_reverse! */
    uint16_t l40 = mk_u(ODX_CRC32C, ODX_MSG_NACK, true, 1U, 5U, 1U, p12, 10U, f40, sizeof(f40));
    uint8_t bigp[34];
    memset(bigp, 0x77, sizeof(bigp));
    uint16_t l64 = mk_u(ODX_CRC32C, ODX_MSG_SCHEMA_RESP, true, 1U, 5U, 3U, bigp, 34U, f64, sizeof(f64));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, f40, l40));
    ctx.feed_small_on_frame = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, f40, l40));
    /* Clear leftover 4 bytes, align rx_off=80, wrap 64B + 40B */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, f40, l40));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, f40, l40));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, f64, 48U));
    memcpy(mix, f64 + 48U, (size_t)(l64 - 48U));
    memcpy(mix + (l64 - 48U), f40, l40);
    ctx.reinit_on_frame = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, mix, (size_t)(l64 - 48U) + l40));
}

static void mk_aq_pkt(uint8_t *dst, uint8_t pkt_type, odx_crc_profile_t prof, uint16_t epoch, uint16_t pay_len) {
    memset(dst, 0, 12U + pay_len + 4U);
    dst[0] = 0x41U;
    dst[1] = 0x51U;
    dst[2] = (uint8_t)((pkt_type & 0x03U) | (((uint8_t)prof & 0x03U) << 2U));
    odx_le_write_u16(&dst[6], epoch);
    odx_le_write_u16(&dst[8], pay_len);
    dst[11] = odx_crc8_fast(dst, 11U);
}

void test_rs485_aq_full_error_matrix_and_evict_after(void) {
    odx_rs485_t p;
    odx_rs485_cfg_t cfg;
    rs2_ctx_t ctx = {0};
    const odx_rs485_hw_t hw = {rs2_de, rs2_tx, rs2_tick, NULL};
    uint8_t txq[96], rxraw[128], raw1[8] = {1};
    odx_rs485_cfg_init(&cfg);
    cfg.mode = ODX_RS485_MODE_RS485_SLAVE;
    cfg.local_node_id = 5U;
    cfg.hw = &hw;
    cfg.hw_ctx = &ctx;
    cfg.tx_queue_buf = txq;
    cfg.tx_queue_cap = sizeof(txq);
    cfg.rx_raw_buf = rxraw;
    cfg.rx_raw_cap = sizeof(rxraw);
    cfg.max_frame_size = 64U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_enqueue_raw(&p, raw1, 4U, ODX_RS485_PRIO_CONTROL));

    /* Evict 1st of 2 telemetry frames while front holds DMA frame -> tests after < tx_queue_used */
    cfg.mode = ODX_RS485_MODE_RS485_MASTER;
    cfg.inter_frame_guard_ms = 5U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    uint8_t f36[64], p10[10] = {0};
    uint16_t l36 = mk_u(ODX_CRC32C, ODX_MSG_TELEMETRY_BATCH, false, 1U, 0U, 1U, p10, 10U, f36, sizeof(f36));
    uint16_t lc = mk_u(ODX_CRC32C, ODX_MSG_CMD_EXEC, false, 1U, 0U, 2U, p10, 4U, f36, sizeof(f36));
    uint8_t ft[64];
    (void)mk_u(ODX_CRC32C, ODX_MSG_TELEMETRY_BATCH, false, 1U, 0U, 3U, p10, 10U, ft, sizeof(ft));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_enqueue_frame(&p, ft, l36, ODX_RS485_PRIO_TELEMETRY));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_enqueue_frame(&p, ft, l36, ODX_RS485_PRIO_TELEMETRY));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_enqueue_frame(&p, ft, l36, ODX_RS485_PRIO_TELEMETRY));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_enqueue_frame(&p, f36, lc, ODX_RS485_PRIO_CONTROL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_on_uart_tc(&p, 50U));

    /* RS422 AQ packetizer: test off == 0 AND off == 20 for every validation exit */
    cfg.mode = ODX_RS485_MODE_RS422_FULL_DUPLEX;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    const odx_pipe_io_t *up = odx_rs485_upper_pipe_io();
    uint8_t buf[128];
    mk_aq_pkt(buf, 0U, ODX_CRC32C, 1U, 4U);
    TEST_ASSERT_EQUAL_INT32(20, up->send_bytes(&p, buf, 28U)); /* off=20, rem=8 < 12 */
    mk_aq_pkt(buf + 20U, 0U, ODX_CRC32C, 1U, 4U);
    buf[20] ^= 0xFFU;
    TEST_ASSERT_EQUAL_INT32(20, up->send_bytes(&p, buf, 40U)); /* off=20 bad magic */
    mk_aq_pkt(buf + 20U, 0U, ODX_CRC32C, 1U, 4U);
    buf[31] ^= 1U;
    TEST_ASSERT_EQUAL_INT32(20, up->send_bytes(&p, buf, 40U)); /* off=20 bad CRC */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    mk_aq_pkt(buf + 20U, 0U, ODX_CRC32C, 0U, 4U);
    TEST_ASSERT_EQUAL_INT32(20, up->send_bytes(&p, buf, 40U)); /* off=20 epoch=0 */
    mk_aq_pkt(buf + 20U, 1U, ODX_CRC32C, 1U, 4U);
    TEST_ASSERT_EQUAL_INT32(20, up->send_bytes(&p, buf, 40U)); /* off=20 !len_ok */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    mk_aq_pkt(buf + 20U, 0U, ODX_CRC32C, 1U, 60U);
    TEST_ASSERT_EQUAL_INT32(20, up->send_bytes(&p, buf, 40U)); /* off=20 > max_frame */
    mk_aq_pkt(buf + 20U, 0U, ODX_CRC32C, 1U, 12U);
    TEST_ASSERT_EQUAL_INT32(20, up->send_bytes(&p, buf, 36U)); /* off=20 > rem */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    mk_aq_pkt(buf, 0U, ODX_CRC32C, 1U, 4U);
    mk_aq_pkt(buf + 20U, 0U, ODX_CRC32C, 1U, 4U);
    TEST_ASSERT_EQUAL_INT32(20, up->send_bytes(&p, buf, 20U));
    TEST_ASSERT_EQUAL_INT32(40, up->send_bytes(&p, buf, 40U));
    TEST_ASSERT_EQUAL_INT32(20, up->send_bytes(&p, buf, 40U)); /* 1 ok + 1 TX_BUSY -> off=20 */
    TEST_ASSERT_EQUAL_INT32(0, up->send_bytes(&p, buf, 20U));  /* TX_BUSY at off==0 */
    mk_aq_pkt(buf, 0U, ODX_CRC32C, 0U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, up->send_bytes(&p, buf, 20U));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_persist_all_scalar_types_limits_and_corruption);
    RUN_TEST(test_rs485_slave_burst_echo_and_wrap_linearize);
    RUN_TEST(test_rs485_aq_full_error_matrix_and_evict_after);
    return UNITY_END();
}
