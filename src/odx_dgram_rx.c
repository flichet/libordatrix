/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_dgram.h"

#include <string.h>

#include "ordatrix/odx_endian.h"

static void odx_dgram_rx_reset_frag(odx_dgram_rx_t *rx, bool count_incomplete) {
    if (count_incomplete && rx->frag_active && !rx->frag_complete) { rx->stats.frames_dropped_frag++; }
    rx->frag_active = false;
    rx->frag_complete = false;
    rx->frag_group_id = 0U;
    rx->frag_schema_id = 0U;
    rx->frag_total_size = 0U;
    rx->frag_part_total = 0U;
    rx->frag_tick_ms = 0U;
    rx->frag_part_mask = 0ULL;
}

static bool odx_dgram_rx_track_seq(odx_dgram_rx_t *rx, uint32_t seq) {
    if (!rx->has_seq) {
        rx->has_seq = true;
        rx->last_seq = seq;
        rx->seen_mask = 1ULL;
        return true;
    }

    uint32_t delta = seq - rx->last_seq;
    if ((delta > 0U) && (delta < 0x80000000U)) {
        rx->stats.packets_lost += (uint64_t)(delta - 1U);
        if (delta >= 64U) {
            rx->seen_mask = 1ULL;
        } else {
            rx->seen_mask = (rx->seen_mask << delta) | 1ULL;
        }
        rx->last_seq = seq;
        return true;
    }

    uint32_t ago = rx->last_seq - seq;
    if (ago >= 64U) {
        rx->stats.packets_too_old++;
        return false;
    }

    uint64_t bit = 1ULL << ago;
    if ((rx->seen_mask & bit) != 0ULL) {
        rx->stats.packets_duplicated++;
        return false;
    }

    rx->seen_mask |= bit;
    rx->stats.packets_reordered++;
    if (rx->stats.packets_lost > 0ULL) { rx->stats.packets_lost--; }
    return true;
}

static bool odx_dgram_rx_check_ttl(odx_dgram_rx_t *rx, uint32_t rx_now_ms, uint32_t pkt_tick_ms, uint16_t ttl_ms) {
    uint32_t cur_offset = rx_now_ms - pkt_tick_ms;
    if (!rx->has_clock_offset) {
        rx->has_clock_offset = true;
        rx->base_offset_ms = cur_offset;
        return true;
    }

    uint32_t diff = cur_offset - rx->base_offset_ms;
    if (diff > 0x80000000U) {
        rx->base_offset_ms = cur_offset;
        return true;
    }
    if (ttl_ms == 0U) { return true; }
    return diff <= (uint32_t)ttl_ms;
}

static odx_status_t odx_dgram_rx_handle_batch(odx_dgram_rx_t *rx, const odx_hdr_t *hdr, const uint8_t *payload,
                                              uint32_t rx_now_ms) {
    if (hdr->payload_len < ODX_DGRAM_BATCH_HDR_SIZE) {
        rx->stats.frames_bad_payload++;
        return ODX_ERR_BAD_LENGTH;
    }

    uint16_t rec_size = odx_le_read_u16(&payload[0]);
    uint16_t rec_count = odx_le_read_u16(&payload[2]);
    uint16_t ttl_ms = odx_le_read_u16(&payload[4]);

    uint16_t overhead =
        (uint16_t)odx_frame_overhead(odx_flags_get_crc_profile(hdr->flags)) + (uint16_t)odx_hdr_addr_size(hdr->flags);
    uint16_t batch_max_rec =
        (uint16_t)(rx->effective_max_frame - overhead - ODX_DGRAM_BATCH_HDR_SIZE - ODX_DGRAM_BATCH_REC_HDR_SIZE);
    if ((rec_size == 0U) || (rec_size > batch_max_rec) || (rec_count == 0U)) {
        rx->stats.frames_bad_payload++;
        return ODX_ERR_BAD_LENGTH;
    }

    uint32_t entry_size = (uint32_t)ODX_DGRAM_BATCH_REC_HDR_SIZE + (uint32_t)rec_size;
    uint32_t expected_len = (uint32_t)ODX_DGRAM_BATCH_HDR_SIZE + (uint32_t)rec_count * entry_size;
    if ((uint32_t)hdr->payload_len != expected_len) {
        rx->stats.frames_bad_payload++;
        return ODX_ERR_BAD_LENGTH;
    }

    if (!odx_dgram_rx_check_ttl(rx, rx_now_ms, hdr->tick_ms, ttl_ms)) {
        rx->stats.frames_stale++;
        return ODX_ERR_STALE;
    }

    const uint8_t *cursor = payload + ODX_DGRAM_BATCH_HDR_SIZE;
    for (uint16_t i = 0U; i < rec_count; ++i) {
        odx_hdr_t rec_hdr = *hdr;
        rec_hdr.tick_ms = odx_le_read_u32(cursor);
        const uint8_t *rec_data = cursor + ODX_DGRAM_BATCH_REC_HDR_SIZE;
        if ((rx->cfg.callbacks != NULL) && (rx->cfg.callbacks->on_telemetry != NULL)) {
            rx->cfg.callbacks->on_telemetry(rx->cfg.app_ctx, &rec_hdr, rec_data, rec_size);
        }
        rx->stats.records_ok++;
        cursor += entry_size;
    }
    return ODX_OK;
}

typedef struct {
    uint32_t group_id;
    uint32_t offset;
    uint16_t total_size;
    uint16_t part_idx;
    uint16_t part_total;
    uint16_t ttl_ms;
    uint16_t chunk_len;
} odx_dgram_frag_meta_t;

static odx_status_t odx_dgram_rx_parse_frag(odx_dgram_rx_t *rx, const odx_hdr_t *hdr, const uint8_t *payload,
                                            odx_dgram_frag_meta_t *m) {
    if (hdr->payload_len <= ODX_DGRAM_FRAG_HDR_SIZE) {
        rx->stats.frames_bad_payload++;
        return ODX_ERR_BAD_LENGTH;
    }
    m->group_id = odx_le_read_u32(&payload[0]);
    m->total_size = odx_le_read_u16(&payload[4]);
    m->part_idx = odx_le_read_u16(&payload[6]);
    m->part_total = odx_le_read_u16(&payload[8]);
    m->ttl_ms = odx_le_read_u16(&payload[10]);
    m->chunk_len = (uint16_t)(hdr->payload_len - ODX_DGRAM_FRAG_HDR_SIZE);

    if ((m->total_size == 0U) || (m->part_total == 0U) || (m->part_total > ODX_DGRAM_MAX_FRAG_PARTS) ||
        (m->part_idx >= m->part_total)) {
        rx->stats.frames_bad_payload++;
        return ODX_ERR_BAD_LENGTH;
    }
    uint16_t overhead =
        (uint16_t)odx_frame_overhead(odx_flags_get_crc_profile(hdr->flags)) + (uint16_t)odx_hdr_addr_size(hdr->flags);
    uint32_t max_data = (uint32_t)(rx->effective_max_frame - overhead - ODX_DGRAM_FRAG_HDR_SIZE);
    uint16_t expected_parts = (uint16_t)(((uint32_t)m->total_size + max_data - 1U) / max_data);
    m->offset = (uint32_t)m->part_idx * max_data;
    uint32_t expected_chunk = (m->part_idx + 1U < m->part_total) ? max_data : ((uint32_t)m->total_size - m->offset);
    if ((m->part_total != expected_parts) || ((uint32_t)m->chunk_len != expected_chunk)) {
        rx->stats.frames_bad_payload++;
        return ODX_ERR_BAD_LENGTH;
    }
    return ODX_OK;
}

static odx_status_t odx_dgram_rx_accept_frag(odx_dgram_rx_t *rx, const odx_hdr_t *hdr, const odx_dgram_frag_meta_t *m) {
    if (!rx->frag_active || (rx->frag_group_id != m->group_id)) {
        odx_dgram_rx_reset_frag(rx, true);
        rx->frag_active = true;
        rx->frag_complete = false;
        rx->frag_group_id = m->group_id;
        rx->frag_schema_id = hdr->schema_or_cmd;
        rx->frag_total_size = m->total_size;
        rx->frag_part_total = m->part_total;
        rx->frag_tick_ms = hdr->tick_ms;
        rx->frag_part_mask = 0ULL;
        return ODX_OK;
    }
    if ((rx->frag_schema_id != hdr->schema_or_cmd) || (rx->frag_total_size != m->total_size) ||
        (rx->frag_part_total != m->part_total)) {
        rx->stats.frames_dropped_frag++;
        return ODX_ERR_BAD_LENGTH;
    }
    return rx->frag_complete ? ODX_ERR_STALE : ODX_OK;
}

static odx_status_t odx_dgram_rx_handle_frag(odx_dgram_rx_t *rx, const odx_hdr_t *hdr, const uint8_t *payload,
                                             uint32_t rx_now_ms) {
    odx_dgram_frag_meta_t m;
    odx_status_t st = odx_dgram_rx_parse_frag(rx, hdr, payload, &m);
    if (st != ODX_OK) { return st; }
    if (!odx_dgram_rx_check_ttl(rx, rx_now_ms, hdr->tick_ms, m.ttl_ms)) {
        rx->stats.frames_stale++;
        return ODX_ERR_STALE;
    }
    if ((rx->cfg.reasm_buf == NULL) || (m.total_size > rx->cfg.reasm_buf_cap)) {
        rx->stats.frames_dropped_frag++;
        return ODX_ERR_BUFFER_TOO_SMALL;
    }
    st = odx_dgram_rx_accept_frag(rx, hdr, &m);
    if (st == ODX_ERR_STALE) { return ODX_OK; }
    if (st != ODX_OK) { return st; }

    memcpy(rx->cfg.reasm_buf + m.offset, payload + ODX_DGRAM_FRAG_HDR_SIZE, m.chunk_len);
    rx->frag_part_mask |= (1ULL << m.part_idx);

    uint64_t complete_mask = (~0ULL) >> (64U - m.part_total);
    if (rx->frag_part_mask == complete_mask) {
        rx->frag_complete = true;
        if ((rx->cfg.callbacks != NULL) && (rx->cfg.callbacks->on_telemetry != NULL)) {
            odx_hdr_t rec_hdr = *hdr;
            rec_hdr.tick_ms = rx->frag_tick_ms;
            rx->cfg.callbacks->on_telemetry(rx->cfg.app_ctx, &rec_hdr, rx->cfg.reasm_buf, m.total_size);
        }
        rx->stats.records_ok++;
    }
    return ODX_OK;
}

static void odx_dgram_rx_apply_limits(odx_dgram_rx_t *rx, uint16_t effective, odx_crc_profile_t profile,
                                      bool strict_hd6) {
    rx->crc_profile = profile;
    rx->strict_hd6 = strict_hd6;
    rx->effective_max_frame = effective;
    rx->effective_max_payload = (uint16_t)(effective - odx_frame_overhead(profile));
    rx->effective_batch_max_rec =
        (uint16_t)(rx->effective_max_payload - ODX_DGRAM_BATCH_HDR_SIZE - ODX_DGRAM_BATCH_REC_HDR_SIZE);
    rx->effective_frag_max_data = (uint16_t)(rx->effective_max_payload - ODX_DGRAM_FRAG_HDR_SIZE);
}

odx_status_t odx_dgram_rx_init(odx_dgram_rx_t *rx, const odx_dgram_rx_cfg_t *cfg) {
    if ((rx == NULL) || (cfg == NULL)) { return ODX_ERR_INVALID_ARG; }
    uint16_t effective = odx_channel_effective_max_frame(ODX_CHANNEL_DGRAM, cfg->max_frame_size);
    if (effective == 0U) { return ODX_ERR_INVALID_ARG; }
    memset(rx, 0, sizeof(*rx));
    rx->cfg = *cfg;
    odx_dgram_rx_apply_limits(rx, effective, ODX_CRC32C, false);
    return ODX_OK;
}

odx_status_t odx_dgram_rx_configure_mtu(odx_dgram_rx_t *rx, uint16_t max_frame_size, odx_crc_profile_t profile,
                                        bool strict_hd6) {
    if (rx == NULL) { return ODX_ERR_INVALID_ARG; }
    uint8_t crc_sz = odx_crc_profile_size(profile);
    uint16_t hd_limit = odx_crc_profile_max_frame(profile, strict_hd6);
    if ((crc_sz == 0U) || (hd_limit < ODX_MIN_FRAME_SIZE)) { return ODX_ERR_INVALID_ARG; }
    uint16_t target = (max_frame_size == 0U) ? rx->effective_max_frame : max_frame_size;
    if ((target < ODX_MIN_FRAME_SIZE) || (target > ODX_MAX_FRAME_SIZE)) { return ODX_ERR_INVALID_ARG; }
    if (target > hd_limit) { target = hd_limit; }
    odx_dgram_rx_apply_limits(rx, target, profile, strict_hd6);
    return ODX_OK;
}

void odx_dgram_rx_set_local_node_id(odx_dgram_rx_t *rx, uint16_t local_node_id) {
    if (rx != NULL) { rx->local_node_id = local_node_id; }
}

static void odx_dgram_rx_notify_err(const odx_dgram_rx_t *rx, odx_status_t st, const odx_hdr_t *hdr) {
    if ((rx->cfg.callbacks != NULL) && (rx->cfg.callbacks->on_comm_error != NULL)) {
        rx->cfg.callbacks->on_comm_error(rx->cfg.app_ctx, st, hdr);
    }
}

static odx_status_t odx_dgram_rx_check_envelope(odx_dgram_rx_t *rx, const odx_hdr_t *hdr, uint16_t dst_node_id) {
    if (((hdr->flags & ODX_FLAG_ADDRESSED) != 0U) && (dst_node_id != ODX_NODE_ID_BROADCAST) &&
        (rx->local_node_id != 0U) && (dst_node_id != rx->local_node_id)) {
        return ODX_ERR_STALE;
    }
    if (odx_flags_get_crc_profile(hdr->flags) != rx->crc_profile) {
        rx->stats.frames_bad_crc++;
        odx_dgram_rx_notify_err(rx, ODX_ERR_BAD_CRC, hdr);
        return ODX_ERR_BAD_CRC;
    }
    if (((rx->cfg.expected_node_id != ODX_NODE_ID_ANY) && (hdr->node_id != rx->cfg.expected_node_id)) ||
        (rx->has_peer && (hdr->node_id != rx->peer_node_id))) {
        rx->stats.frames_bad_node++;
        odx_dgram_rx_notify_err(rx, ODX_ERR_BAD_NODE_ID, hdr);
        return ODX_ERR_BAD_NODE_ID;
    }
    return ODX_OK;
}

static void odx_dgram_rx_track_peer(odx_dgram_rx_t *rx, const odx_hdr_t *hdr) {
    if (!rx->has_peer) {
        rx->has_peer = true;
        rx->peer_node_id = hdr->node_id;
        rx->peer_boot_id = hdr->boot_id;
        return;
    }
    if (hdr->boot_id == rx->peer_boot_id) { return; }
    uint32_t old_boot = rx->peer_boot_id;
    rx->peer_boot_id = hdr->boot_id;
    rx->peer_node_id = hdr->node_id;
    rx->has_seq = false;
    rx->last_seq = 0U;
    rx->seen_mask = 0ULL;
    rx->has_clock_offset = false;
    rx->base_offset_ms = 0U;
    odx_dgram_rx_reset_frag(rx, true);
    rx->stats.peer_reboots++;
    if ((rx->cfg.callbacks != NULL) && (rx->cfg.callbacks->on_peer_reboot != NULL)) {
        rx->cfg.callbacks->on_peer_reboot(rx->cfg.app_ctx, hdr->node_id, old_boot, hdr->boot_id);
    }
}

odx_status_t odx_dgram_feed(odx_dgram_rx_t *rx, const uint8_t *datagram, uint16_t len, uint32_t rx_now_ms) {
    if ((rx == NULL) || (datagram == NULL)) { return ODX_ERR_INVALID_ARG; }

    odx_hdr_t hdr;
    uint16_t dst_node_id = 0U;
    const uint8_t *payload = NULL;
    odx_status_t st = odx_frame_validate_addressed(ODX_CHANNEL_DGRAM, rx->effective_max_frame, datagram, len, &hdr,
                                                   &dst_node_id, &payload, odx_dgram_io_crc_fn(rx->cfg.io));
    if (st != ODX_OK) {
        if (st == ODX_ERR_BAD_CRC) {
            rx->stats.frames_bad_crc++;
        } else if (st == ODX_ERR_BAD_NODE_ID) {
            rx->stats.frames_bad_node++;
        } else {
            rx->stats.frames_bad_envelope++;
        }
        odx_dgram_rx_notify_err(rx, st, NULL);
        return st;
    }
    st = odx_dgram_rx_check_envelope(rx, &hdr, dst_node_id);
    if (st == ODX_ERR_STALE) { return ODX_OK; }
    if (st != ODX_OK) { return st; }

    odx_dgram_rx_track_peer(rx, &hdr);
    rx->last_rx_ms = rx_now_ms;
    rx->watchdog_reported = false;

    if (!odx_dgram_rx_track_seq(rx, hdr.seq_or_req_id)) { return ODX_OK; }

    rx->stats.frames_ok++;

    if (hdr.msg_type == ODX_MSG_TELEMETRY_BATCH) { return odx_dgram_rx_handle_batch(rx, &hdr, payload, rx_now_ms); }
    return odx_dgram_rx_handle_frag(rx, &hdr, payload, rx_now_ms);
}

odx_status_t odx_dgram_rx_poll(odx_dgram_rx_t *rx, uint32_t now_ms) {
    if (rx == NULL) { return ODX_ERR_INVALID_ARG; }
    if (rx->has_peer && (rx->cfg.watchdog_timeout_ms > 0U) && !rx->watchdog_reported) {
        uint32_t silence = now_ms - rx->last_rx_ms;
        if (silence >= rx->cfg.watchdog_timeout_ms) {
            rx->watchdog_reported = true;
            rx->stats.watchdog_timeouts++;
            if ((rx->cfg.callbacks != NULL) && (rx->cfg.callbacks->on_comm_error != NULL)) {
                rx->cfg.callbacks->on_comm_error(rx->cfg.app_ctx, ODX_ERR_TIMEOUT, NULL);
            }
            return ODX_ERR_TIMEOUT;
        }
    }
    return ODX_OK;
}

const odx_dgram_rx_stats_t *odx_dgram_rx_stats(const odx_dgram_rx_t *rx) { return (rx != NULL) ? &rx->stats : NULL; }
