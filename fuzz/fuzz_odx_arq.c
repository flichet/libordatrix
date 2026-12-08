/* SPDX-License-Identifier: Apache-2.0 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "ordatrix/odx_arq.h"

typedef struct {
    uint8_t max_chunk;
    uint32_t now_ms;
    odx_arq_t *arq;
} fuzz_arq_ctx_t;

static int32_t fuzz_raw_send(void *ctx, const uint8_t *data, uint16_t len) {
    const fuzz_arq_ctx_t *fc = (const fuzz_arq_ctx_t *)ctx;
    volatile uint8_t sink = 0U;
    if ((data != NULL) && (len > 0U)) { sink = data[0] ^ data[len - 1U]; }
    (void)sink;
    if (fc->max_chunk == 0U) { return 0; }
    return (len > fc->max_chunk) ? (int32_t)fc->max_chunk : (int32_t)len;
}

static uint32_t fuzz_tick_ms(void *ctx) { return ((const fuzz_arq_ctx_t *)ctx)->now_ms; }

static void fuzz_deliver(void *ctx, const uint8_t *data, size_t len) {
    fuzz_arq_ctx_t *fc = (fuzz_arq_ctx_t *)ctx;
    volatile uint8_t sink = 0U;
    if ((data != NULL) && (len > 0U)) { sink = data[0] ^ data[len - 1U]; }
    (void)sink;
    if ((fc->arq != NULL) && (len > 0U) && ((data[0] & 0x07U) == 0x07U)) { (void)odx_arq_write(fc->arq, data, 1U); }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if ((data == NULL) || (size < 4U)) { return 0; }

    uint8_t tx_slots[8 * 128];
    uint8_t rx_slots[8 * 128];
    uint8_t raw_rx[512];
    uint8_t raw_tx[256];
    fuzz_arq_ctx_t fctx;
    memset(&fctx, 0, sizeof(fctx));
    fctx.max_chunk = (uint8_t)((data[0] & 0x1FU) + 1U);
    fctx.now_ms = 100U;

    odx_pipe_io_t raw_io = {fuzz_raw_send, fuzz_tick_ms, NULL};
    odx_arq_cfg_t cfg;
    odx_arq_cfg_init(&cfg);
    cfg.raw_io = &raw_io;
    cfg.raw_io_ctx = &fctx;
    cfg.on_deliver_bytes = fuzz_deliver;
    cfg.app_ctx = &fctx;
    cfg.tx_slots_buf = tx_slots;
    cfg.tx_slots_cap = sizeof(tx_slots);
    cfg.rx_slots_buf = rx_slots;
    cfg.rx_slots_cap = sizeof(rx_slots);
    cfg.raw_rx_buf = raw_rx;
    cfg.raw_rx_cap = sizeof(raw_rx);
    cfg.raw_tx_buf = raw_tx;
    cfg.raw_tx_cap = sizeof(raw_tx);
    cfg.window_size = (uint8_t)(1U + (data[1] % ODX_ARQ_MAX_WINDOW));
    cfg.slot_mtu = 128U;
    cfg.crc_profile = (odx_crc_profile_t)(data[2] & 0x03U);
    cfg.boot_id = 0x51A2U;
    cfg.ack_delay_ms = (data[3] & 0x01U) ? 5U : 0U;

    odx_arq_t arq;
    if (odx_arq_init(&arq, &cfg) != ODX_OK) { return 0; }
    fctx.arq = &arq;

    size_t off = 4U;
    while (off < size) {
        uint8_t op = data[off++];
        size_t chunk = (size_t)((op & 0x3FU) + 1U);
        if ((off + chunk) > size) { chunk = size - off; }
        if ((op & 0xC0U) == 0x40U) {
            (void)odx_arq_write(&arq, data + off, (uint16_t)((chunk > 128U) ? 128U : chunk));
        } else if ((op & 0xC0U) == 0x80U) {
            fctx.now_ms += (uint32_t)((op & 0x3FU) + 1U) * 10U;
            (void)odx_arq_poll(&arq, fctx.now_ms);
        } else {
            (void)odx_arq_feed_raw(&arq, data + off, chunk);
        }
        off += chunk;
    }

    (void)odx_arq_send_reset(&arq);
    fctx.now_ms += 50U;
    (void)odx_arq_poll(&arq, fctx.now_ms);
    odx_arq_stats_t st;
    (void)odx_arq_get_stats(&arq, &st);
    return 0;
}
