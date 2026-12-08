/* SPDX-License-Identifier: Apache-2.0 */
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ordatrix/odx_crc_stm32.h"
#include "ordatrix/ordatrix.h"
#include "stm32h7_mpu_dcache_lwip.h"

/* MCU Node DMA descriptors & 32B-aligned pool slots placed in D2 SRAM2 sections. */
static ODX_STM32H7_SECTION(".TxDecripSection") odx_stm32h7_dma_desc_t g_node_tx_desc[ODX_STM32H7_RING_COUNT];
static ODX_STM32H7_SECTION(".RxDecripSection") odx_stm32h7_dma_desc_t g_node_rx_desc[ODX_STM32H7_RING_COUNT];
static ODX_STM32H7_SECTION(".TxPoolSection") uint8_t g_node_tx_pool[ODX_STM32H7_RING_COUNT][ODX_STM32H7_POOL_SLOT_SZ];
static ODX_STM32H7_SECTION(".RxPoolSection") uint8_t g_node_rx_pool[ODX_STM32H7_RING_COUNT][ODX_STM32H7_POOL_SLOT_SZ];

typedef struct {
    odx_stm32h7_eth_ring_t *local_tx;
    odx_stm32h7_eth_ring_t *peer_rx;
    uint32_t now_ms;
} eth_port_ctx_t;

typedef struct {
    bool stream_seen;
    float stream_val;
    bool log_seen;
    bool param_cmd_done;
    odx_status_t param_cmd_st;
    bool exec_cmd_done;
    odx_status_t exec_cmd_st;
    int64_t cal_arg;
} eth_app_t;

static uint32_t eth_get_tick_ms(void *ctx) { return ((const eth_port_ctx_t *)ctx)->now_ms; }

static int32_t eth_send_dgram(void *ctx, const uint8_t *frame, uint16_t len) {
    eth_port_ctx_t *p = (eth_port_ctx_t *)ctx;
    return odx_stm32h7_eth_dma_deliver(p->local_tx, p->peer_rx, true, frame, len) ? (int32_t)len
                                                                                  : (int32_t)ODX_ERR_TX_BUSY;
}

static int32_t eth_send_pipe(void *ctx, const uint8_t *data, uint16_t len) {
    eth_port_ctx_t *p = (eth_port_ctx_t *)ctx;
    return odx_stm32h7_eth_dma_deliver(p->local_tx, p->peer_rx, false, data, len) ? (int32_t)len : 0;
}

static void eth_poll_rx_ring(odx_stm32h7_eth_ring_t *r, odx_link_t *link, uint32_t now_ms) {
    for (uint32_t i = 0U; i < ODX_STM32H7_RING_COUNT; ++i) {
        uint32_t idx = r->rx_tail;
        if (r->rx_desc[idx].own != 0U) { break; }
        uint16_t len = r->rx_desc[idx].len;
        bool is_dgram = (r->rx_desc[idx].is_dgram != 0U);
        odx_stm32h7_rx_pbuf_t *rp = odx_stm32h7_pbuf_alloc_rx(r, idx, len);
        if (rp != NULL) {
            odx_stm32h7_dcache_invalidate_aligned32(&r->stats, rp->payload, rp->len);
            if (is_dgram) {
                (void)odx_link_feed_dgram(link, rp->payload, rp->len, now_ms);
            } else {
                (void)odx_link_feed_bytes(link, rp->payload, (size_t)rp->len);
            }
            odx_stm32h7_pbuf_free_rx(rp);
        }
        r->rx_tail = (idx + 1U) % ODX_STM32H7_RING_COUNT;
    }
}

static void on_host_stream(void *ctx, uint16_t id, uint32_t tick_ms, const odx_link_val_t *val) {
    (void)tick_ms;
    eth_app_t *app = (eth_app_t *)ctx;
    if ((id == 10U) && (val != NULL) && (val->type == (uint8_t)ODX_VAL_F32)) {
        app->stream_seen = true;
        app->stream_val = val->v.f32;
    }
}

static void on_host_log(void *ctx, odx_log_level_t lvl, uint32_t tick_ms, const char *text) {
    (void)lvl;
    (void)tick_ms;
    eth_app_t *app = (eth_app_t *)ctx;
    if ((text != NULL) && (strcmp(text, "eth zerocopy ready") == 0)) { app->log_seen = true; }
}

static void on_param_done(void *ctx, const odx_cmd_result_t *res) {
    eth_app_t *app = (eth_app_t *)ctx;
    app->param_cmd_done = true;
    app->param_cmd_st = res->status;
}

static void on_exec_done(void *ctx, const odx_cmd_result_t *res) {
    eth_app_t *app = (eth_app_t *)ctx;
    app->exec_cmd_done = true;
    app->exec_cmd_st = res->status;
}

static odx_status_t on_calibrate(void *ctx, int64_t arg) {
    ((eth_app_t *)ctx)->cal_arg = arg;
    return ODX_OK;
}

static void pump_eth(odx_stm32h7_eth_ring_t *r_node, odx_stm32h7_eth_ring_t *r_host, eth_port_ctx_t *p_node,
                     eth_port_ctx_t *p_host, odx_link_t *node, odx_link_t *host, int steps) {
    for (int i = 0; i < steps; ++i) {
        eth_poll_rx_ring(r_host, host, p_host->now_ms);
        eth_poll_rx_ring(r_node, node, p_node->now_ms);
        (void)odx_link_poll(node, p_node->now_ms);
        (void)odx_link_poll(host, p_host->now_ms);
        p_node->now_ms += 1U;
        p_host->now_ms += 1U;
    }
}

int main(void) {
    odx_stm32_crc_ctx_t hw_crc;
#ifdef ODX_TARGET_STM32H7
    __HAL_RCC_CRC_CLK_ENABLE();
    odx_stm32_crc_init(&hw_crc, (odx_stm32_crc_regs_t *)CRC_BASE);
#else
    odx_stm32_crc_init(&hw_crc, NULL);
#endif
    odx_crc32c_stm32_bind_default(&hw_crc);

    static odx_stm32h7_dma_desc_t host_tx_desc[ODX_STM32H7_RING_COUNT];
    static odx_stm32h7_dma_desc_t host_rx_desc[ODX_STM32H7_RING_COUNT];
    static alignas(32) uint8_t host_tx_pool[ODX_STM32H7_RING_COUNT][ODX_STM32H7_POOL_SLOT_SZ];
    static alignas(32) uint8_t host_rx_pool[ODX_STM32H7_RING_COUNT][ODX_STM32H7_POOL_SLOT_SZ];

    static odx_stm32h7_eth_ring_t ring_node;
    static odx_stm32h7_eth_ring_t ring_host;
    odx_stm32h7_eth_ring_init(&ring_node, g_node_tx_desc, g_node_rx_desc, g_node_tx_pool, g_node_rx_pool);
    odx_stm32h7_eth_ring_init(&ring_host, host_tx_desc, host_rx_desc, host_tx_pool, host_rx_pool);

    eth_port_ctx_t p_node = {&ring_node, &ring_host, 10U};
    eth_port_ctx_t p_host = {&ring_host, &ring_node, 10U};
    eth_app_t app;
    memset(&app, 0, sizeof(app));

    const odx_dgram_io_t dgram_io = {eth_send_dgram, eth_get_tick_ms, odx_stm32_crc};
    const odx_pipe_io_t pipe_io = {eth_send_pipe, eth_get_tick_ms, odx_stm32_crc};

    static uint8_t n_dtx[ODX_DEFAULT_FRAME_SIZE];
    static uint8_t n_rx[ODX_SESSION_MIN_RX_BUF];
    static uint8_t n_tx[ODX_SESSION_MIN_TX_BUF];
    static odx_link_entry_t n_ent[8];
    static odx_link_rx_sample_t n_rxc[4];

    static uint8_t h_dtx[ODX_DEFAULT_FRAME_SIZE];
    static uint8_t h_rx[ODX_SESSION_MIN_RX_BUF];
    static uint8_t h_tx[ODX_SESSION_MIN_TX_BUF];
    static odx_link_entry_t h_ent[8];
    static odx_link_rx_sample_t h_rxc[4];

    odx_link_callbacks_t host_cbs;
    memset(&host_cbs, 0, sizeof(host_cbs));
    host_cbs.on_stream = on_host_stream;
    host_cbs.on_log = on_host_log;

    odx_link_cfg_t nc;
    odx_link_cfg_init(&nc, 1U, 0x7001U);
    nc.dgram_io = &dgram_io;
    nc.dgram_io_ctx = &p_node;
    nc.pipe_io = &pipe_io;
    nc.pipe_io_ctx = &p_node;
    nc.dgram_tx_buf = n_dtx;
    nc.dgram_tx_buf_cap = (uint16_t)sizeof(n_dtx);
    nc.pipe_rx_buf = n_rx;
    nc.pipe_rx_buf_cap = sizeof(n_rx);
    nc.pipe_tx_buf = n_tx;
    nc.pipe_tx_buf_cap = sizeof(n_tx);
    nc.entries = n_ent;
    nc.entries_cap = 8U;
    nc.rx_cache = n_rxc;
    nc.rx_cache_cap = 4U;
    nc.expected_node_id = 2U;

    odx_link_cfg_t hc;
    odx_link_cfg_init(&hc, 2U, 0x7002U);
    hc.dgram_io = &dgram_io;
    hc.dgram_io_ctx = &p_host;
    hc.pipe_io = &pipe_io;
    hc.pipe_io_ctx = &p_host;
    hc.dgram_tx_buf = h_dtx;
    hc.dgram_tx_buf_cap = (uint16_t)sizeof(h_dtx);
    hc.pipe_rx_buf = h_rx;
    hc.pipe_rx_buf_cap = sizeof(h_rx);
    hc.pipe_tx_buf = h_tx;
    hc.pipe_tx_buf_cap = sizeof(h_tx);
    hc.entries = h_ent;
    hc.entries_cap = 8U;
    hc.rx_cache = h_rxc;
    hc.rx_cache_cap = 4U;
    hc.callbacks = &host_cbs;
    hc.app_ctx = &app;
    hc.expected_node_id = 1U;

    odx_link_t node;
    odx_link_t host;
    float kp = 1.5F;
    float phase_v = 400.5F;

    if ((odx_link_init(&node, &nc) != ODX_OK) || (odx_link_init(&host, &hc) != ODX_OK) ||
        (odx_link_param_bind_f32(&node, 1U, "kp", &kp, 0.0F, 20.0F, ODX_ACCESS_RW_SBO) != ODX_OK) ||
        (odx_link_stream_bind_f32(&node, 10U, "phase_v", &phase_v, 0U) != ODX_OK) ||
        (odx_link_cmd_bind(&node, 20U, "calibrate", on_calibrate, &app, ODX_ACCESS_RW_SBO) != ODX_OK)) {
        odx_crc32c_stm32_bind_default(NULL);
        return 1;
    }

    if (odx_link_param_set_f32(&host, 1U, 8.5F, true, 500U, on_param_done, &app) != ODX_OK) {
        odx_crc32c_stm32_bind_default(NULL);
        return 1;
    }
    pump_eth(&ring_node, &ring_host, &p_node, &p_host, &node, &host, 8);

    if (odx_link_cmd_send(&host, 20U, 42, true, 500U, on_exec_done, &app) != ODX_OK) {
        odx_crc32c_stm32_bind_default(NULL);
        return 1;
    }
    pump_eth(&ring_node, &ring_host, &p_node, &p_host, &node, &host, 8);

    if ((odx_link_stream_f32(&node, 10U, 400.5F, p_node.now_ms) != ODX_OK) ||
        (odx_link_stream_flush(&node) != ODX_OK) ||
        (odx_link_log(&node, ODX_LOG_INFO, "eth zerocopy ready") != ODX_OK)) {
        odx_crc32c_stm32_bind_default(NULL);
        return 1;
    }
    pump_eth(&ring_node, &ring_host, &p_node, &p_host, &node, &host, 8);

    odx_crc32c_stm32_bind_default(NULL);

    bool ok_all = app.param_cmd_done && (app.param_cmd_st == ODX_OK) && app.exec_cmd_done &&
                  (app.exec_cmd_st == ODX_OK) && (app.cal_arg == 42) && (fabsf(kp - 8.5F) < 1e-4F) && app.stream_seen &&
                  (fabsf(app.stream_val - 400.5F) < 1e-4F) && app.log_seen && (hw_crc.hw_calls > 0U) &&
                  (ring_node.stats.mpu_configured) && (ring_node.stats.cache_cleans > 0U) &&
                  (ring_host.stats.cache_invalidates > 0U) && (ring_host.stats.pbuf_recycled > 0U);

    printf("stm32h7_eth_zerocopy: ok=%d hw_crc=%u cleans=%u inv=%u pbuf=%u\n", ok_all ? 1 : 0,
           (unsigned)hw_crc.hw_calls, (unsigned)ring_node.stats.cache_cleans,
           (unsigned)ring_host.stats.cache_invalidates, (unsigned)ring_host.stats.pbuf_recycled);

    return ok_all ? 0 : 1;
}
