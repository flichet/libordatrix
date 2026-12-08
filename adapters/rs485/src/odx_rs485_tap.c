/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_rs485_internal.h"

#include <string.h>

odx_status_t odx_rs485_tap_flush(odx_rs485_t *port) {
    if ((port == NULL) || !port->initialized) { return ODX_ERR_INVALID_ARG; }
    if ((port->cfg.on_text_line != NULL) && (port->cfg.tap_line_buf != NULL) && (port->tap_line_len > 0U) &&
        port->tap_has_printable) {
        port->cfg.tap_line_buf[port->tap_line_len] = '\0';
        port->stats.tap_lines_rx++;
        port->cfg.on_text_line(port->cfg.app_ctx, port->cfg.tap_line_buf, port->tap_line_len);
    }
    port->tap_line_len = 0U;
    port->tap_has_printable = false;
    port->tap_esc_state = 0U;
    port->tap_esc_len = 0U;
    port->tap_utf8_need = 0U;
    port->tap_utf8_have = 0U;
    return ODX_OK;
}

static void odx_rs485_tap_append(odx_rs485_t *port, const uint8_t *bytes, size_t n, bool printable) {
    size_t cap = port->cfg.tap_line_cap;
    if (n >= cap) {
        port->stats.tap_overflow_drops++;
        return;
    }
    if ((port->tap_line_len + n) > (cap - 1U)) {
        port->stats.tap_overflow_drops++;
        (void)odx_rs485_tap_flush(port);
    }
    memcpy(port->cfg.tap_line_buf + port->tap_line_len, bytes, n);
    port->tap_line_len += n;
    if (printable) { port->tap_has_printable = true; }
}

static bool odx_rs485_utf8_cont_valid(uint8_t b0, uint8_t b1) {
    if ((b1 < 0x80U) || (b1 > 0xBFU)) { return false; }
    switch (b0) {
    case 0xE0U:
        return b1 >= 0xA0U;
    case 0xEDU:
        return b1 <= 0x9FU;
    case 0xF0U:
        return b1 >= 0x90U;
    case 0xF4U:
        return b1 <= 0x8FU;
    default:
        return true;
    }
}

static void odx_rs485_tap_esc_reset(odx_rs485_t *port) {
    port->tap_esc_state = 0U;
    port->tap_esc_len = 0U;
    port->stats.tap_ansi_stripped++;
}

static bool odx_rs485_tap_esc_start(odx_rs485_t *port, uint8_t b) {
    if ((b == (uint8_t)'[') || (b == (uint8_t)']')) {
        port->tap_esc_state = (b == (uint8_t)'[') ? 2U : 4U;
        port->tap_esc_len = 0U;
        return true;
    }
    odx_rs485_tap_esc_reset(port);
    return (b >= 0x40U) && (b <= 0x7EU);
}

static bool odx_rs485_tap_is_ctrl_non_ws(uint8_t b) {
    return (b < 0x20U) && (b != 0x1BU) && (b != (uint8_t)'\r') && (b != (uint8_t)'\n') && (b != (uint8_t)'\t');
}

static bool odx_rs485_tap_esc_csi(odx_rs485_t *port, uint8_t b) {
    if ((b >= 0x40U) && (b <= 0x7EU)) {
        odx_rs485_tap_esc_reset(port);
        return true;
    }
    port->tap_esc_len++;
    bool valid_param = (port->tap_esc_state == 2U) && (b >= 0x30U) && (b <= 0x3FU);
    bool valid_inter = (b >= 0x20U) && (b <= 0x2FU);
    if ((port->tap_esc_len <= 32U) && (valid_param || valid_inter)) {
        if (valid_inter) { port->tap_esc_state = 3U; }
        return true;
    }
    odx_rs485_tap_esc_reset(port);
    return odx_rs485_tap_is_ctrl_non_ws(b);
}

static bool odx_rs485_tap_esc_osc(odx_rs485_t *port, uint8_t b) {
    if ((b == 0x07U) || ((port->tap_esc_state == 5U) && (b == (uint8_t)'\\'))) {
        odx_rs485_tap_esc_reset(port);
        return true;
    }
    if ((b == 0x1BU) && (port->tap_esc_state == 4U)) {
        port->tap_esc_state = 5U;
        return true;
    }
    port->tap_esc_len++;
    if ((port->tap_esc_len <= 64U) && (b != (uint8_t)'\r') && (b != (uint8_t)'\n')) {
        port->tap_esc_state = 4U;
        return true;
    }
    odx_rs485_tap_esc_reset(port);
    return false;
}

static bool odx_rs485_tap_esc(odx_rs485_t *port, uint8_t b) {
    uint8_t st = port->tap_esc_state;
    if (st == 1U) { return odx_rs485_tap_esc_start(port, b); }
    if ((st == 2U) || (st == 3U)) { return odx_rs485_tap_esc_csi(port, b); }
    if ((st == 4U) || (st == 5U)) { return odx_rs485_tap_esc_osc(port, b); }
    return false;
}

static void odx_rs485_tap_enter_esc(odx_rs485_t *port) {
    if (port->tap_utf8_need > 0U) {
        port->tap_utf8_need = 0U;
        port->tap_utf8_have = 0U;
        port->stats.tap_ctrl_stripped++;
    }
    port->tap_esc_state = 1U;
    port->tap_esc_len = 0U;
}

static bool odx_rs485_tap_utf8_cont(odx_rs485_t *port, uint8_t b) {
    bool ok = (port->tap_utf8_have == 1U) ? odx_rs485_utf8_cont_valid(port->tap_utf8_buf[0], b)
                                          : ((b >= 0x80U) && (b <= 0xBFU));
    if (ok) {
        port->tap_utf8_buf[port->tap_utf8_have++] = b;
        if (port->tap_utf8_have == port->tap_utf8_need) {
            odx_rs485_tap_append(port, port->tap_utf8_buf, port->tap_utf8_need, true);
            port->tap_utf8_need = 0U;
            port->tap_utf8_have = 0U;
        }
        return true;
    }
    port->tap_utf8_need = 0U;
    port->tap_utf8_have = 0U;
    port->stats.tap_ctrl_stripped++;
    return false;
}

static void odx_rs485_tap_utf8_lead(odx_rs485_t *port, uint8_t b) {
    if (b >= 0xC2U) {
        if (b <= 0xDFU) {
            port->tap_utf8_need = 2U;
        } else if (b <= 0xEFU) {
            port->tap_utf8_need = 3U;
        } else if (b <= 0xF4U) {
            port->tap_utf8_need = 4U;
        } else {
            port->stats.tap_ctrl_stripped++;
            return;
        }
        port->tap_utf8_buf[0] = b;
        port->tap_utf8_have = 1U;
        return;
    }
    port->stats.tap_ctrl_stripped++;
}

static void odx_rs485_tap_ascii_or_utf8(odx_rs485_t *port, uint8_t b) {
    if ((b == (uint8_t)'\r') || (b == (uint8_t)'\n')) {
        (void)odx_rs485_tap_flush(port);
        return;
    }
    if ((b >= 0x20U) && (b <= 0x7EU)) {
        odx_rs485_tap_append(port, &b, 1U, true);
        return;
    }
    if (b == (uint8_t)'\t') {
        odx_rs485_tap_append(port, &b, 1U, false);
        return;
    }
    odx_rs485_tap_utf8_lead(port, b);
}

void odx_rs485_tap_byte(odx_rs485_t *port, uint8_t b) {
    if ((port->cfg.on_text_line == NULL) || (port->cfg.tap_line_buf == NULL) || (port->cfg.tap_line_cap < 2U)) {
        return;
    }
    if ((port->tap_esc_state != 0U) && odx_rs485_tap_esc(port, b)) { return; }
    if (b == 0x1BU) {
        odx_rs485_tap_enter_esc(port);
        return;
    }
    if ((port->tap_utf8_need > 0U) && odx_rs485_tap_utf8_cont(port, b)) { return; }
    odx_rs485_tap_ascii_or_utf8(port, b);
}
