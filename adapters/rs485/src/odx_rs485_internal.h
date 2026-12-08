/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ODX_RS485_INTERNAL_H
#define ODX_RS485_INTERNAL_H

#include <string.h>

#include "ordatrix/odx_rs485.h"

#define ODX_RS485_REC_HDR_SIZE 4U

odx_status_t odx_rs485_service_tx(odx_rs485_t *port, uint32_t now_ms);
void odx_rs485_tap_byte(odx_rs485_t *port, uint8_t b);

static inline uint32_t odx_rs485_now_ms(const odx_rs485_t *port, bool *out_has_clock) {
    if (port->cfg.hw->get_tick_ms != NULL) {
        *out_has_clock = true;
        return port->cfg.hw->get_tick_ms(port->cfg.hw_ctx);
    }
    if (port->has_poll_clock) {
        *out_has_clock = true;
        return port->last_poll_ms;
    }
    *out_has_clock = false;
    return 0U;
}

static inline uint32_t odx_rs485_eff_rx_timeout(const odx_rs485_t *port) {
    return (port->cfg.rx_assembly_timeout_ms > 0U) ? port->cfg.rx_assembly_timeout_ms : ODX_RS485_DEFAULT_RX_TIMEOUT_MS;
}

static inline void odx_rs485_set_de(odx_rs485_t *port, bool de_high) {
    if ((port->cfg.hw->set_de != NULL) && (port->de_asserted != de_high)) {
        port->cfg.hw->set_de(port->cfg.hw_ctx, de_high);
    }
    port->de_asserted = de_high;
}

static inline void odx_rs485_reclaim_front(odx_rs485_t *port) {
    port->echo_drain_pending = false;
    if (port->tx_front_len == 0U) { return; }
    if (port->tx_queue_used > 0U) {
        memmove(port->cfg.tx_queue_buf, port->cfg.tx_queue_buf + port->tx_front_len, port->tx_queue_used);
    }
    port->tx_front_len = 0U;
    port->echo_cursor = 0U;
}

static inline void odx_rs485_rx_drop(odx_rs485_t *port, size_t n) {
    if (n >= port->rx_count) {
        port->rx_count = 0U;
        port->rx_off = 0U;
        port->rx_has_byte_ms = false;
        return;
    }
    port->rx_count -= n;
    port->rx_off += n;
    if (port->rx_off >= port->cfg.rx_raw_cap) { port->rx_off -= port->cfg.rx_raw_cap; }
}

static inline void odx_rs485_buf_reverse(uint8_t *buf, size_t n) {
    for (size_t i = 0U, j = n; i + 1U < j; ++i) {
        --j;
        uint8_t tmp = buf[i];
        buf[i] = buf[j];
        buf[j] = tmp;
    }
}

static inline void odx_rs485_rx_linearize(odx_rs485_t *port, size_t seg_a) {
    size_t cap = port->cfg.rx_raw_cap;
    uint8_t *buf = port->cfg.rx_raw_buf;
    size_t seg_b = port->rx_count - seg_a;
    if (port->rx_count <= port->rx_off) {
        for (size_t i = seg_b; i > 0U; --i) {
            buf[seg_a + i - 1U] = buf[i - 1U];
        }
        memcpy(buf, buf + port->rx_off, seg_a);
        port->rx_off = 0U;
        return;
    }
    odx_rs485_buf_reverse(buf, port->rx_off);
    odx_rs485_buf_reverse(buf + port->rx_off, seg_a);
    odx_rs485_buf_reverse(buf, cap);
    port->rx_off = 0U;
}

static inline void odx_rs485_rx_peek(const odx_rs485_t *port, size_t rel, size_t n, uint8_t *out) {
    size_t cap = port->cfg.rx_raw_cap;
    size_t pos = port->rx_off + rel;
    if (pos >= cap) { pos -= cap; }
    for (size_t i = 0U; i < n; ++i) {
        out[i] = port->cfg.rx_raw_buf[pos];
        if (++pos >= cap) { pos = 0U; }
    }
}

static inline void odx_rs485_rx_append(odx_rs485_t *port, const uint8_t *data, size_t len, bool has_clk,
                                       uint32_t now_ms) {
    size_t tail = (port->rx_off + port->rx_count) % port->cfg.rx_raw_cap;
    size_t first = port->cfg.rx_raw_cap - tail;
    if (first > len) { first = len; }
    memcpy(port->cfg.rx_raw_buf + tail, data, first);
    if (len > first) { memcpy(port->cfg.rx_raw_buf, data + first, len - first); }
    port->rx_count += len;
    if (has_clk) {
        port->rx_has_byte_ms = true;
        port->rx_last_byte_ms = now_ms;
    }
}

#endif /* ODX_RS485_INTERNAL_H */
