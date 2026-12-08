/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_rs485_internal.h"

#include <string.h>

#include "ordatrix/odx_endian.h"

static odx_rs485_prio_t odx_rs485_resolve_prio(const odx_hdr_t *hdr, odx_rs485_prio_t prio) {
    if ((prio == ODX_RS485_PRIO_CONTROL) || (prio == ODX_RS485_PRIO_TELEMETRY)) { return prio; }
    return odx_msg_type_is_dgram(hdr->msg_type) ? ODX_RS485_PRIO_TELEMETRY : ODX_RS485_PRIO_CONTROL;
}

static size_t odx_rs485_find_prio_tail(const odx_rs485_t *port, uint8_t target_prio) {
    const uint8_t *q = port->cfg.tx_queue_buf + port->tx_front_len;
    size_t pos = 0U;
    while (pos < port->tx_queue_used) {
        uint16_t rec_len = odx_le_read_u16(q + pos);
        uint8_t rec_prio = q[pos + 2U];
        if ((target_prio == (uint8_t)ODX_RS485_PRIO_CONTROL) && (rec_prio != (uint8_t)ODX_RS485_PRIO_CONTROL)) {
            break;
        }
        pos += (size_t)ODX_RS485_REC_HDR_SIZE + (size_t)rec_len;
    }
    return pos;
}

static size_t odx_rs485_evict_telem(odx_rs485_t *port, size_t telem_start, size_t need) {
    uint8_t *q = port->cfg.tx_queue_buf + port->tx_front_len;
    size_t free_bytes = port->cfg.tx_queue_cap - (port->tx_front_len + port->tx_queue_used);
    while ((free_bytes < need) && (telem_start < port->tx_queue_used)) {
        uint16_t old_len = odx_le_read_u16(q + telem_start);
        size_t old_rec = (size_t)ODX_RS485_REC_HDR_SIZE + (size_t)old_len;
        size_t after = telem_start + old_rec;
        if (after < port->tx_queue_used) { memmove(q + telem_start, q + after, port->tx_queue_used - after); }
        port->tx_queue_used -= old_rec;
        port->stats.tx_queue_drops_telem++;
        free_bytes = port->cfg.tx_queue_cap - (port->tx_front_len + port->tx_queue_used);
    }
    return free_bytes;
}

static bool odx_rs485_pack_single_tx(odx_rs485_t *port, uint16_t *out_len, bool *out_unicast) {
    odx_rs485_reclaim_front(port);
    if (port->tx_queue_used < ODX_RS485_REC_HDR_SIZE) { return false; }
    uint8_t *buf = port->cfg.tx_queue_buf;
    uint16_t flen = odx_le_read_u16(buf);
    bool is_raw = (buf[3U] != 0U);
    size_t next_off = (size_t)ODX_RS485_REC_HDR_SIZE + (size_t)flen;
    memmove(buf, buf + ODX_RS485_REC_HDR_SIZE, flen);
    if (next_off < port->tx_queue_used) { memmove(buf + flen, buf + next_off, port->tx_queue_used - next_off); }
    port->tx_queue_used -= next_off;
    port->tx_front_len = flen;
    port->echo_cursor = 0U;
    *out_len = flen;
    *out_unicast = false;
    if (!port->cfg.raw_stream_mode && !is_raw) {
        odx_hdr_t hdr;
        (void)odx_hdr_decode(buf, &hdr);
        if ((hdr.flags & ODX_FLAG_ADDRESSED) != 0U) {
            uint16_t dst = odx_le_read_u16(buf + ODX_HDR_SIZE + hdr.payload_len);
            *out_unicast = (dst != 0U) && (dst != ODX_NODE_ID_BROADCAST);
        }
    }
    return true;
}

static bool odx_rs485_prepare_slave_frame(odx_rs485_t *port, size_t burst_end, size_t read_off, uint16_t flen,
                                          uint16_t *out_final_len) {
    uint8_t *buf = port->cfg.tx_queue_buf;
    odx_hdr_t hdr;
    (void)odx_hdr_decode(buf + read_off + ODX_RS485_REC_HDR_SIZE, &hdr);
    if ((hdr.flags & ODX_FLAG_ADDRESSED) != 0U) {
        uint16_t dst = odx_le_read_u16(buf + read_off + ODX_RS485_REC_HDR_SIZE + ODX_HDR_SIZE + hdr.payload_len);
        if ((dst != port->grant_master_id) && (dst != ODX_NODE_ID_BROADCAST)) { return false; }
        memmove(buf + burst_end, buf + read_off + ODX_RS485_REC_HDR_SIZE, flen);
        *out_final_len = flen;
        return true;
    }
    odx_hdr_t ahdr = hdr;
    ahdr.flags = (uint16_t)(ahdr.flags | ODX_FLAG_ADDRESSED);
    if (odx_frame_validate_header(&ahdr, port->eff_channel_mode, port->eff_max_frame) != ODX_OK) { return false; }
    memmove(buf + burst_end, buf + read_off + ODX_RS485_REC_HDR_SIZE, flen);
    uint16_t sealed_len = 0U;
    odx_crc_fn_t cfn = port->cfg.hw->crc;
    if (odx_frame_seal_addressed(port->eff_channel_mode, port->eff_max_frame, &hdr, port->grant_master_id,
                                 buf + burst_end, (uint16_t)(flen + ODX_ADDR_SIZE), &sealed_len, cfn) != ODX_OK) {
        return false;
    }
    *out_final_len = sealed_len;
    return true;
}

static bool odx_rs485_pack_next_slave_rec(odx_rs485_t *port, size_t *read_off, size_t *burst_end, uint16_t max_bytes,
                                          uint8_t *packed, uint32_t *piggy) {
    const uint8_t *rec = port->cfg.tx_queue_buf + *read_off;
    uint16_t flen = odx_le_read_u16(rec);
    uint8_t prio = rec[2U];
    size_t rec_sz = (size_t)ODX_RS485_REC_HDR_SIZE + (size_t)flen;
    bool already_addr = (odx_le_read_u16(rec + ODX_RS485_REC_HDR_SIZE + 20U) & ODX_FLAG_ADDRESSED) != 0U;
    size_t est = (size_t)flen + (already_addr ? 0U : (size_t)ODX_ADDR_SIZE);
    if (((*burst_end + est) > 0xFFFFU) || ((*packed > 0U) && ((*burst_end + est) > (size_t)max_bytes))) {
        return false;
    }
    uint16_t final_len = 0U;
    if (!odx_rs485_prepare_slave_frame(port, *burst_end, *read_off, flen, &final_len)) {
        *read_off += rec_sz;
        return true;
    }
    *burst_end += final_len;
    *read_off += rec_sz;
    port->stats.frames_tx++;
    if ((*packed > 0U) || (prio == (uint8_t)ODX_RS485_PRIO_TELEMETRY)) { (*piggy)++; }
    (*packed)++;
    return true;
}

static bool odx_rs485_pack_slave_burst(odx_rs485_t *port, uint16_t *out_burst_len) {
    odx_rs485_reclaim_front(port);
    if (port->tx_queue_used < ODX_RS485_REC_HDR_SIZE) { return false; }
    uint8_t max_pb =
        (port->cfg.max_piggyback_frames > 0U) ? port->cfg.max_piggyback_frames : ODX_RS485_DEFAULT_MAX_PIGGYBACK;
    uint16_t max_bytes =
        (port->cfg.max_grant_bytes > 0U) ? port->cfg.max_grant_bytes : ODX_RS485_DEFAULT_MAX_GRANT_BYTES;
    uint8_t *buf = port->cfg.tx_queue_buf;
    size_t read_off = 0U;
    size_t burst_end = 0U;
    uint8_t packed = 0U;
    uint32_t piggy = 0U;
    while ((read_off < port->tx_queue_used) && (packed < (uint8_t)(1U + max_pb))) {
        if (!odx_rs485_pack_next_slave_rec(port, &read_off, &burst_end, max_bytes, &packed, &piggy)) { break; }
    }
    if (read_off > 0U) {
        if (read_off < port->tx_queue_used) {
            memmove(buf + burst_end, buf + read_off, port->tx_queue_used - read_off);
        }
        port->tx_queue_used -= read_off;
    }
    if (packed == 0U) { return false; }
    port->tx_front_len = burst_end;
    port->echo_cursor = 0U;
    port->stats.piggyback_tx += piggy;
    *out_burst_len = (uint16_t)burst_end;
    return true;
}

static odx_status_t odx_rs485_kick_tx(odx_rs485_t *port, uint16_t len, bool is_unicast, uint32_t now_ms) {
    port->active_tx_unicast = is_unicast;
    port->tx_dma_active = true;
    port->state = ODX_RS485_STATE_TX_WAIT_TC;
    port->state_ts_ms = now_ms;
    odx_rs485_set_de(port, true);
    odx_status_t st = port->cfg.hw->uart_dma_tx_start(port->cfg.hw_ctx, port->cfg.tx_queue_buf, len);
    if (st != ODX_OK) {
        port->tx_dma_active = false;
        odx_rs485_reclaim_front(port);
        odx_rs485_set_de(port, false);
        port->state = ODX_RS485_STATE_RX_LISTEN;
    }
    return st;
}

static odx_status_t odx_rs485_service_slave_tx(odx_rs485_t *port, uint32_t now_ms) {
    if (port->cfg.turnaround_delay_ms > 0U) {
        uint32_t wait_ms = (port->cfg.turnaround_delay_ms >= port->cfg.inter_frame_guard_ms)
                               ? port->cfg.turnaround_delay_ms
                               : port->cfg.inter_frame_guard_ms;
        if ((uint32_t)(now_ms - port->state_ts_ms) < wait_ms) {
            port->state = ODX_RS485_STATE_TX_TURNAROUND;
            return ODX_OK;
        }
    }
    port->grant_pending = false;
    uint16_t burst_len = 0U;
    if (!odx_rs485_pack_slave_burst(port, &burst_len)) {
        port->state = ODX_RS485_STATE_RX_LISTEN;
        return ODX_OK;
    }
    return odx_rs485_kick_tx(port, burst_len, false, now_ms);
}

static odx_status_t odx_rs485_service_single_tx(odx_rs485_t *port, uint32_t now_ms) {
    if ((port->cfg.mode == ODX_RS485_MODE_RS485_MASTER) && (port->state != ODX_RS485_STATE_RX_LISTEN)) {
        return ODX_OK;
    }
    uint16_t tx_len = 0U;
    bool unicast = false;
    if (!odx_rs485_pack_single_tx(port, &tx_len, &unicast)) { return ODX_OK; }
    port->stats.frames_tx++;
    return odx_rs485_kick_tx(port, tx_len, unicast, now_ms);
}

odx_status_t odx_rs485_service_tx(odx_rs485_t *port, uint32_t now_ms) {
    if (port->tx_dma_active || port->echo_drain_pending) { return ODX_OK; }
    if ((port->cfg.mode == ODX_RS485_MODE_RS422_FULL_DUPLEX) || (port->cfg.mode == ODX_RS485_MODE_RS485_MASTER)) {
        return odx_rs485_service_single_tx(port, now_ms);
    }
    if ((port->cfg.mode == ODX_RS485_MODE_RS485_SLAVE) && port->grant_pending &&
        (port->state != ODX_RS485_STATE_TX_WAIT_TC)) {
        return odx_rs485_service_slave_tx(port, now_ms);
    }
    return ODX_OK;
}

void odx_rs485_cfg_init(odx_rs485_cfg_t *cfg) {
    if (cfg == NULL) { return; }
    memset(cfg, 0, sizeof(*cfg));
    cfg->mode = ODX_RS485_MODE_RS422_FULL_DUPLEX;
    cfg->channel_mode = ODX_CHANNEL_UNIFIED;
    cfg->slave_response_timeout_ms = ODX_RS485_DEFAULT_SLAVE_TIMEOUT_MS;
    cfg->tx_tc_timeout_ms = ODX_RS485_DEFAULT_TX_TC_TIMEOUT_MS;
    cfg->rx_assembly_timeout_ms = ODX_RS485_DEFAULT_RX_TIMEOUT_MS;
    cfg->max_piggyback_frames = ODX_RS485_DEFAULT_MAX_PIGGYBACK;
    cfg->max_grant_bytes = ODX_RS485_DEFAULT_MAX_GRANT_BYTES;
}

static bool odx_rs485_mode_cfg_valid(const odx_rs485_cfg_t *cfg) {
    if ((cfg->mode != ODX_RS485_MODE_RS422_FULL_DUPLEX) && (cfg->mode != ODX_RS485_MODE_RS485_MASTER) &&
        (cfg->mode != ODX_RS485_MODE_RS485_SLAVE)) {
        return false;
    }
    if ((cfg->mode != ODX_RS485_MODE_RS422_FULL_DUPLEX) && (cfg->hw->set_de == NULL)) { return false; }
    if (cfg->mode == ODX_RS485_MODE_RS485_SLAVE) {
        return (cfg->local_node_id != 0U) && (cfg->local_node_id != ODX_NODE_ID_BROADCAST) && !cfg->raw_stream_mode;
    }
    return !cfg->raw_stream_mode || (cfg->mode == ODX_RS485_MODE_RS422_FULL_DUPLEX);
}

static bool odx_rs485_buf_cfg_valid(const odx_rs485_cfg_t *cfg, uint16_t eff_mtu) {
    if ((eff_mtu == 0U) || (cfg->tx_queue_buf == NULL) ||
        (cfg->tx_queue_cap < ((size_t)eff_mtu + ODX_RS485_REC_HDR_SIZE)) || (cfg->rx_raw_buf == NULL) ||
        (cfg->rx_raw_cap < (size_t)eff_mtu)) {
        return false;
    }
    return (cfg->on_text_line == NULL) || ((cfg->tap_line_buf != NULL) && (cfg->tap_line_cap >= 2U));
}

odx_status_t odx_rs485_init(odx_rs485_t *port, const odx_rs485_cfg_t *cfg) {
    if ((port == NULL) || (cfg == NULL) || (cfg->hw == NULL) || (cfg->hw->uart_dma_tx_start == NULL) ||
        !odx_rs485_mode_cfg_valid(cfg)) {
        return ODX_ERR_INVALID_ARG;
    }
    odx_channel_mode_t ch_mode = ((int)cfg->channel_mode == 0) ? ODX_CHANNEL_UNIFIED : cfg->channel_mode;
    uint16_t eff_mtu = odx_channel_effective_max_frame(ch_mode, cfg->max_frame_size);
    if (!odx_rs485_buf_cfg_valid(cfg, eff_mtu)) { return ODX_ERR_INVALID_ARG; }
    memset(port, 0, sizeof(*port));
    port->cfg = *cfg;
    port->eff_channel_mode = ch_mode;
    port->eff_max_frame = eff_mtu;
    port->state = ODX_RS485_STATE_RX_LISTEN;
    port->initialized = true;
    if (cfg->hw->set_de != NULL) { cfg->hw->set_de(cfg->hw_ctx, false); }
    return ODX_OK;
}

static odx_status_t odx_rs485_make_queue_room(odx_rs485_t *port, uint8_t eff_prio, size_t rec_len, size_t *ins_off) {
    *ins_off = odx_rs485_find_prio_tail(port, eff_prio);
    size_t free_bytes = port->cfg.tx_queue_cap - (port->tx_front_len + port->tx_queue_used);
    if (free_bytes < rec_len) {
        size_t telem_start = (eff_prio == (uint8_t)ODX_RS485_PRIO_CONTROL)
                                 ? *ins_off
                                 : odx_rs485_find_prio_tail(port, (uint8_t)ODX_RS485_PRIO_CONTROL);
        free_bytes = odx_rs485_evict_telem(port, telem_start, rec_len);
        *ins_off = (eff_prio == (uint8_t)ODX_RS485_PRIO_CONTROL) ? odx_rs485_find_prio_tail(port, eff_prio)
                                                                 : port->tx_queue_used;
    }
    if (free_bytes < rec_len) {
        if (eff_prio == (uint8_t)ODX_RS485_PRIO_TELEMETRY) { port->stats.tx_queue_drops_telem++; }
        return ODX_ERR_TX_BUSY;
    }
    return ODX_OK;
}

static odx_status_t odx_rs485_insert_tx_rec(odx_rs485_t *port, const uint8_t *data, uint16_t len, uint8_t eff_prio,
                                            bool raw_mode) {
    if (!port->tx_dma_active && (port->echo_cursor >= port->tx_front_len)) { odx_rs485_reclaim_front(port); }
    size_t rec_len = (size_t)ODX_RS485_REC_HDR_SIZE + (size_t)len;
    size_t ins_off = 0U;
    odx_status_t rst = odx_rs485_make_queue_room(port, eff_prio, rec_len, &ins_off);
    if (rst != ODX_OK) { return rst; }
    uint8_t *q = port->cfg.tx_queue_buf + port->tx_front_len;
    if (ins_off < port->tx_queue_used) { memmove(q + ins_off + rec_len, q + ins_off, port->tx_queue_used - ins_off); }
    odx_le_write_u16(q + ins_off, len);
    q[ins_off + 2U] = eff_prio;
    q[ins_off + 3U] = raw_mode ? 1U : 0U;
    memcpy(q + ins_off + ODX_RS485_REC_HDR_SIZE, data, len);
    port->tx_queue_used += rec_len;
    return ODX_OK;
}

static odx_status_t odx_rs485_validate_enqueue(const odx_rs485_t *port, const uint8_t *data, uint16_t len,
                                               bool raw_mode, odx_hdr_t *hdr) {
    if ((port == NULL) || !port->initialized || (data == NULL) || (len == 0U)) { return ODX_ERR_INVALID_ARG; }
    if (len > port->eff_max_frame) { return ODX_ERR_MTU_EXCEEDED; }
    if (!raw_mode) {
        if (len < (ODX_HDR_SIZE + 1U)) { return ODX_ERR_INVALID_ARG; }
        const uint8_t *pay = NULL;
        return odx_frame_validate(port->eff_channel_mode, port->eff_max_frame, data, len, hdr, &pay, port->cfg.hw->crc);
    }
    return ODX_OK;
}

static odx_status_t odx_rs485_enqueue_impl(odx_rs485_t *port, const uint8_t *data, uint16_t len, odx_rs485_prio_t prio,
                                           bool raw_mode) {
    odx_hdr_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    odx_status_t vst = odx_rs485_validate_enqueue(port, data, len, raw_mode, &hdr);
    if (vst != ODX_OK) { return vst; }
    uint8_t eff_prio =
        raw_mode ? (uint8_t)((prio == ODX_RS485_PRIO_TELEMETRY) ? ODX_RS485_PRIO_TELEMETRY : ODX_RS485_PRIO_CONTROL)
                 : (uint8_t)odx_rs485_resolve_prio(&hdr, prio);
    odx_status_t rst = odx_rs485_insert_tx_rec(port, data, len, eff_prio, raw_mode);
    if (rst != ODX_OK) { return rst; }

    bool unused_clk = false;
    uint32_t now_ms = odx_rs485_now_ms(port, &unused_clk);
    return odx_rs485_service_tx(port, now_ms);
}

odx_status_t odx_rs485_enqueue_frame(odx_rs485_t *port, const uint8_t *frame, uint16_t len, odx_rs485_prio_t prio) {
    return odx_rs485_enqueue_impl(port, frame, len, prio, false);
}

odx_status_t odx_rs485_enqueue_raw(odx_rs485_t *port, const uint8_t *pkt, uint16_t len, odx_rs485_prio_t prio) {
    if ((port != NULL) && port->initialized && (port->cfg.mode == ODX_RS485_MODE_RS485_SLAVE)) {
        return ODX_ERR_INVALID_ARG;
    }
    return odx_rs485_enqueue_impl(port, pkt, len, prio, true);
}

odx_status_t odx_rs485_on_uart_tc(odx_rs485_t *port, uint32_t now_ms) {
    if ((port == NULL) || !port->initialized) { return ODX_ERR_INVALID_ARG; }
    port->has_poll_clock = true;
    port->last_poll_ms = now_ms;
    if (!port->tx_dma_active) { return ODX_OK; }
    port->tx_dma_active = false;
    odx_rs485_set_de(port, false);
    if (port->cfg.echo_suppress && (port->echo_cursor < port->tx_front_len)) {
        port->echo_drain_pending = true;
        port->echo_wait_ts_ms = now_ms;
    } else {
        odx_rs485_reclaim_front(port);
    }
    if (port->cfg.mode == ODX_RS485_MODE_RS485_MASTER) {
        if (port->active_tx_unicast || (port->cfg.inter_frame_guard_ms > 0U)) {
            port->state = ODX_RS485_STATE_MASTER_WAIT_SLAVE;
            port->state_ts_ms = now_ms;
            port->master_got_reply = false;
            port->wait_guard_only = !port->active_tx_unicast;
            return ODX_OK;
        }
    }
    port->state = ODX_RS485_STATE_RX_LISTEN;
    return odx_rs485_service_tx(port, now_ms);
}

odx_status_t odx_rs485_get_stats(const odx_rs485_t *port, odx_rs485_stats_t *out_stats) {
    if ((port == NULL) || !port->initialized || (out_stats == NULL)) { return ODX_ERR_INVALID_ARG; }
    *out_stats = port->stats;
    return ODX_OK;
}

static bool odx_rs485_arq_hdr_fields_ok(uint8_t flags, uint16_t epoch_id, uint16_t pay_len) {
    uint8_t pkt_type = (uint8_t)(flags & 0x03U);
    bool len_ok = (pkt_type == 0U) ? (pay_len >= 1U) : (pay_len == 0U);
    return ((flags & 0xC0U) == 0U) && (epoch_id != 0U) && len_ok;
}

static odx_status_t odx_rs485_parse_arq_pkt_len(const odx_rs485_t *port, const uint8_t *aqh, uint16_t rem,
                                                uint16_t *out_pkt_len) {
    if (rem < 12U) { return ODX_ERR_BAD_LENGTH; }
    if ((aqh[0] != 0x41U) || (aqh[1] != 0x51U)) { return ODX_ERR_BAD_MAGIC; }
    if (odx_crc8_fast(aqh, 11U) != aqh[11]) { return ODX_ERR_BAD_CRC; }
    odx_crc_profile_t prof = (odx_crc_profile_t)((aqh[2] >> 2U) & 0x03U);
    uint8_t crc_sz = odx_crc_profile_size(prof);
    uint16_t epoch_id = odx_le_read_u16(&aqh[6]);
    uint16_t pay_len = odx_le_read_u16(&aqh[8]);
    uint32_t pkt_len = 12U + (uint32_t)pay_len + (uint32_t)crc_sz;
    if (!odx_rs485_arq_hdr_fields_ok(aqh[2], epoch_id, pay_len)) { return ODX_ERR_BAD_LENGTH; }
    if (pkt_len > (uint32_t)port->eff_max_frame) { return ODX_ERR_MTU_EXCEEDED; }
    if (pkt_len > (uint32_t)rem) { return ODX_ERR_BAD_LENGTH; }
    *out_pkt_len = (uint16_t)pkt_len;
    return ODX_OK;
}

static int32_t odx_rs485_send_arq_pipe(odx_rs485_t *port, const uint8_t *data, uint16_t len) {
    uint16_t off = 0U;
    while (off < len) {
        uint16_t pkt_len = 0U;
        odx_status_t pst = odx_rs485_parse_arq_pkt_len(port, data + off, (uint16_t)(len - off), &pkt_len);
        if (pst != ODX_OK) { return (off > 0U) ? (int32_t)off : (int32_t)pst; }
        odx_status_t st = odx_rs485_enqueue_raw(port, data + off, pkt_len, ODX_RS485_PRIO_CONTROL);
        if (st == ODX_ERR_TX_BUSY) { return (int32_t)off; }
        if (st != ODX_OK) { return (off > 0U) ? (int32_t)off : (int32_t)st; }
        off = (uint16_t)(off + pkt_len);
    }
    return (int32_t)off;
}

static int32_t odx_rs485_send_raw_stream_pipe(odx_rs485_t *port, const uint8_t *data, uint16_t len) {
    uint16_t off = 0U;
    while (off < len) {
        uint16_t rem = (uint16_t)(len - off);
        uint16_t chunk = (rem > port->eff_max_frame) ? port->eff_max_frame : rem;
        odx_status_t st = odx_rs485_enqueue_impl(port, data + off, chunk, ODX_RS485_PRIO_CONTROL, true);
        if (st == ODX_ERR_TX_BUSY) { return (int32_t)off; }
        if (st != ODX_OK) { return (off > 0U) ? (int32_t)off : (int32_t)st; }
        off = (uint16_t)(off + chunk);
    }
    return (int32_t)off;
}

static odx_status_t odx_rs485_decode_pipe_frame(const uint8_t *frame, uint16_t rem, uint16_t *out_flen) {
    if (rem < ODX_HDR_SIZE) { return ODX_ERR_BAD_LENGTH; }
    odx_hdr_t hdr;
    odx_status_t hst = odx_hdr_decode(frame, &hdr);
    if (hst != ODX_OK) { return hst; }
    uint32_t flen = odx_hdr_total_frame_len(&hdr);
    if ((flen < (ODX_HDR_SIZE + 1U)) || (flen > (uint32_t)rem)) { return ODX_ERR_BAD_LENGTH; }
    *out_flen = (uint16_t)flen;
    return ODX_OK;
}

static int32_t odx_rs485_send_framed_pipe(odx_rs485_t *port, const uint8_t *data, uint16_t len) {
    uint16_t off = 0U;
    while (off < len) {
        uint16_t flen = 0U;
        odx_status_t pst = odx_rs485_decode_pipe_frame(data + off, (uint16_t)(len - off), &flen);
        if (pst != ODX_OK) { return (off > 0U) ? (int32_t)off : (int32_t)pst; }
        odx_status_t st = odx_rs485_enqueue_impl(port, data + off, flen, ODX_RS485_PRIO_AUTO, false);
        if (st == ODX_ERR_TX_BUSY) { return (int32_t)off; }
        if (st != ODX_OK) { return (off > 0U) ? (int32_t)off : (int32_t)st; }
        off = (uint16_t)(off + flen);
    }
    return (int32_t)off;
}

static int32_t odx_rs485_upper_send_pipe(void *ctx, const uint8_t *data, uint16_t len) {
    odx_rs485_t *port = (odx_rs485_t *)ctx;
    if ((port == NULL) || !port->initialized || (data == NULL)) { return (int32_t)ODX_ERR_INVALID_ARG; }
    if (len == 0U) { return 0; }
    if ((port->cfg.mode == ODX_RS485_MODE_RS422_FULL_DUPLEX) && (len >= 2U) && (data[0] == 0x41U) &&
        (data[1] == 0x51U)) {
        return odx_rs485_send_arq_pipe(port, data, len);
    }
    if (port->cfg.raw_stream_mode) { return odx_rs485_send_raw_stream_pipe(port, data, len); }
    return odx_rs485_send_framed_pipe(port, data, len);
}

static int32_t odx_rs485_upper_send_dgram(void *ctx, const uint8_t *frame, uint16_t len) {
    odx_rs485_t *port = (odx_rs485_t *)ctx;
    odx_status_t st = odx_rs485_enqueue_frame(port, frame, len, ODX_RS485_PRIO_TELEMETRY);
    return (st == ODX_OK) ? (int32_t)len : (int32_t)st;
}

static uint32_t odx_rs485_upper_get_tick_ms(void *ctx) {
    const odx_rs485_t *port = (const odx_rs485_t *)ctx;
    if ((port == NULL) || !port->initialized) { return 0U; }
    bool unused_clk = false;
    return odx_rs485_now_ms(port, &unused_clk);
}

const odx_pipe_io_t *odx_rs485_upper_pipe_io(void) {
    static const odx_pipe_io_t k_pipe = {odx_rs485_upper_send_pipe, odx_rs485_upper_get_tick_ms, NULL};
    return &k_pipe;
}

const odx_dgram_io_t *odx_rs485_upper_dgram_io(void) {
    static const odx_dgram_io_t k_dgram = {odx_rs485_upper_send_dgram, odx_rs485_upper_get_tick_ms, NULL};
    return &k_dgram;
}
