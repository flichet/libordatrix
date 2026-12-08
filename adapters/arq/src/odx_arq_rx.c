/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_arq_internal.h"

#include <string.h>

#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"

static void odx_arq_rx_drop(odx_arq_t *arq, size_t n) {
    if (n >= arq->raw_rx_count) {
        arq->raw_rx_count = 0U;
        arq->raw_rx_off = 0U;
        arq->raw_rx_has_byte_ms = false;
        return;
    }
    arq->raw_rx_count -= n;
    arq->raw_rx_off += n;
    if (arq->raw_rx_off >= arq->cfg.raw_rx_cap) { arq->raw_rx_off -= arq->cfg.raw_rx_cap; }
}

static void odx_arq_buf_reverse(uint8_t *buf, size_t n) {
    for (size_t i = 0U, j = n; i + 1U < j; ++i) {
        --j;
        uint8_t tmp = buf[i];
        buf[i] = buf[j];
        buf[j] = tmp;
    }
}

static void odx_arq_rx_linearize(odx_arq_t *arq, size_t seg_a) {
    size_t cap = arq->cfg.raw_rx_cap;
    uint8_t *buf = arq->cfg.raw_rx_buf;
    size_t seg_b = arq->raw_rx_count - seg_a;
    if (arq->raw_rx_count <= arq->raw_rx_off) {
        for (size_t i = seg_b; i > 0U; --i) {
            buf[seg_a + i - 1U] = buf[i - 1U];
        }
        memcpy(buf, buf + arq->raw_rx_off, seg_a);
        arq->raw_rx_off = 0U;
        return;
    }
    odx_arq_buf_reverse(buf, arq->raw_rx_off);
    odx_arq_buf_reverse(buf + arq->raw_rx_off, seg_a);
    odx_arq_buf_reverse(buf, cap);
    arq->raw_rx_off = 0U;
}

static void odx_arq_advance_una(odx_arq_t *arq, uint8_t adv, uint32_t now_ms, bool has_clock) {
    bool any_retx = false;
    for (uint8_t i = 0U; i < adv; ++i) {
        uint8_t sseq = (uint8_t)(arq->snd_una + i);
        odx_arq_tx_slot_t *s = &arq->tx_slots[sseq % arq->cfg.window_size];
        if (s->retransmitted) { any_retx = true; }
        if ((i == (uint8_t)(adv - 1U)) && has_clock && !any_retx && !s->retransmitted && !s->rtt_sampled) {
            odx_arq_update_rtt(arq, (uint32_t)(now_ms - s->tx_started_ms));
            s->rtt_sampled = true;
        }
        memset(s, 0, sizeof(*s));
    }
}

static void odx_arq_apply_sack_mask(odx_arq_t *arq, uint8_t sack_mask, uint8_t in_flight, uint32_t now_ms,
                                    bool has_clock) {
    for (uint8_t b = 0U; b < 7U; ++b) {
        if (((sack_mask & (uint8_t)(1U << b)) == 0U) || ((uint8_t)(b + 1U) >= in_flight)) { continue; }
        uint8_t sseq = (uint8_t)(arq->snd_una + 1U + b);
        odx_arq_tx_slot_t *s = &arq->tx_slots[sseq % arq->cfg.window_size];
        if (!s->sacked) {
            s->sacked = true;
            arq->stats.sack_blocks_rx++;
            if (has_clock && !s->retransmitted && !s->rtt_sampled) {
                odx_arq_update_rtt(arq, (uint32_t)(now_ms - s->tx_started_ms));
                s->rtt_sampled = true;
            }
        }
    }
}

static uint8_t odx_arq_count_higher_sacked(const odx_arq_t *arq, uint8_t start_i, uint8_t in_flight) {
    uint8_t higher_sacked = 0U;
    for (uint8_t j = (uint8_t)(start_i + 1U); j < in_flight; ++j) {
        uint8_t hseq = (uint8_t)(arq->snd_una + j);
        if (arq->tx_slots[hseq % arq->cfg.window_size].sacked) { higher_sacked++; }
    }
    return higher_sacked;
}

static void odx_arq_fast_retx_sack(odx_arq_t *arq, uint8_t in_flight, uint32_t now_ms) {
    uint8_t thresh = (arq->cfg.window_size <= 2U) ? 1U : 2U;
    for (uint8_t i = 0U; i < in_flight; ++i) {
        uint8_t sseq = (uint8_t)(arq->snd_una + i);
        odx_arq_tx_slot_t *s = &arq->tx_slots[sseq % arq->cfg.window_size];
        if (s->sacked || s->fast_retx_done || s->pending_tx) { continue; }
        if (odx_arq_count_higher_sacked(arq, i, in_flight) >= thresh) {
            s->fast_retx_done = true;
            s->retransmitted = true;
            arq->stats.data_retx_fast_sack++;
            (void)odx_arq_send_data_slot(arq, sseq, true, now_ms);
        }
    }
}

void odx_arq_process_ack_sack(odx_arq_t *arq, const odx_arq_hdr_t *hdr, uint32_t now_ms, bool has_clock) {
    uint8_t in_flight = (uint8_t)(arq->snd_nxt - arq->snd_una);
    uint8_t adv = (uint8_t)(hdr->ack_seq - arq->snd_una);
    if (adv > in_flight) { return; }
    odx_arq_advance_una(arq, adv, now_ms, has_clock);
    arq->snd_una = hdr->ack_seq;
    in_flight = (uint8_t)(arq->snd_nxt - arq->snd_una);
    if ((hdr->sack_mask != 0U) && (in_flight > 1U)) {
        odx_arq_apply_sack_mask(arq, hdr->sack_mask, in_flight, now_ms, has_clock);
        odx_arq_fast_retx_sack(arq, in_flight, now_ms);
    }
}

static void odx_arq_handle_rst_syn(odx_arq_t *arq, const odx_arq_hdr_t *hdr) {
    if (arq->peer_epoch_known || (arq->rcv_nxt != 0U) || (arq->snd_una != 0U) || (arq->snd_nxt != 0U)) {
        arq->stats.epoch_resets++;
        odx_arq_reset_state(arq, hdr->epoch_id, true);
    } else {
        arq->peer_epoch_id = hdr->epoch_id;
        arq->peer_epoch_known = true;
    }
    arq->rst_ack_pending = (odx_arq_emit_control(arq, ODX_ARQ_PKT_RST_ACK, true) == ODX_ERR_TX_BUSY);
}

static bool odx_arq_sync_peer_epoch(odx_arq_t *arq, const odx_arq_hdr_t *hdr) {
    uint8_t my_tag = odx_arq_epoch_tag(arq->local_epoch_id);
    if ((hdr->peer_tag != 0U) && ((hdr->peer_tag != my_tag) || (!arq->peer_epoch_known && !arq->ever_tx))) {
        if (hdr->peer_tag == my_tag) {
            do {
                arq->local_epoch_id++;
            } while ((arq->local_epoch_id == 0U) || (odx_arq_epoch_tag(arq->local_epoch_id) == hdr->peer_tag));
        }
        arq->rst_syn_pending = (odx_arq_emit_control(arq, ODX_ARQ_PKT_RST_SYN, false) == ODX_ERR_TX_BUSY);
        return false;
    }
    if (!arq->peer_epoch_known) {
        arq->peer_epoch_id = hdr->epoch_id;
        arq->peer_epoch_known = true;
    } else if (hdr->epoch_id != arq->peer_epoch_id) {
        arq->stats.epoch_resets++;
        odx_arq_reset_state(arq, hdr->epoch_id, true);
    }
    return true;
}

static void odx_arq_deliver_in_order(odx_arq_t *arq, const odx_arq_hdr_t *hdr, const uint8_t *payload, uint32_t now_ms,
                                     bool has_clock) {
    arq->stats.data_rx++;
    arq->rcv_nxt++;
    arq->rx_contiguous_since_ack++;
    arq->ack_pending = true;
    arq->cfg.on_deliver_bytes(arq->cfg.app_ctx, payload, hdr->payload_len);
    for (;;) {
        uint8_t nidx = (uint8_t)(arq->rcv_nxt % arq->cfg.window_size);
        odx_arq_rx_slot_t *rs = &arq->rx_slots[nidx];
        if (!rs->occupied) { break; }
        uint16_t rlen = rs->len;
        rs->occupied = false;
        arq->rcv_nxt++;
        arq->rx_contiguous_since_ack++;
        arq->ack_pending = true;
        arq->cfg.on_deliver_bytes(arq->cfg.app_ctx, arq->cfg.rx_slots_buf + ((size_t)nidx * (size_t)arq->cfg.slot_mtu),
                                  rlen);
    }
    uint8_t half_win = (uint8_t)((arq->cfg.window_size + 1U) / 2U);
    bool need_now = ((hdr->flags & ODX_ARQ_FLAG_NEED_ACK) != 0U) || (arq->rx_contiguous_since_ack >= half_win) ||
                    (arq->cfg.ack_delay_ms == 0U) || !has_clock;
    if (need_now) {
        arq->ack_timer_armed = false;
        (void)odx_arq_emit_control(arq, ODX_ARQ_PKT_ACK, true);
    } else if (!arq->ack_timer_armed) {
        arq->ack_timer_armed = true;
        arq->ack_pending_since_ms = now_ms;
    }
}

static void odx_arq_store_ooo(odx_arq_t *arq, const odx_arq_hdr_t *hdr, const uint8_t *payload) {
    uint8_t idx = (uint8_t)(hdr->seq % arq->cfg.window_size);
    odx_arq_rx_slot_t *rs = &arq->rx_slots[idx];
    if (rs->occupied && (rs->seq == hdr->seq)) {
        arq->stats.dup_rx++;
    } else {
        arq->stats.data_rx++;
        arq->stats.out_of_order_rx++;
        rs->seq = hdr->seq;
        rs->len = hdr->payload_len;
        rs->occupied = true;
        memcpy(arq->cfg.rx_slots_buf + ((size_t)idx * (size_t)arq->cfg.slot_mtu), payload, hdr->payload_len);
    }
    arq->ack_pending = true;
    arq->ack_timer_armed = false;
    (void)odx_arq_emit_control(arq, ODX_ARQ_PKT_ACK, true);
}

void odx_arq_handle_rx_frame(odx_arq_t *arq, const odx_arq_hdr_t *hdr, const uint8_t *payload, uint32_t now_ms) {
    uint8_t pkt_type = (uint8_t)(hdr->flags & ODX_ARQ_TYPE_MASK);
    bool has_clock = false;
    (void)odx_arq_now_ms(arq, &has_clock);

    if (pkt_type == ODX_ARQ_PKT_RST_SYN) {
        odx_arq_handle_rst_syn(arq, hdr);
        return;
    }
    if (!odx_arq_sync_peer_epoch(arq, hdr)) { return; }

    if ((hdr->flags & ODX_ARQ_FLAG_ACK_VALID) != 0U) { odx_arq_process_ack_sack(arq, hdr, now_ms, has_clock); }
    if ((pkt_type != ODX_ARQ_PKT_DATA) || (payload == NULL) || (hdr->payload_len == 0U)) { return; }

    uint8_t diff = (uint8_t)(hdr->seq - arq->rcv_nxt);
    if (diff >= arq->cfg.window_size) {
        if (diff >= 128U) { arq->stats.dup_rx++; }
        arq->ack_pending = true;
        arq->ack_timer_armed = false;
        (void)odx_arq_emit_control(arq, ODX_ARQ_PKT_ACK, true);
        return;
    }
    if (diff == 0U) {
        odx_arq_deliver_in_order(arq, hdr, payload, now_ms, has_clock);
        return;
    }
    odx_arq_store_ooo(arq, hdr, payload);
}

static bool odx_arq_match_pkt_crc(const odx_arq_t *arq, size_t body_len, uint8_t crc_sz, uint32_t calc) {
    const uint8_t *buf = arq->cfg.raw_rx_buf;
    size_t cap = arq->cfg.raw_rx_cap;
    size_t pos =
        ((arq->raw_rx_off + body_len) >= cap) ? (arq->raw_rx_off + body_len - cap) : (arq->raw_rx_off + body_len);
    uint8_t raw[4] = {0U, 0U, 0U, 0U};
    for (uint8_t i = 0U; i < crc_sz; ++i) {
        raw[i] = buf[pos];
        if (++pos >= cap) { pos = 0U; }
    }
    if (crc_sz == 1U) { return (uint8_t)(calc & 0xFFU) == raw[0]; }
    if (crc_sz == 2U) { return (uint16_t)(calc & 0xFFFFU) == odx_le_read_u16(raw); }
    return calc == odx_le_read_u32(raw);
}

static bool odx_arq_check_pkt_crc(odx_arq_t *arq, const odx_arq_hdr_t *hdr, size_t *seg_a_io) {
    odx_crc_profile_t prof = (odx_crc_profile_t)((hdr->flags & ODX_ARQ_CRC_MASK) >> ODX_ARQ_CRC_SHIFT);
    if (prof != arq->cfg.crc_profile) { return false; }
    uint8_t crc_sz = odx_crc_profile_size(prof);
    size_t body_len = (size_t)ODX_ARQ_HDR_SIZE + (size_t)hdr->payload_len;
    odx_crc_fn_t crc_fn = odx_pipe_io_crc_fn(arq->cfg.raw_io);
    if ((crc_fn != NULL) && (*seg_a_io < body_len)) {
        odx_arq_rx_linearize(arq, *seg_a_io);
        *seg_a_io = arq->raw_rx_count;
    }
    const uint8_t *buf = arq->cfg.raw_rx_buf;
    uint32_t calc = 0U;
    if (body_len <= *seg_a_io) {
        calc = (crc_fn != NULL) ? crc_fn(prof, buf + arq->raw_rx_off, body_len)
                                : odx_crc_compute(prof, buf + arq->raw_rx_off, body_len);
    } else {
        calc = odx_crc_compute_2seg(prof, buf + arq->raw_rx_off, *seg_a_io, buf, body_len - *seg_a_io);
    }
    return odx_arq_match_pkt_crc(arq, body_len, crc_sz, calc);
}

static bool odx_arq_validate_hdr_bytes(const odx_arq_t *arq, const uint8_t *hptr, odx_arq_hdr_t *out_hdr) {
    uint8_t pkt_type = (uint8_t)(hptr[2] & ODX_ARQ_TYPE_MASK);
    uint16_t pay_len = odx_le_read_u16(&hptr[8]);
    uint16_t epoch = odx_le_read_u16(&hptr[6]);
    bool len_ok =
        (pkt_type == ODX_ARQ_PKT_DATA) ? ((pay_len >= 1U) && (pay_len <= arq->cfg.slot_mtu)) : (pay_len == 0U);
    if (((hptr[2] & ODX_ARQ_FLAG_RESERVED_MASK) != 0U) || (epoch == 0U) || !len_ok ||
        (odx_crc8_fast(hptr, 11U) != hptr[11])) {
        return false;
    }
    odx_arq_hdr_t hdr = {hptr[2], hptr[3], hptr[4], hptr[5], hptr[10], epoch, pay_len};
    *out_hdr = hdr;
    return true;
}

static bool odx_arq_try_decode_hdr(odx_arq_t *arq, odx_arq_hdr_t *hdr, size_t *out_seg_a, bool *drained) {
    size_t cap = arq->cfg.raw_rx_cap;
    if (arq->cfg.raw_rx_buf[arq->raw_rx_off] != 0x41U) {
        arq->stats.resync_bytes++;
        odx_arq_rx_drop(arq, 1U);
        return false;
    }
    if (arq->raw_rx_count < 2U) {
        *drained = false;
        return false;
    }
    uint8_t b1 = arq->cfg.raw_rx_buf[((arq->raw_rx_off + 1U) < cap) ? (arq->raw_rx_off + 1U) : 0U];
    if (b1 != 0x51U) {
        arq->stats.resync_bytes++;
        odx_arq_rx_drop(arq, 1U);
        return false;
    }
    if (arq->raw_rx_count < ODX_ARQ_HDR_SIZE) {
        *drained = false;
        return false;
    }
    size_t seg_a = (arq->raw_rx_off + arq->raw_rx_count <= cap) ? arq->raw_rx_count : (cap - arq->raw_rx_off);
    const uint8_t *hptr = arq->cfg.raw_rx_buf + arq->raw_rx_off;
    uint8_t hraw[ODX_ARQ_HDR_SIZE];
    if (seg_a < ODX_ARQ_HDR_SIZE) {
        memcpy(hraw, hptr, seg_a);
        memcpy(hraw + seg_a, arq->cfg.raw_rx_buf, ODX_ARQ_HDR_SIZE - seg_a);
        hptr = hraw;
    }
    if (!odx_arq_validate_hdr_bytes(arq, hptr, hdr)) {
        arq->stats.bad_crc_drops++;
        arq->stats.resync_bytes++;
        odx_arq_rx_drop(arq, 1U);
        return false;
    }
    *out_seg_a = seg_a;
    return true;
}

static bool odx_arq_step_raw_pkt(odx_arq_t *arq, uint32_t now_ms, bool *drained) {
    odx_arq_hdr_t hdr;
    size_t seg_a = 0U;
    if (!odx_arq_try_decode_hdr(arq, &hdr, &seg_a, drained)) { return *drained; }
    size_t total_len = (size_t)ODX_ARQ_HDR_SIZE + (size_t)hdr.payload_len + (size_t)arq->crc_size;
    if (arq->raw_rx_count < total_len) {
        *drained = false;
        return false;
    }
    if (!odx_arq_check_pkt_crc(arq, &hdr, &seg_a)) {
        arq->stats.bad_crc_drops++;
        arq->stats.resync_bytes++;
        odx_arq_rx_drop(arq, 1U);
        return true;
    }
    if (seg_a < total_len) { odx_arq_rx_linearize(arq, seg_a); }
    const uint8_t *payload = (hdr.payload_len > 0U) ? (arq->cfg.raw_rx_buf + arq->raw_rx_off + ODX_ARQ_HDR_SIZE) : NULL;
    odx_arq_handle_rx_frame(arq, &hdr, payload, now_ms);
    if (!arq->raw_rx_parsing) {
        *drained = false;
        return false;
    }
    odx_arq_rx_drop(arq, total_len);
    return true;
}

static bool odx_arq_parse_raw(odx_arq_t *arq, uint32_t now_ms) {
    if (arq->raw_rx_parsing) { return false; }
    arq->raw_rx_parsing = true;
    bool drained = true;
    while (arq->raw_rx_count > 0U) {
        if (!odx_arq_step_raw_pkt(arq, now_ms, &drained)) { break; }
    }
    arq->raw_rx_parsing = false;
    return drained;
}

static void odx_arq_check_rx_stall(odx_arq_t *arq, uint32_t now_ms) {
    if (arq->raw_rx_parsing || (arq->raw_rx_count == 0U)) { return; }
    if (!arq->raw_rx_has_byte_ms) {
        arq->raw_rx_last_byte_ms = now_ms;
        arq->raw_rx_has_byte_ms = true;
        return;
    }
    if ((uint32_t)(now_ms - arq->raw_rx_last_byte_ms) >= arq->cfg.rx_assembly_timeout_ms) {
        arq->stats.bad_crc_drops++;
        arq->stats.resync_bytes++;
        odx_arq_rx_drop(arq, 1U);
        if (arq->raw_rx_count > 0U) {
            arq->raw_rx_last_byte_ms = now_ms;
            arq->raw_rx_has_byte_ms = true;
        }
        (void)odx_arq_parse_raw(arq, now_ms);
    }
}

static void odx_arq_write_rx_ring(odx_arq_t *arq, const uint8_t *data, size_t len, size_t *offset, size_t avail) {
    size_t cap = arq->cfg.raw_rx_cap;
    size_t rem = len - *offset;
    size_t chunk = (rem < avail) ? rem : avail;
    size_t wpos = arq->raw_rx_off + arq->raw_rx_count;
    if (wpos >= cap) { wpos -= cap; }
    size_t first = ((wpos + chunk) <= cap) ? chunk : (cap - wpos);
    memcpy(arq->cfg.raw_rx_buf + wpos, data + *offset, first);
    if (chunk > first) { memcpy(arq->cfg.raw_rx_buf, data + *offset + first, chunk - first); }
    arq->raw_rx_count += chunk;
    *offset += chunk;
}

odx_status_t odx_arq_feed_raw(odx_arq_t *arq, const uint8_t *data, size_t len) {
    if ((arq == NULL) || !arq->initialized || ((len > 0U) && (data == NULL))) { return ODX_ERR_INVALID_ARG; }
    bool has_clock = false;
    uint32_t now_ms = odx_arq_now_ms(arq, &has_clock);
    if (has_clock) { odx_arq_check_rx_stall(arq, now_ms); }
    size_t cap = arq->cfg.raw_rx_cap;
    size_t offset = 0U;
    while (offset < len) {
        size_t avail = cap - arq->raw_rx_count;
        if (arq->raw_rx_parsing && ((len - offset) > avail)) { return ODX_ERR_BUFFER_TOO_SMALL; }
        odx_arq_write_rx_ring(arq, data, len, &offset, avail);
        if (has_clock) {
            arq->raw_rx_last_byte_ms = now_ms;
            arq->raw_rx_has_byte_ms = true;
        }
        (void)odx_arq_parse_raw(arq, now_ms);
    }
    return odx_arq_pump_tx(arq, now_ms);
}

odx_status_t odx_arq_poll(odx_arq_t *arq, uint32_t now_ms) {
    if ((arq == NULL) || !arq->initialized) { return ODX_ERR_INVALID_ARG; }
    arq->last_poll_ms = now_ms;
    arq->has_poll_clock = true;
    odx_status_t st = odx_arq_pump_tx(arq, now_ms);
    if (st != ODX_OK) { return st; }
    odx_arq_check_rx_stall(arq, now_ms);
    if (arq->ack_pending &&
        (!arq->ack_timer_armed || ((uint32_t)(now_ms - arq->ack_pending_since_ms) >= arq->cfg.ack_delay_ms))) {
        st = odx_arq_emit_control(arq, ODX_ARQ_PKT_ACK, true);
        if ((st != ODX_OK) && (st != ODX_ERR_TX_BUSY)) { return st; }
    }
    return odx_arq_poll_tx_timeouts(arq, now_ms);
}
