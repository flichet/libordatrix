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

static void ra_rs_de(void *c, bool en) {
    (void)c;
    (void)en;
}

static odx_status_t ra_rs_tx(void *c, const uint8_t *d, uint16_t l) {
    (void)c;
    (void)d;
    (void)l;
    return ODX_OK;
}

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

void test_router_wrap_crc8_crc16_evict_and_guards(void) {
    ra_ctx_t ctx = {0};
    odx_router_t rtr;
    odx_router_cfg_t cfg = {0};
    odx_router_port_cfg_t pcfg[2] = {0};
    odx_router_port_t pobj[2];
    odx_router_route_t routes[2];
    uint8_t rx0[128], rx1[128];

    pcfg[0].channel_mode = ODX_CHANNEL_UNIFIED;
    pcfg[0].max_frame_size = 64U;
    pcfg[0].rx_buf = rx0;
    pcfg[0].rx_buf_cap = 128U;
    pcfg[0].send_bytes = ra_send;
    pcfg[1].channel_mode = ODX_CHANNEL_UNIFIED;
    pcfg[1].max_frame_size = 64U;
    pcfg[1].rx_buf = rx1;
    pcfg[1].rx_buf_cap = 128U;
    pcfg[1].send_bytes = ra_send;
    cfg.port_cfgs = pcfg;
    cfg.ports = pobj;
    cfg.port_count = 2U;
    cfg.routes = routes;
    cfg.route_cap = 2U;
    cfg.local_node_id = 1U;
    cfg.has_default_uplink = true;
    cfg.default_uplink_port = 1U;
    /* Wait: on_local_frame == NULL drops local frames -> test both NULL & non-NULL */
    cfg.on_local_frame = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_init(&rtr, &cfg));
    uint8_t fu[64];
    uint16_t lu = mk_f(ODX_CRC32C, ODX_MSG_HEARTBEAT, false, 10U, 0U, 1U, 4U, fu, sizeof(fu));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, fu, lu));
    uint16_t ll = mk_f(ODX_CRC32C, ODX_MSG_CMD_EXEC, true, 10U, 1U, 2U, 4U, fu, sizeof(fu));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, fu, ll));

    /* Clocked router with CRC8 and CRC16 wrapping right across 128B boundary (seg_a < body_len +
     * ++pos >= cap!) */
    cfg.on_local_frame = ra_local_rx;
    cfg.local_ctx = &ctx;
    cfg.now_ms = ra_tick;
    cfg.time_ctx = &ctx;
    cfg.rx_assembly_timeout_ms = 20U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_init(&rtr, &cfg));
    uint8_t pad[64], fc8[64], fc16[64], batch[160];
    uint16_t lp = mk_f(ODX_CRC32C, ODX_MSG_CMD_EXEC, true, 11U, 1U, 3U, 14U, pad, sizeof(pad)); /* 44B */
    TEST_ASSERT_EQUAL_UINT16(40U, mk_f(ODX_CRC8_FAST, ODX_MSG_CMD_EXEC, true, 12U, 1U, 4U, 13U, fc8, sizeof(fc8)));
    TEST_ASSERT_EQUAL_UINT16(40U, mk_f(ODX_CRC16_K4, ODX_MSG_CMD_EXEC, true, 13U, 1U, 5U, 12U, fc16, sizeof(fc16)));
    /* 44 + 44 = 88 -> l8(40B) lands at [88..128), body=39 at end! Shift by 1 -> [89..129) crosses
     * wrap for CRC8 */
    memcpy(batch, pad, lp);
    memcpy(batch + lp, pad, lp);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, batch, (size_t)(2U * lp)));
    uint8_t pad2[64];
    uint16_t lp2 = mk_f(ODX_CRC32C, ODX_MSG_CMD_EXEC, true, 14U, 1U, 6U, 11U, pad2, sizeof(pad2)); /* 41B */
    /* Wrap 2-seg CRC8 (39+1 bytes crossing 128) & 2-seg CRC16 */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_init(&rtr, &cfg));
    memcpy(batch, pad, 44U);
    memcpy(batch + 44U, pad, 44U);
    memcpy(batch + 88U, fc8, 39U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, batch, 127U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_router_feed_bytes(&rtr, 0U, fc8 + 39U, 1U)); /* body_len wrapped or crc at end */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_init(&rtr, &cfg));
    memcpy(batch, pad2, lp2);
    memcpy(batch + lp2, pad2, lp2);
    memcpy(batch + (2U * lp2), pad, 20U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, batch, (size_t)(2U * lp2) + 20U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, fc16, 40U));
    /* Stall timeout + reentrant ring overflow */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_init(&rtr, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, fc8, 2U));
    ctx.now_ms = 100U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, fc8, 2U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_feed_bytes(NULL, 0U, fc8, 2U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_feed_bytes(&rtr, 0U, NULL, 2U));
}

void test_rs485_and_arq_guard_matrices(void) {
    ra_ctx_t ctx = {0};
    odx_rs485_t rs;
    odx_rs485_cfg_t cfg;
    const odx_rs485_hw_t hw = {ra_rs_de, ra_rs_tx, ra_tick, NULL};
    uint8_t txq[128], rxraw[128];
    char tap[32];

    /* Systematic odx_rs485_init invalid-arg clauses */
    odx_rs485_cfg_init(&cfg);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_init(NULL, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_init(&rs, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_init(&rs, &cfg));
    odx_rs485_hw_t bad_hw = hw;
    bad_hw.uart_dma_tx_start = NULL;
    cfg.hw = &bad_hw;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_init(&rs, &cfg));
    cfg.hw = &hw;
    cfg.hw_ctx = &ctx;
    cfg.mode = ODX_RS485_MODE_RS485_SLAVE;
    cfg.local_node_id = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_init(&rs, &cfg));
    cfg.local_node_id = ODX_NODE_ID_BROADCAST;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_init(&rs, &cfg));
    cfg.local_node_id = 1U;
    cfg.mode = ODX_RS485_MODE_RS422_FULL_DUPLEX;
    cfg.channel_mode = (odx_channel_mode_t)0;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_init(&rs, &cfg));
    cfg.tx_queue_buf = txq;
    cfg.tx_queue_cap = sizeof(txq);
    cfg.rx_raw_buf = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_init(&rs, &cfg));
    cfg.rx_raw_buf = rxraw;
    cfg.rx_raw_cap = sizeof(rxraw);
    cfg.max_frame_size = 64U;
    cfg.tap_line_buf = tap;
    cfg.tap_line_cap = sizeof(tap);
    memset(&rs, 0, sizeof(rs));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_enqueue_frame(&rs, txq, 1U, ODX_RS485_PRIO_AUTO));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_on_uart_tc(&rs, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_get_stats(&rs, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_tap_flush(&rs));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&rs, &cfg));
    odx_rs485_stats_t rst;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_get_stats(&rs, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_get_stats(&rs, &rst));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_enqueue_frame(&rs, NULL, 1U, ODX_RS485_PRIO_AUTO));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_enqueue_frame(&rs, txq, 0U, ODX_RS485_PRIO_AUTO));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_rs485_feed_rx(&rs, NULL, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&rs, txq, 0U));

    /* Upper pipe mixed valid+bad frame returning off > 0 */
    const odx_pipe_io_t *up = odx_rs485_upper_pipe_io();
    uint8_t mixed[80];
    uint16_t lv = mk_f(ODX_CRC32C, ODX_MSG_HEARTBEAT, false, 1U, 0U, 1U, 0U, mixed, sizeof(mixed));
    mixed[lv] = 0xAAU;
    mixed[lv + 1U] = 0xBBU;
    TEST_ASSERT_EQUAL_INT32((int32_t)lv, up->send_bytes(&rs, mixed, (uint16_t)(lv + 2U)));
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_INVALID_ARG, up->send_bytes(&rs, NULL, 4U));

    /* ARQ init & API guard permutations + full-buffer BUFFER_TOO_SMALL */
    odx_arq_t arq;
    odx_arq_cfg_t acfg;
    uint8_t ts[4U * 48U], rxs[4U * 48U], arx[128], atx[64];
    odx_pipe_io_t raw = {ra_pipe, ra_tick, NULL};
    odx_arq_cfg_init(&acfg);
    acfg.raw_io = &raw;
    acfg.raw_io_ctx = &ctx;
    acfg.on_deliver_bytes = ra_deliv;
    acfg.window_size = 0U;
    acfg.slot_mtu = 48U;
    acfg.tx_slots_buf = ts;
    acfg.tx_slots_cap = sizeof(ts);
    acfg.rx_slots_buf = rxs;
    acfg.rx_slots_cap = sizeof(rxs);
    acfg.raw_rx_buf = arx;
    acfg.raw_rx_cap = sizeof(arx);
    acfg.raw_tx_buf = atx;
    acfg.raw_tx_cap = sizeof(atx);
    acfg.epoch_id = 0x1111U;
    acfg.crc_profile = ODX_CRC32C;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&arq, &acfg));
    acfg.window_size = 4U;
    acfg.crc_profile = (odx_crc_profile_t)99;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&arq, &acfg));
    acfg.crc_profile = ODX_CRC32C;
    acfg.raw_rx_buf = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&arq, &acfg));
    acfg.raw_rx_buf = arx;
    acfg.raw_tx_buf = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&arq, &acfg));
    acfg.raw_tx_buf = atx;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_init(&arq, &acfg));
    arq.raw_rx_parsing = true;
    arq.raw_rx_count = sizeof(arx);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_arq_feed_raw(&arq, mixed, 4U));
    arq.raw_rx_parsing = false;
    arq.raw_rx_count = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_poll(NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_send_reset(NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_get_stats(&arq, NULL));
}

void test_router_arq_tx_fail_dedup_and_init_errors(void) {
    ra_ctx_t ctx = {0};
    odx_router_t rtr;
    odx_router_cfg_t rcfg = {0};
    odx_router_port_cfg_t rpc[2] = {0};
    odx_router_port_t rp[2];
    odx_router_route_t rr[2];
    uint8_t rx0[128], rx1[128];
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_init(NULL, &rcfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_init(&rtr, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_init(&rtr, &rcfg));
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
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_add_static_route(NULL, 10U, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_add_static_route(&rtr, 0U, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_add_static_route(&rtr, 10U, 9U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_feed_bytes(&rtr, 9U, rx0, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_feed_bytes(&rtr, 0U, NULL, 1U));

    /* Feed addressed dst==0 (bad_frame), then duplicate frame twice (dedup drop!), then bad magic
     * bytes */
    uint8_t fr[96];
    uint16_t l0 = mk_f(ODX_CRC32C, ODX_MSG_CMD_EXEC, true, 5U, 0U, 10U, 4U, fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, fr, l0));
    uint16_t l1 = mk_f(ODX_CRC32C, ODX_MSG_CMD_EXEC, true, 5U, 99U, 11U, 4U, fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, fr, l1));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, fr, l1));
    TEST_ASSERT_TRUE(rtr.stats.frames_dropped_loop >= 1U);
    const uint8_t junk[4] = {0x11U, 0x22U, 0x33U, 0x44U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, junk, sizeof(junk)));

    /* ARQ init checks, feed_raw resync/overflow & pump_tx IO errors */
    odx_arq_t arq;
    odx_arq_cfg_t acfg;
    uint8_t ts[4U * 48U], rxs[4U * 48U], arx[128], atx[64];
    odx_pipe_io_t raw = {ra_pipe, ra_tick, NULL};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(NULL, NULL));
    odx_arq_cfg_init(&acfg);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&arq, &acfg));
    acfg.raw_io = &raw;
    acfg.raw_io_ctx = &ctx;
    acfg.on_deliver_bytes = ra_deliv;
    acfg.window_size = 4U;
    acfg.slot_mtu = 0U;
    acfg.tx_slots_buf = ts;
    acfg.tx_slots_cap = sizeof(ts);
    acfg.rx_slots_buf = rxs;
    acfg.rx_slots_cap = sizeof(rxs);
    acfg.raw_rx_buf = arx;
    acfg.raw_rx_cap = sizeof(arx);
    acfg.raw_tx_buf = atx;
    acfg.raw_tx_cap = sizeof(atx);
    acfg.epoch_id = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&arq, &acfg)); /* slot_mtu == 0 */
    acfg.slot_mtu = 48U;
    acfg.tx_slots_cap = 16U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&arq, &acfg));
    acfg.tx_slots_cap = sizeof(ts);
    acfg.raw_tx_cap = 16U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&arq, &acfg));
    acfg.raw_tx_cap = sizeof(atx);
    acfg.crc_profile = ODX_CRC32C;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_init(&arq, &acfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_feed_raw(&arq, NULL, 1U));
    /* Magic match + bad CRC8 header resync */
    uint8_t bad_aq[16] = {0x41U, 0x51U, ODX_ARQ_PKT_DATA, 0U, 0U, 0U, 0U, 0U, 1U, 0U, 0U, 0xFFU};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_feed_raw(&arq, bad_aq, sizeof(bad_aq)));
    /* rst_syn_pending under TX_BUSY vs IO error, plus deferred ACK IO error */
    ctx.rc = ODX_ERR_TX_BUSY;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_send_reset(&arq));
    ctx.rc = ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_arq_poll(&arq, 10U));
    arq.rst_syn_pending = false;
    arq.ack_pending = true;
    arq.ack_timer_armed = true;
    arq.ack_pending_since_ms = 0U;
    arq.cfg.ack_delay_ms = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_arq_poll(&arq, 20U));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_router_wrap_crc8_crc16_evict_and_guards);
    RUN_TEST(test_rs485_and_arq_guard_matrices);
    RUN_TEST(test_router_arq_tx_fail_dedup_and_init_errors);
    return UNITY_END();
}
