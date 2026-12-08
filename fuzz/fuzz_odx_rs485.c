/* SPDX-License-Identifier: Apache-2.0 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_rs485.h"

typedef struct {
    uint32_t now_ms;
    bool de;
    bool tx_busy;
} fuzz_rs485_hw_t;

static void fuzz_set_de(void *ctx, bool de_high) { ((fuzz_rs485_hw_t *)ctx)->de = de_high; }

static odx_status_t fuzz_dma_start(void *ctx, const uint8_t *data, uint16_t len) {
    (void)data;
    (void)len;
    fuzz_rs485_hw_t *h = (fuzz_rs485_hw_t *)ctx;
    if (h->tx_busy) { return ODX_ERR_TX_BUSY; }
    h->tx_busy = true;
    return ODX_OK;
}

static uint32_t fuzz_now_ms(void *ctx) { return ((const fuzz_rs485_hw_t *)ctx)->now_ms; }

static void fuzz_on_frame(void *ctx, const uint8_t *frame, uint16_t len, const odx_hdr_t *hdr, uint16_t dst_node_id) {
    (void)ctx;
    (void)hdr;
    (void)dst_node_id;
    volatile uint8_t sink = 0U;
    if ((frame != NULL) && (len > 0U)) { sink = frame[0] ^ frame[len - 1U]; }
    (void)sink;
}

static void fuzz_on_raw(void *ctx, const uint8_t *raw, size_t len) {
    (void)ctx;
    volatile uint8_t sink = 0U;
    if ((raw != NULL) && (len > 0U)) { sink = raw[0] ^ raw[len - 1U]; }
    (void)sink;
}

static void fuzz_on_text(void *ctx, const char *line, size_t len) {
    (void)ctx;
    volatile char sink = 0;
    if ((line != NULL) && (len > 0U)) { sink = line[0] ^ line[len - 1U]; }
    (void)sink;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if ((data == NULL) || (size < 2U)) { return 0; }

    uint8_t txq[1024], rxraw[512], dma_ring[256];
    char tap_buf[96];
    memset(dma_ring, 0, sizeof(dma_ring));

    fuzz_rs485_hw_t hctx = {1000U, false, false};
    odx_rs485_hw_t hw = {fuzz_set_de, fuzz_dma_start, fuzz_now_ms, NULL};
    odx_rs485_cfg_t cfg;
    odx_rs485_cfg_init(&cfg);
    uint8_t mode_sel = (uint8_t)(data[0] % 3U);
    cfg.mode = (mode_sel == 0U) ? ODX_RS485_MODE_RS422_FULL_DUPLEX
                                : ((mode_sel == 1U) ? ODX_RS485_MODE_RS485_MASTER : ODX_RS485_MODE_RS485_SLAVE);
    cfg.local_node_id = (cfg.mode == ODX_RS485_MODE_RS485_SLAVE) ? 2U : 10U;
    cfg.hw = &hw;
    cfg.hw_ctx = &hctx;
    cfg.on_frame = fuzz_on_frame;
    cfg.on_text_line = fuzz_on_text;
    if (cfg.mode == ODX_RS485_MODE_RS422_FULL_DUPLEX) { cfg.on_raw_rx = fuzz_on_raw; }
    cfg.tx_queue_buf = txq;
    cfg.tx_queue_cap = sizeof(txq);
    cfg.rx_raw_buf = rxraw;
    cfg.rx_raw_cap = sizeof(rxraw);
    cfg.tap_line_buf = tap_buf;
    cfg.tap_line_cap = sizeof(tap_buf);
    cfg.echo_suppress = (data[1] & 0x01U) != 0U;

    odx_rs485_t port;
    if (odx_rs485_init(&port, &cfg) != ODX_OK) { return 0; }

    size_t off = 2U;
    size_t dma_w = 0U;
    while (off < size) {
        uint8_t op = data[off++];
        uint8_t n = (op & 0x3FU);
        if (n == 0U) { n = 1U; }
        if ((off + n) > size) { n = (uint8_t)(size - off); }
        if ((op & 0xC0U) == 0x00U) {
            for (size_t i = 0U; i < n; ++i) {
                dma_ring[dma_w] = data[off + i];
                dma_w = (dma_w + 1U) % sizeof(dma_ring);
            }
            (void)odx_rs485_ingest_dma_ring(&port, dma_ring, sizeof(dma_ring), dma_w);
        } else if ((op & 0xC0U) == 0x40U) {
            (void)odx_rs485_feed_rx(&port, data + off, n);
        } else if ((op & 0xC0U) == 0x80U) {
            if ((op & 0x20U) != 0U) {
                (void)odx_rs485_enqueue_raw(&port, data + off, n, ODX_RS485_PRIO_AUTO);
            } else {
                (void)odx_rs485_enqueue_frame(&port, data + off, n, ODX_RS485_PRIO_AUTO);
            }
        } else {
            hctx.tx_busy = false;
            hctx.now_ms += n;
            (void)odx_rs485_on_uart_tc(&port, hctx.now_ms);
            (void)odx_rs485_poll(&port, hctx.now_ms);
        }
        off += n;
    }
    (void)odx_rs485_tap_flush(&port);
    hctx.tx_busy = false;
    (void)odx_rs485_on_uart_tc(&port, hctx.now_ms + 5U);
    (void)odx_rs485_poll(&port, hctx.now_ms + 600U);
    return 0;
}
