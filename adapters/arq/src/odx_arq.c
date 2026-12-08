/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_arq_internal.h"

#include <string.h>

#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"

static uint32_t odx_arq_upper_get_tick_ms(void *ctx) {
    const odx_arq_t *arq = (const odx_arq_t *)ctx;
    bool unused = false;
    return ((arq != NULL) && arq->initialized) ? odx_arq_now_ms(arq, &unused) : 0U;
}

static uint16_t odx_arq_resolve_epoch(uint16_t cfg_epoch, uint32_t boot_id) {
    if (cfg_epoch != 0U) { return cfg_epoch; }
    if (boot_id == 0U) { return 0U; }
    uint16_t folded = (uint16_t)((boot_id ^ (boot_id >> 16U)) & 0xFFFFU);
    return (folded != 0U) ? folded : 1U;
}

uint8_t odx_arq_epoch_tag(uint16_t epoch_id) {
    if (epoch_id == 0U) { return 0U; }
    uint8_t folded = (uint8_t)((epoch_id ^ (epoch_id >> 8U)) & 0xFFU);
    return (folded != 0U) ? folded : 1U;
}

uint32_t odx_arq_now_ms(const odx_arq_t *arq, bool *out_has_clock) {
    if (arq->cfg.raw_io->get_tick_ms != NULL) {
        *out_has_clock = true;
        return arq->cfg.raw_io->get_tick_ms(arq->cfg.raw_io_ctx);
    }
    if (arq->has_poll_clock) {
        *out_has_clock = true;
        return arq->last_poll_ms;
    }
    *out_has_clock = false;
    return 0U;
}

uint8_t odx_arq_compute_sack_mask(const odx_arq_t *arq) {
    uint8_t mask = 0U;
    for (uint8_t b = 0U; b < 7U; ++b) {
        if ((uint8_t)(b + 1U) >= arq->cfg.window_size) { break; }
        uint8_t probe = (uint8_t)(arq->rcv_nxt + 1U + b);
        uint8_t idx = (uint8_t)(probe % arq->cfg.window_size);
        if (arq->rx_slots[idx].occupied && (arq->rx_slots[idx].seq == probe)) { mask |= (uint8_t)(1U << b); }
    }
    return mask;
}

odx_status_t odx_arq_flush_raw_tx(odx_arq_t *arq) {
    while (arq->raw_tx_len > 0U) {
        int32_t n =
            arq->cfg.raw_io->send_bytes(arq->cfg.raw_io_ctx, arq->cfg.raw_tx_buf + arq->raw_tx_off, arq->raw_tx_len);
        if (n < 0) { return (n == (int32_t)ODX_ERR_TX_BUSY) ? ODX_ERR_TX_BUSY : (odx_status_t)n; }
        if (n == 0) { return ODX_ERR_TX_BUSY; }
        uint16_t accepted = ((uint32_t)n > (uint32_t)arq->raw_tx_len) ? arq->raw_tx_len : (uint16_t)n;
        arq->raw_tx_off = (uint16_t)(arq->raw_tx_off + accepted);
        arq->raw_tx_len = (uint16_t)(arq->raw_tx_len - accepted);
        if (arq->raw_tx_len == 0U) {
            arq->raw_tx_off = 0U;
        } else {
            return ODX_ERR_TX_BUSY;
        }
    }
    return ODX_OK;
}

static void odx_arq_write_crc(const odx_arq_t *arq, uint8_t *out, size_t span, uint32_t crc) {
    if (arq->crc_size == 1U) {
        out[span] = (uint8_t)(crc & 0xFFU);
    } else if (arq->crc_size == 2U) {
        odx_le_write_u16(out + span, (uint16_t)(crc & 0xFFFFU));
    } else {
        odx_le_write_u32(out + span, crc);
    }
}

static void odx_arq_note_tx_ack(odx_arq_t *arq, uint8_t pkt_type, bool carry_ack) {
    if (carry_ack && (pkt_type == ODX_ARQ_PKT_DATA)) {
        arq->stats.acks_piggybacked++;
    } else if (pkt_type == ODX_ARQ_PKT_ACK) {
        arq->stats.acks_tx++;
    } else {
        return;
    }
    arq->ack_pending = false;
    arq->ack_timer_armed = false;
    arq->rx_contiguous_since_ack = 0U;
}

typedef struct {
    uint8_t pkt_type;
    uint8_t seq;
    bool carry_ack;
    bool need_ack;
    const uint8_t *payload;
    uint16_t payload_len;
} odx_arq_pkt_spec_t;

static void odx_arq_encode_pkt(const odx_arq_t *arq, const odx_arq_pkt_spec_t *spec, uint8_t *out) {
    uint8_t flags = (uint8_t)((spec->pkt_type & ODX_ARQ_TYPE_MASK) |
                              (((uint8_t)arq->cfg.crc_profile & 0x03U) << ODX_ARQ_CRC_SHIFT));
    if (spec->carry_ack) { flags |= ODX_ARQ_FLAG_ACK_VALID; }
    if (spec->need_ack) { flags |= ODX_ARQ_FLAG_NEED_ACK; }
    odx_le_write_u16(&out[0], ODX_ARQ_MAGIC);
    out[2] = flags;
    out[3] = spec->seq;
    out[4] = arq->rcv_nxt;
    out[5] = spec->carry_ack ? odx_arq_compute_sack_mask(arq) : 0U;
    odx_le_write_u16(&out[6], arq->local_epoch_id);
    odx_le_write_u16(&out[8], spec->payload_len);
    out[10] =
        (arq->peer_epoch_known && (spec->pkt_type != ODX_ARQ_PKT_RST_SYN)) ? odx_arq_epoch_tag(arq->peer_epoch_id) : 0U;
    out[11] = odx_crc8_fast(out, 11U);
    if (spec->payload_len > 0U) { memcpy(out + ODX_ARQ_HDR_SIZE, spec->payload, spec->payload_len); }
    size_t span = (size_t)ODX_ARQ_HDR_SIZE + (size_t)spec->payload_len;
    uint32_t crc = odx_pipe_io_crc(arq->cfg.raw_io, arq->cfg.crc_profile, out, span);
    odx_arq_write_crc(arq, out, span, crc);
}

static odx_status_t odx_arq_stage_and_send(odx_arq_t *arq, uint8_t pkt_type, uint8_t seq, bool carry_ack, bool need_ack,
                                           const uint8_t *payload, uint16_t payload_len) {
    if (arq->raw_tx_len > 0U) {
        odx_status_t fst = odx_arq_flush_raw_tx(arq);
        if (fst != ODX_OK) { return fst; }
    }
    uint16_t total_len = (uint16_t)(ODX_ARQ_HDR_SIZE + payload_len + arq->crc_size);
    if ((size_t)total_len > arq->cfg.raw_tx_cap) { return ODX_ERR_BUFFER_TOO_SMALL; }
    const odx_arq_pkt_spec_t spec = {pkt_type, seq, carry_ack, need_ack, payload, payload_len};
    odx_arq_encode_pkt(arq, &spec, arq->cfg.raw_tx_buf);
    arq->raw_tx_off = 0U;
    arq->raw_tx_len = total_len;
    arq->ever_tx = true;
    odx_arq_note_tx_ack(arq, pkt_type, carry_ack);
    odx_status_t fst = odx_arq_flush_raw_tx(arq);
    return (fst == ODX_ERR_TX_BUSY) ? ODX_OK : fst;
}

odx_status_t odx_arq_emit_control(odx_arq_t *arq, uint8_t pkt_type, bool force_ack_valid) {
    bool carry_ack = force_ack_valid || arq->ack_pending || (pkt_type == ODX_ARQ_PKT_ACK);
    return odx_arq_stage_and_send(arq, pkt_type, 0U, carry_ack, false, NULL, 0U);
}

odx_status_t odx_arq_send_data_slot(odx_arq_t *arq, uint8_t seq, bool is_retx, uint32_t now_ms) {
    uint8_t idx = (uint8_t)(seq % arq->cfg.window_size);
    odx_arq_tx_slot_t *s = &arq->tx_slots[idx];
    if (arq->raw_tx_len > 0U) {
        s->pending_tx = true;
        return ODX_OK;
    }
    if (!is_retx) { s->tx_started_ms = now_ms; }
    const uint8_t *pl = arq->cfg.tx_slots_buf + ((size_t)idx * (size_t)arq->cfg.slot_mtu);
    bool carry_ack = arq->ack_pending || (arq->rx_contiguous_since_ack > 0U);
    bool need_ack = is_retx || ((uint8_t)(arq->snd_nxt - arq->snd_una) >= arq->cfg.window_size);
    odx_status_t st = odx_arq_stage_and_send(arq, ODX_ARQ_PKT_DATA, seq, carry_ack, need_ack, pl, s->len);
    if (st == ODX_OK) {
        s->pending_tx = false;
        s->last_tx_ms = now_ms;
        return ODX_OK;
    }
    return st;
}

void odx_arq_update_rtt(odx_arq_t *arq, uint32_t sample_ms) {
    if (sample_ms > 0x0FFFFFFFU) { sample_ms = 0x0FFFFFFFU; }
    if (!arq->rtt_init) {
        arq->rtt_init = true;
        arq->srtt_x8 = sample_ms << 3U;
        arq->rttvar_x4 = ((sample_ms > 1U) ? (sample_ms >> 1U) : 1U) << 2U;
    } else {
        uint32_t srtt = arq->srtt_x8 >> 3U;
        uint32_t err = (sample_ms >= srtt) ? (sample_ms - srtt) : (srtt - sample_ms);
        arq->rttvar_x4 = (arq->rttvar_x4 - (arq->rttvar_x4 >> 2U)) + err;
        arq->srtt_x8 = (arq->srtt_x8 - (arq->srtt_x8 >> 3U)) + sample_ms;
    }
    uint32_t srtt_ms = arq->srtt_x8 >> 3U;
    uint32_t rto = srtt_ms + ((arq->rttvar_x4 > 0U) ? arq->rttvar_x4 : 1U);
    if (rto < arq->cfg.min_rto_ms) { rto = arq->cfg.min_rto_ms; }
    arq->stats.srtt_ms = srtt_ms;
    arq->stats.rto_ms = (rto > arq->cfg.max_rto_ms) ? arq->cfg.max_rto_ms : rto;
}

static odx_status_t odx_arq_handle_slot_timeout(odx_arq_t *arq, uint8_t seq, odx_arq_tx_slot_t *s, uint32_t now_ms,
                                                bool *aborted, bool *timed_out_any) {
    if (s->retries >= arq->cfg.max_retries) {
        arq->stats.timeout_aborts++;
        arq->snd_una = arq->snd_nxt;
        memset(arq->tx_slots, 0, sizeof(arq->tx_slots));
        if (arq->cfg.on_error != NULL) { arq->cfg.on_error(arq->cfg.app_ctx, ODX_ERR_TIMEOUT); }
        *aborted = true;
        return ODX_OK;
    }
    s->retries++;
    s->retransmitted = true;
    arq->stats.data_retx_timeout++;
    odx_status_t st = odx_arq_send_data_slot(arq, seq, true, now_ms);
    if (st != ODX_OK) { return st; }
    *timed_out_any = true;
    return ODX_OK;
}

static bool odx_arq_slot_timed_out(const odx_arq_tx_slot_t *s, uint32_t now_ms, uint32_t rto_ms) {
    return s->active && !s->sacked && !s->pending_tx && ((uint32_t)(now_ms - s->last_tx_ms) >= rto_ms);
}

odx_status_t odx_arq_poll_tx_timeouts(odx_arq_t *arq, uint32_t now_ms) {
    uint8_t in_flight = (uint8_t)(arq->snd_nxt - arq->snd_una);
    bool timed_out_any = false;
    bool aborted = false;
    for (uint8_t i = 0U; i < in_flight; ++i) {
        uint8_t seq = (uint8_t)(arq->snd_una + i);
        odx_arq_tx_slot_t *s = &arq->tx_slots[seq % arq->cfg.window_size];
        if (!odx_arq_slot_timed_out(s, now_ms, arq->stats.rto_ms)) { continue; }
        odx_status_t st = odx_arq_handle_slot_timeout(arq, seq, s, now_ms, &aborted, &timed_out_any);
        if (st != ODX_OK) { return st; }
        if (aborted) { break; }
    }
    if (timed_out_any && !aborted) {
        uint32_t backed =
            (arq->stats.rto_ms >= (arq->cfg.max_rto_ms / 2U)) ? arq->cfg.max_rto_ms : (arq->stats.rto_ms * 2U);
        arq->stats.rto_ms = backed;
    }
    return ODX_OK;
}

static bool odx_arq_pump_ctrl_flag(odx_arq_t *arq, bool *pending, uint8_t pkt_type, bool carry_ack,
                                   odx_status_t *out_st) {
    if (!*pending) { return false; }
    odx_status_t st = odx_arq_emit_control(arq, pkt_type, carry_ack);
    *pending = (st == ODX_ERR_TX_BUSY);
    if (st != ODX_OK) {
        *out_st = (st == ODX_ERR_TX_BUSY) ? ODX_OK : st;
        return true;
    }
    return false;
}

static odx_status_t odx_arq_pump_pending_data(odx_arq_t *arq, uint32_t now_ms) {
    uint8_t in_flight = (uint8_t)(arq->snd_nxt - arq->snd_una);
    for (uint8_t i = 0U; i < in_flight; ++i) {
        uint8_t seq = (uint8_t)(arq->snd_una + i);
        const odx_arq_tx_slot_t *s = &arq->tx_slots[seq % arq->cfg.window_size];
        if (s->active && s->pending_tx) {
            odx_status_t st = odx_arq_send_data_slot(arq, seq, s->retransmitted, now_ms);
            if ((st != ODX_OK) || (arq->raw_tx_len > 0U)) { return st; }
        }
    }
    return ODX_OK;
}

static bool odx_arq_pump_rst_flags(odx_arq_t *arq, odx_status_t *out_st) {
    if (odx_arq_pump_ctrl_flag(arq, &arq->rst_syn_pending, ODX_ARQ_PKT_RST_SYN, false, out_st)) { return true; }
    return odx_arq_pump_ctrl_flag(arq, &arq->rst_ack_pending, ODX_ARQ_PKT_RST_ACK, true, out_st);
}

odx_status_t odx_arq_pump_tx(odx_arq_t *arq, uint32_t now_ms) {
    odx_status_t st = odx_arq_flush_raw_tx(arq);
    if (st != ODX_OK) { return (st == ODX_ERR_TX_BUSY) ? ODX_OK : st; }
    if (odx_arq_pump_rst_flags(arq, &st)) { return st; }
    st = odx_arq_pump_pending_data(arq, now_ms);
    if ((st != ODX_OK) || (arq->raw_tx_len > 0U)) { return st; }
    if (arq->ack_pending && !arq->ack_timer_armed) {
        odx_status_t ast = odx_arq_emit_control(arq, ODX_ARQ_PKT_ACK, true);
        if ((ast != ODX_OK) && (ast != ODX_ERR_TX_BUSY)) { return ast; }
    }
    return ODX_OK;
}

void odx_arq_reset_state(odx_arq_t *arq, uint16_t new_peer_epoch, bool reset_tx) {
    arq->peer_epoch_id = new_peer_epoch;
    arq->peer_epoch_known = (new_peer_epoch != 0U);
    arq->rcv_nxt = 0U;
    arq->rx_contiguous_since_ack = 0U;
    arq->ack_pending = false;
    arq->ack_timer_armed = false;
    memset(arq->rx_slots, 0, sizeof(arq->rx_slots));
    if (reset_tx) {
        arq->snd_una = 0U;
        arq->snd_nxt = 0U;
        arq->stats.rto_ms = (arq->cfg.initial_rto_ms > 0U) ? arq->cfg.initial_rto_ms : ODX_ARQ_DEFAULT_INIT_RTO_MS;
        memset(arq->tx_slots, 0, sizeof(arq->tx_slots));
    }
}

void odx_arq_cfg_init(odx_arq_cfg_t *cfg) {
    if (cfg == NULL) { return; }
    memset(cfg, 0, sizeof(*cfg));
    cfg->window_size = ODX_ARQ_MAX_WINDOW;
    cfg->crc_profile = ODX_CRC32C;
    cfg->initial_rto_ms = ODX_ARQ_DEFAULT_INIT_RTO_MS;
    cfg->min_rto_ms = ODX_ARQ_DEFAULT_MIN_RTO_MS;
    cfg->max_rto_ms = ODX_ARQ_DEFAULT_MAX_RTO_MS;
    cfg->ack_delay_ms = ODX_ARQ_DEFAULT_ACK_DELAY_MS;
    cfg->max_retries = ODX_ARQ_DEFAULT_MAX_RETRIES;
    cfg->rx_assembly_timeout_ms = ODX_ARQ_DEFAULT_RX_TIMEOUT_MS;
}

static bool odx_arq_bufs_valid(const odx_arq_cfg_t *cfg, uint32_t max_pkt) {
    size_t slot_bytes = (size_t)cfg->window_size * (size_t)cfg->slot_mtu;
    return (max_pkt <= ODX_MAX_FRAME_SIZE) && (cfg->tx_slots_buf != NULL) && (cfg->rx_slots_buf != NULL) &&
           (cfg->tx_slots_cap >= slot_bytes) && (cfg->rx_slots_cap >= slot_bytes) && (cfg->raw_rx_buf != NULL) &&
           (cfg->raw_tx_buf != NULL) && (cfg->raw_rx_cap >= ((size_t)2U * (size_t)max_pkt)) &&
           (cfg->raw_tx_cap >= (size_t)max_pkt);
}

static bool odx_arq_cfg_valid(const odx_arq_cfg_t *cfg, uint8_t *out_crc_sz, uint32_t *out_max_pkt) {
    if ((cfg == NULL) || (cfg->raw_io == NULL) || (cfg->raw_io->send_bytes == NULL) ||
        (cfg->on_deliver_bytes == NULL) || (cfg->window_size < 1U) || (cfg->window_size > ODX_ARQ_MAX_WINDOW) ||
        (cfg->slot_mtu == 0U)) {
        return false;
    }
    uint8_t crc_sz = odx_crc_profile_size(cfg->crc_profile);
    if (crc_sz == 0U) { return false; }
    uint32_t max_pkt = (uint32_t)ODX_ARQ_HDR_SIZE + (uint32_t)cfg->slot_mtu + (uint32_t)crc_sz;
    if (!odx_arq_bufs_valid(cfg, max_pkt)) { return false; }
    *out_crc_sz = crc_sz;
    *out_max_pkt = max_pkt;
    return true;
}

static void odx_arq_apply_timer_defaults(odx_arq_cfg_t *cfg) {
    if (cfg->initial_rto_ms == 0U) { cfg->initial_rto_ms = ODX_ARQ_DEFAULT_INIT_RTO_MS; }
    if (cfg->min_rto_ms == 0U) { cfg->min_rto_ms = ODX_ARQ_DEFAULT_MIN_RTO_MS; }
    if (cfg->max_rto_ms == 0U) { cfg->max_rto_ms = ODX_ARQ_DEFAULT_MAX_RTO_MS; }
    if (cfg->max_rto_ms < cfg->min_rto_ms) { cfg->max_rto_ms = cfg->min_rto_ms; }
    if (cfg->max_retries == 0U) { cfg->max_retries = ODX_ARQ_DEFAULT_MAX_RETRIES; }
    if (cfg->rx_assembly_timeout_ms == 0U) { cfg->rx_assembly_timeout_ms = ODX_ARQ_DEFAULT_RX_TIMEOUT_MS; }
}

odx_status_t odx_arq_init(odx_arq_t *arq, const odx_arq_cfg_t *cfg) {
    uint8_t crc_sz = 0U;
    uint32_t max_pkt = 0U;
    if ((arq == NULL) || !odx_arq_cfg_valid(cfg, &crc_sz, &max_pkt)) { return ODX_ERR_INVALID_ARG; }
    uint16_t epoch = odx_arq_resolve_epoch(cfg->epoch_id, cfg->boot_id);
    if (epoch == 0U) { return ODX_ERR_INVALID_ARG; }

    odx_arq_cfg_t local_cfg = *cfg;
    memset(arq, 0, sizeof(*arq));
    arq->cfg = local_cfg;
    odx_arq_apply_timer_defaults(&arq->cfg);
    arq->local_epoch_id = epoch;
    arq->crc_size = crc_sz;
    arq->max_wire_pkt = (uint16_t)max_pkt;
    arq->stats.rto_ms = arq->cfg.initial_rto_ms;
    arq->initialized = true;
    return ODX_OK;
}

odx_status_t odx_arq_send_reset(odx_arq_t *arq) {
    if ((arq == NULL) || !arq->initialized) { return ODX_ERR_INVALID_ARG; }
    uint8_t prev_tag = odx_arq_epoch_tag(arq->local_epoch_id);
    do {
        arq->local_epoch_id++;
    } while ((arq->local_epoch_id == 0U) || (odx_arq_epoch_tag(arq->local_epoch_id) == prev_tag));
    odx_arq_reset_state(arq, 0U, true);
    odx_status_t st = odx_arq_emit_control(arq, ODX_ARQ_PKT_RST_SYN, false);
    arq->rst_syn_pending = (st == ODX_ERR_TX_BUSY);
    return ((st == ODX_OK) || (st == ODX_ERR_TX_BUSY)) ? ODX_OK : st;
}

static odx_arq_tx_slot_t *odx_arq_queue_tx_slot(odx_arq_t *arq, const uint8_t *data, uint16_t chunk, uint32_t now_ms,
                                                uint8_t *out_seq) {
    uint8_t seq = arq->snd_nxt;
    uint8_t idx = (uint8_t)(seq % arq->cfg.window_size);
    odx_arq_tx_slot_t *s = &arq->tx_slots[idx];
    memset(s, 0, sizeof(*s));
    s->len = chunk;
    s->seq = seq;
    s->active = true;
    s->pending_tx = true;
    s->tx_started_ms = now_ms;
    s->last_tx_ms = now_ms;
    memcpy(arq->cfg.tx_slots_buf + ((size_t)idx * (size_t)arq->cfg.slot_mtu), data, chunk);
    arq->snd_nxt++;
    arq->stats.data_tx++;
    *out_seq = seq;
    return s;
}

static bool odx_arq_write_one_chunk(odx_arq_t *arq, const uint8_t *data, uint16_t len, uint32_t now_ms,
                                    uint16_t *accepted, int32_t *err_ret) {
    if ((uint8_t)(arq->snd_nxt - arq->snd_una) >= arq->cfg.window_size) { return false; }
    uint16_t rem = (uint16_t)(len - *accepted);
    uint16_t chunk = (rem > arq->cfg.slot_mtu) ? arq->cfg.slot_mtu : rem;
    uint8_t seq = 0U;
    odx_arq_tx_slot_t *s = odx_arq_queue_tx_slot(arq, data + *accepted, chunk, now_ms, &seq);
    if (arq->raw_tx_len == 0U) {
        odx_status_t sst = odx_arq_send_data_slot(arq, seq, false, now_ms);
        if (sst != ODX_OK) {
            memset(s, 0, sizeof(*s));
            arq->snd_nxt--;
            arq->stats.data_tx--;
            *err_ret = (*accepted > 0U) ? (int32_t)(*accepted) : (int32_t)sst;
            return false;
        }
    }
    *accepted = (uint16_t)(*accepted + chunk);
    return true;
}

static int32_t odx_arq_write_loop(odx_arq_t *arq, const uint8_t *data, uint16_t len, uint32_t now_ms) {
    uint16_t accepted = 0U;
    int32_t err_ret = 0;
    while (accepted < len) {
        if (!odx_arq_write_one_chunk(arq, data, len, now_ms, &accepted, &err_ret)) {
            return (err_ret != 0) ? err_ret : (int32_t)accepted;
        }
    }
    return (int32_t)accepted;
}

int32_t odx_arq_write(void *ctx, const uint8_t *data, uint16_t len) {
    odx_arq_t *arq = (odx_arq_t *)ctx;
    if ((arq == NULL) || !arq->initialized || ((len > 0U) && (data == NULL))) { return (int32_t)ODX_ERR_INVALID_ARG; }
    if (len == 0U) { return 0; }
    bool unused_clk = false;
    uint32_t now_ms = odx_arq_now_ms(arq, &unused_clk);
    odx_status_t pst = odx_arq_pump_tx(arq, now_ms);
    if (pst != ODX_OK) { return (int32_t)pst; }
    return odx_arq_write_loop(arq, data, len, now_ms);
}

const odx_pipe_io_t *odx_arq_upper_pipe_io(void) {
    static const odx_pipe_io_t k_upper_io = {odx_arq_write, odx_arq_upper_get_tick_ms, NULL};
    return &k_upper_io;
}

static bool odx_arq_tr_is_ready(void *ctx) {
    const odx_arq_t *arq = (const odx_arq_t *)ctx;
    return (arq != NULL) && arq->initialized;
}

static int32_t odx_arq_tr_poll(void *ctx, void *link_ptr, uint32_t now_ms) {
    (void)link_ptr;
    odx_arq_t *arq = (odx_arq_t *)ctx;
    if ((arq == NULL) || !arq->initialized) { return (int32_t)ODX_ERR_INVALID_ARG; }
    return (int32_t)odx_arq_poll(arq, now_ms);
}

odx_transport_t odx_arq_transport(void) {
    odx_transport_t tr = {NULL,
                          odx_arq_write,
                          odx_arq_tr_poll,
                          odx_arq_upper_get_tick_ms,
                          NULL,
                          odx_arq_tr_is_ready,
                          ODX_TRANSPORT_CAP_RELIABLE_PIPE};
    return tr;
}

odx_status_t odx_arq_get_stats(const odx_arq_t *arq, odx_arq_stats_t *out_stats) {
    if ((arq == NULL) || !arq->initialized || (out_stats == NULL)) { return ODX_ERR_INVALID_ARG; }
    *out_stats = arq->stats;
    return ODX_OK;
}
