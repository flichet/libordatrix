/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_rs485_internal.h"

#include <string.h>

#include "ordatrix/odx_endian.h"

static bool odx_rs485_is_reply_frame(const odx_hdr_t *hdr) {
    if ((hdr->flags & ODX_FLAG_IS_RESPONSE) != 0U) { return true; }
    switch (hdr->msg_type) {
    case ODX_MSG_ACK:
    case ODX_MSG_NACK:
    case ODX_MSG_SCHEMA_RESP:
    case ODX_MSG_CMD_PREPARE_ACK:
        return true;
    default:
        return false;
    }
}

static void odx_rs485_note_master_reply(odx_rs485_t *port, const odx_hdr_t *hdr, uint16_t dst_node_id,
                                        uint32_t now_ms) {
    if ((port->state != ODX_RS485_STATE_MASTER_WAIT_SLAVE) || (hdr->node_id == port->cfg.local_node_id)) { return; }
    port->rx_reply_ms = now_ms;
    if (odx_rs485_is_reply_frame(hdr) || ((dst_node_id != 0U) && (dst_node_id == port->cfg.local_node_id))) {
        port->master_got_reply = true;
    }
}

static void odx_rs485_note_slave_grant(odx_rs485_t *port, const odx_hdr_t *hdr, uint16_t dst_node_id, uint32_t now_ms) {
    if ((port->cfg.local_node_id != 0U) && (dst_node_id == port->cfg.local_node_id) && (hdr->node_id != 0U) &&
        (hdr->node_id != port->cfg.local_node_id)) {
        port->grant_pending = true;
        port->grant_master_id = hdr->node_id;
        port->state_ts_ms = now_ms;
    }
}

static void odx_rs485_accept_frame(odx_rs485_t *port, const uint8_t *frame, uint16_t len, const odx_hdr_t *hdr,
                                   uint16_t dst_node_id, uint32_t now_ms) {
    (void)odx_rs485_tap_flush(port);
    port->stats.frames_rx++;
    bool foreign = (dst_node_id != 0U) && (dst_node_id != ODX_NODE_ID_BROADCAST) &&
                   (port->cfg.local_node_id != ODX_NODE_ID_ANY) && (dst_node_id != port->cfg.local_node_id);
    if (foreign) {
        port->stats.frames_foreign_skipped++;
        return;
    }
    if (port->cfg.mode == ODX_RS485_MODE_RS485_MASTER) {
        odx_rs485_note_master_reply(port, hdr, dst_node_id, now_ms);
    } else if (port->cfg.mode == ODX_RS485_MODE_RS485_SLAVE) {
        odx_rs485_note_slave_grant(port, hdr, dst_node_id, now_ms);
    }
    if (port->cfg.on_frame != NULL) { port->cfg.on_frame(port->cfg.app_ctx, frame, len, hdr, dst_node_id); }
}

static bool odx_rs485_verify_aq_crc(const uint8_t *frame, size_t body_len, odx_crc_profile_t prof, uint8_t crc_sz,
                                    odx_crc_fn_t cfn) {
    uint32_t calc = (cfn != NULL) ? cfn(prof, frame, body_len) : odx_crc_compute(prof, frame, body_len);
    const uint8_t *tail = frame + body_len;
    if (crc_sz == 1U) { return (uint8_t)(calc & 0xFFU) == tail[0]; }
    if (crc_sz == 2U) { return (uint16_t)(calc & 0xFFFFU) == odx_le_read_u16(tail); }
    return (crc_sz == 4U) && (calc == odx_le_read_u32(tail));
}

static bool odx_rs485_decode_aq_hdr(const odx_rs485_t *port, odx_crc_profile_t *out_prof, uint8_t *out_crc_sz,
                                    uint16_t *out_pay_len, uint32_t *out_total) {
    uint8_t araw[12];
    odx_rs485_rx_peek(port, 0U, 12U, araw);
    uint8_t flags = araw[2];
    uint8_t pkt_type = (uint8_t)(flags & 0x03U);
    odx_crc_profile_t prof = (odx_crc_profile_t)((flags >> 2U) & 0x03U);
    uint8_t crc_sz = odx_crc_profile_size(prof);
    uint16_t epoch_id = odx_le_read_u16(&araw[6]);
    uint16_t pay_len = odx_le_read_u16(&araw[8]);
    uint32_t total = 12U + (uint32_t)pay_len + (uint32_t)crc_sz;
    bool len_ok = (pkt_type == 0U) ? (pay_len >= 1U) : (pay_len == 0U);
    bool hdr_ok = ((flags & 0xC0U) == 0U) && (epoch_id != 0U) && (crc_sz != 0U) && len_ok &&
                  (total <= (uint32_t)port->eff_max_frame) && (odx_crc8_fast(araw, 11U) == araw[11]);
    if (!hdr_ok) { return false; }
    *out_prof = prof;
    *out_crc_sz = crc_sz;
    *out_pay_len = pay_len;
    *out_total = total;
    return true;
}

/* Returns: 1 = consumed/advanced (continue loop), 0 = incomplete frame (break), -1 = stopped. */
static int odx_rs485_try_parse_aq(odx_rs485_t *port, odx_crc_fn_t cfn) {
    if (port->rx_count < 2U) { return 0; }
    uint8_t b1 = 0U;
    odx_rs485_rx_peek(port, 1U, 1U, &b1);
    if (b1 != 0x51U) {
        odx_rs485_tap_byte(port, 0x41U);
        odx_rs485_rx_drop(port, 1U);
        return 1;
    }
    if (port->rx_count < 12U) { return 0; }
    odx_crc_profile_t prof = ODX_CRC32C;
    uint8_t crc_sz = 0U;
    uint16_t pay_len = 0U;
    uint32_t total = 0U;
    if (!odx_rs485_decode_aq_hdr(port, &prof, &crc_sz, &pay_len, &total)) {
        odx_rs485_tap_byte(port, 0x41U);
        odx_rs485_rx_drop(port, 1U);
        return 1;
    }
    if (port->rx_count < total) { return 0; }
    size_t seg_a = port->cfg.rx_raw_cap - port->rx_off;
    if (seg_a > port->rx_count) { seg_a = port->rx_count; }
    if (seg_a < total) { odx_rs485_rx_linearize(port, seg_a); }
    const uint8_t *frame_ptr = port->cfg.rx_raw_buf + port->rx_off;
    if (!odx_rs485_verify_aq_crc(frame_ptr, 12U + (size_t)pay_len, prof, crc_sz, cfn)) {
        port->stats.crc_errors++;
        odx_rs485_rx_drop(port, 1U);
        return 1;
    }
    (void)odx_rs485_tap_flush(port);
    port->cfg.on_raw_rx(port->cfg.app_ctx, frame_ptr, (uint16_t)total);
    if (!port->rx_parsing) { return -1; }
    odx_rs485_rx_drop(port, total);
    return 1;
}

static bool odx_rs485_decode_ox_hdr(const odx_rs485_t *port, uint32_t *out_total_len) {
    uint8_t hraw[ODX_HDR_SIZE];
    odx_rs485_rx_peek(port, 0U, ODX_HDR_SIZE, hraw);
    odx_hdr_t hdr;
    if ((odx_hdr_decode(hraw, &hdr) != ODX_OK) ||
        (odx_frame_validate_header(&hdr, port->eff_channel_mode, port->eff_max_frame) != ODX_OK)) {
        return false;
    }
    *out_total_len = odx_hdr_total_frame_len(&hdr);
    return true;
}

/* Returns: 1 = consumed/advanced (continue loop), 0 = incomplete frame (break), -1 = stopped. */
static int odx_rs485_try_parse_ox(odx_rs485_t *port, odx_crc_fn_t cfn, uint32_t now_ms) {
    if (port->rx_count < 2U) { return 0; }
    uint8_t b1 = 0U;
    odx_rs485_rx_peek(port, 1U, 1U, &b1);
    if (b1 != 0x58U) {
        odx_rs485_tap_byte(port, 0x4FU);
        odx_rs485_rx_drop(port, 1U);
        return 1;
    }
    if (port->rx_count < ODX_HDR_SIZE) { return 0; }
    uint32_t total_len = 0U;
    if (!odx_rs485_decode_ox_hdr(port, &total_len)) {
        odx_rs485_tap_byte(port, 0x4FU);
        odx_rs485_rx_drop(port, 1U);
        return 1;
    }
    if (port->rx_count < total_len) { return 0; }
    size_t seg_a = port->cfg.rx_raw_cap - port->rx_off;
    if (seg_a > port->rx_count) { seg_a = port->rx_count; }
    if (seg_a < total_len) { odx_rs485_rx_linearize(port, seg_a); }
    const uint8_t *frame_ptr = port->cfg.rx_raw_buf + port->rx_off;
    odx_hdr_t vhdr;
    uint16_t dst_node_id = 0U;
    const uint8_t *payload = NULL;
    if (odx_frame_validate_addressed(port->eff_channel_mode, port->eff_max_frame, frame_ptr, (uint16_t)total_len, &vhdr,
                                     &dst_node_id, &payload, cfn) != ODX_OK) {
        port->stats.crc_errors++;
        odx_rs485_rx_drop(port, 1U);
        return 1;
    }
    odx_rs485_accept_frame(port, frame_ptr, (uint16_t)total_len, &vhdr, dst_node_id, now_ms);
    if (!port->rx_parsing) { return -1; }
    odx_rs485_rx_drop(port, total_len);
    return 1;
}

static int odx_rs485_step_raw_byte(odx_rs485_t *port, odx_crc_fn_t cfn, bool allow_aq, uint8_t b0, uint32_t now_ms) {
    if (allow_aq && (b0 == 0x41U)) { return odx_rs485_try_parse_aq(port, cfn); }
    if (b0 == 0x4FU) { return odx_rs485_try_parse_ox(port, cfn, now_ms); }
    odx_rs485_tap_byte(port, b0);
    odx_rs485_rx_drop(port, 1U);
    return 1;
}

static void odx_rs485_parse_raw(odx_rs485_t *port, uint32_t now_ms) {
    odx_crc_fn_t cfn = port->cfg.hw->crc;
    bool allow_aq = (port->cfg.mode == ODX_RS485_MODE_RS422_FULL_DUPLEX) && !port->cfg.raw_stream_mode &&
                    (port->cfg.on_raw_rx != NULL);
    while (port->rx_parsing && (port->rx_count > 0U)) {
        int r = odx_rs485_step_raw_byte(port, cfn, allow_aq, port->cfg.rx_raw_buf[port->rx_off], now_ms);
        if (r < 0) { return; }
        if (r == 0) { break; }
    }
}

static bool odx_rs485_rx_frame_in_progress(const odx_rs485_t *port) {
    return (port->rx_count > 0U) && (port->cfg.rx_raw_buf[port->rx_off] == 0x4FU);
}

static void odx_rs485_advance_post_rx(odx_rs485_t *port, uint32_t now_ms) {
    if (port->ingest_defer_post) { return; }
    if ((port->cfg.mode == ODX_RS485_MODE_RS485_MASTER) && (port->state == ODX_RS485_STATE_MASTER_WAIT_SLAVE) &&
        port->master_got_reply && !odx_rs485_rx_frame_in_progress(port)) {
        if ((uint32_t)(now_ms - port->rx_reply_ms) >= port->cfg.inter_frame_guard_ms) {
            port->state = ODX_RS485_STATE_RX_LISTEN;
            port->master_got_reply = false;
        }
    }
    (void)odx_rs485_service_tx(port, now_ms);
}

static bool odx_rs485_echo_prefix_matches(const odx_rs485_t *port, const uint8_t *data, size_t check_len) {
    for (size_t k = 0U; k < check_len; ++k) {
        if (data[k] != port->cfg.tx_queue_buf[k]) { return false; }
    }
    return true;
}

static size_t odx_rs485_strip_echo(odx_rs485_t *port, const uint8_t *data, size_t len) {
    if (!port->cfg.echo_suppress || (port->echo_cursor >= port->tx_front_len)) { return 0U; }
    size_t rem = port->tx_front_len - port->echo_cursor;
    size_t check_len = (len < rem) ? len : rem;
    if ((port->echo_cursor == 0U) && !odx_rs485_echo_prefix_matches(port, data, check_len)) {
        port->echo_cursor = port->tx_front_len;
        port->echo_drain_pending = false;
        if (!port->tx_dma_active) { odx_rs485_reclaim_front(port); }
        return 0U;
    }
    size_t i = 0U;
    while ((i < len) && (port->echo_cursor < port->tx_front_len)) {
        if (data[i] != port->cfg.tx_queue_buf[port->echo_cursor]) {
            port->echo_cursor = port->tx_front_len;
            port->echo_drain_pending = false;
            break;
        }
        port->echo_cursor++;
        port->stats.echo_bytes_suppressed++;
        i++;
    }
    return i;
}

static odx_status_t odx_rs485_ingest_framed_rx(odx_rs485_t *port, const uint8_t *data, size_t len, bool has_clk,
                                               uint32_t now_ms) {
    if (port->rx_parsing) {
        if ((port->rx_count + len) > port->cfg.rx_raw_cap) { return ODX_ERR_BUFFER_TOO_SMALL; }
        odx_rs485_rx_append(port, data, len, has_clk, now_ms);
        return ODX_OK;
    }
    size_t off = 0U;
    port->rx_parsing = true;
    while (off < len) {
        size_t room = port->cfg.rx_raw_cap - port->rx_count;
        size_t take = ((len - off) > room) ? room : (len - off);
        odx_rs485_rx_append(port, data + off, take, has_clk, now_ms);
        off += take;
        odx_rs485_parse_raw(port, now_ms);
        if (!port->rx_parsing) { return ODX_OK; }
    }
    port->rx_parsing = false;
    odx_rs485_advance_post_rx(port, now_ms);
    return ODX_OK;
}

static odx_status_t odx_rs485_feed_post_strip(odx_rs485_t *port, const uint8_t *data, size_t len, bool has_clk,
                                              uint32_t now_ms) {
    if (len == 0U) {
        if (!port->rx_parsing && !port->ingest_defer_post) { odx_rs485_advance_post_rx(port, now_ms); }
        return ODX_OK;
    }
    if (port->cfg.raw_stream_mode) {
        if (port->cfg.on_raw_rx != NULL) { port->cfg.on_raw_rx(port->cfg.app_ctx, data, len); }
        return ODX_OK;
    }
    return odx_rs485_ingest_framed_rx(port, data, len, has_clk, now_ms);
}

odx_status_t odx_rs485_feed_rx(odx_rs485_t *port, const uint8_t *data, size_t len) {
    if ((port == NULL) || !port->initialized || ((len > 0U) && (data == NULL))) { return ODX_ERR_INVALID_ARG; }
    if (len == 0U) { return ODX_OK; }
    bool has_clk = false;
    uint32_t now_ms = odx_rs485_now_ms(port, &has_clk);
    size_t stripped = odx_rs485_strip_echo(port, data, len);
    data += stripped;
    len -= stripped;
    if (!port->tx_dma_active && (port->tx_front_len > 0U) && (port->echo_cursor >= port->tx_front_len)) {
        odx_rs485_reclaim_front(port);
    }
    return odx_rs485_feed_post_strip(port, data, len, has_clk, now_ms);
}

static odx_status_t odx_rs485_ingest_dma_wrap(odx_rs485_t *port, const uint8_t *dma_ring, size_t ring_cap, size_t prev,
                                              size_t dma_write_pos) {
    port->ingest_defer_post = (dma_write_pos > 0U);
    odx_status_t st = odx_rs485_feed_rx(port, dma_ring + prev, ring_cap - prev);
    port->ingest_defer_post = false;
    if ((st == ODX_OK) && (dma_write_pos > 0U)) { st = odx_rs485_feed_rx(port, dma_ring, dma_write_pos); }
    return st;
}

odx_status_t odx_rs485_ingest_dma_ring(odx_rs485_t *port, const uint8_t *dma_ring, size_t ring_cap,
                                       size_t dma_write_pos) {
    if ((port == NULL) || !port->initialized || (dma_ring == NULL) || (ring_cap == 0U) || (dma_write_pos >= ring_cap)) {
        return ODX_ERR_INVALID_ARG;
    }
    if (port->dma_last_pos >= ring_cap) { port->dma_last_pos = 0U; }
    size_t prev = port->dma_last_pos;
    if (dma_write_pos == prev) { return ODX_OK; }
    port->dma_last_pos = dma_write_pos;
    if (dma_write_pos > prev) { return odx_rs485_feed_rx(port, dma_ring + prev, dma_write_pos - prev); }
    return odx_rs485_ingest_dma_wrap(port, dma_ring, ring_cap, prev, dma_write_pos);
}

static void odx_rs485_poll_tx_tc(odx_rs485_t *port, uint32_t now_ms) {
    if (port->tx_dma_active) {
        uint16_t tc_tmo =
            (port->cfg.tx_tc_timeout_ms > 0U) ? port->cfg.tx_tc_timeout_ms : ODX_RS485_DEFAULT_TX_TC_TIMEOUT_MS;
        if ((uint32_t)(now_ms - port->state_ts_ms) >= (uint32_t)tc_tmo) {
            odx_rs485_set_de(port, false);
            port->tx_dma_active = false;
            odx_rs485_reclaim_front(port);
            port->state = ODX_RS485_STATE_RX_LISTEN;
            port->stats.tx_tc_timeouts++;
        }
    } else if (port->echo_drain_pending && ((uint32_t)(now_ms - port->echo_wait_ts_ms) >= 5U)) {
        port->echo_drain_pending = false;
        odx_rs485_reclaim_front(port);
    }
}

static void odx_rs485_poll_rx_stall(odx_rs485_t *port, uint32_t now_ms) {
    if ((port->rx_count == 0U) || !port->rx_has_byte_ms || port->rx_parsing) { return; }
    if ((uint32_t)(now_ms - port->rx_last_byte_ms) >= odx_rs485_eff_rx_timeout(port)) {
        uint8_t b0 = port->cfg.rx_raw_buf[port->rx_off];
        if ((b0 == 0x4FU) || (b0 == 0x41U)) { odx_rs485_tap_byte(port, b0); }
        odx_rs485_rx_drop(port, 1U);
        port->rx_last_byte_ms = now_ms;
        port->rx_has_byte_ms = (port->rx_count > 0U);
        port->rx_parsing = true;
        odx_rs485_parse_raw(port, now_ms);
        port->rx_parsing = false;
    }
}

static bool odx_rs485_master_guard_ready(const odx_rs485_t *port) {
    return (port->master_got_reply && !odx_rs485_rx_frame_in_progress(port)) || port->wait_guard_only;
}

static void odx_rs485_poll_master_wait(odx_rs485_t *port, uint32_t now_ms) {
    if ((port->cfg.mode != ODX_RS485_MODE_RS485_MASTER) || (port->state != ODX_RS485_STATE_MASTER_WAIT_SLAVE)) {
        return;
    }
    uint32_t ref_ms = port->master_got_reply ? port->rx_reply_ms : port->state_ts_ms;
    if (odx_rs485_master_guard_ready(port)) {
        if ((uint32_t)(now_ms - ref_ms) >= (uint32_t)port->cfg.inter_frame_guard_ms) {
            port->state = ODX_RS485_STATE_RX_LISTEN;
            port->master_got_reply = false;
            port->wait_guard_only = false;
        }
        return;
    }
    uint16_t slave_tmo = (port->cfg.slave_response_timeout_ms > 0U) ? port->cfg.slave_response_timeout_ms
                                                                    : ODX_RS485_DEFAULT_SLAVE_TIMEOUT_MS;
    if ((uint32_t)(now_ms - ref_ms) >= (uint32_t)slave_tmo) {
        if (!port->master_got_reply) { port->stats.slave_timeouts++; }
        port->master_got_reply = false;
        port->wait_guard_only = false;
        port->state = ODX_RS485_STATE_RX_LISTEN;
    }
}

odx_status_t odx_rs485_poll(odx_rs485_t *port, uint32_t now_ms) {
    if ((port == NULL) || !port->initialized) { return ODX_ERR_INVALID_ARG; }
    port->has_poll_clock = true;
    port->last_poll_ms = now_ms;
    odx_rs485_poll_tx_tc(port, now_ms);
    odx_rs485_poll_rx_stall(port, now_ms);
    odx_rs485_poll_master_wait(port, now_ms);
    return odx_rs485_service_tx(port, now_ms);
}
