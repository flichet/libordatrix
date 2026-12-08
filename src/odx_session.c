/* SPDX-License-Identifier: Apache-2.0 */
#define ODX_NO_ABI_REDIRECT_
#include "odx_session_internal.h"

#include <string.h>

static odx_status_t odx_session_validate_cfg(const odx_session_cfg_t *cfg) {
    if ((cfg->io == NULL) || (cfg->io->send_bytes == NULL) || (cfg->rx_buf == NULL) || (cfg->tx_buf == NULL)) {
        return ODX_ERR_INVALID_ARG;
    }
    uint16_t effective = odx_channel_effective_max_frame(ODX_CHANNEL_PIPE, cfg->max_frame_size);
    if (effective == 0U) { return ODX_ERR_INVALID_ARG; }
    if ((cfg->rx_buf_cap < (size_t)(2U * (size_t)effective)) || (cfg->tx_buf_cap < (size_t)effective)) {
        return ODX_ERR_BUFFER_TOO_SMALL;
    }
    if (cfg->node_id == ODX_NODE_ID_ANY) { return ODX_ERR_BAD_NODE_ID; }
    return (cfg->boot_id == 0U) ? ODX_ERR_BAD_BOOT_ID : ODX_OK;
}

odx_status_t odx_session_init_abi(odx_session_t *sess, const odx_session_cfg_t *cfg, uint64_t abi_stamp) {
    if ((abi_stamp != ODX_SESSION_ABI_STAMP_) || (sess == NULL) || (cfg == NULL)) { return ODX_ERR_INVALID_ARG; }
    odx_status_t vst = odx_session_validate_cfg(cfg);
    if (vst != ODX_OK) { return vst; }

    memset(sess, 0, sizeof(*sess));
    sess->cfg = *cfg;
    sess->rx_assembly_timeout_ms =
        (cfg->rx_assembly_timeout_ms > 0U) ? cfg->rx_assembly_timeout_ms : ODX_RX_ASSEMBLY_DEFAULT_MS;
    odx_status_t cst = odx_session_configure_mtu(sess, cfg->max_frame_size, ODX_CRC32C, false);
    if (cst != ODX_OK) { return cst; }
    sess->next_req_id = 1U;
    sess->sbo_ttl_ms = (cfg->sbo_ttl_ms > 0U) ? cfg->sbo_ttl_ms : ODX_SBO_DEFAULT_TTL_MS;
    sess->token_prng_state = ((uint64_t)cfg->boot_id << 32U) ^ (uint64_t)cfg->node_id ^ 0x9E3779B97F4A7C15ULL;
    return ODX_OK;
}

odx_status_t odx_session_init(odx_session_t *sess, const odx_session_cfg_t *cfg) {
    return odx_session_init_abi(sess, cfg, ODX_SESSION_ABI_STAMP_);
}

static odx_status_t odx_session_resolve_mtu(const odx_session_t *sess, uint16_t max_frame_size,
                                            odx_crc_profile_t profile, bool strict_hd6, uint16_t *out_eff,
                                            uint8_t *out_crc_sz) {
    uint16_t req_mtu =
        ((max_frame_size == 0U) && (sess->effective_max_frame > 0U)) ? sess->effective_max_frame : max_frame_size;
    uint16_t effective = odx_channel_effective_max_frame(ODX_CHANNEL_PIPE, req_mtu);
    uint8_t crc_sz = odx_crc_profile_size(profile);
    uint16_t hd_limit = odx_crc_profile_max_frame(profile, strict_hd6);
    if ((effective == 0U) || (crc_sz == 0U) || (hd_limit == 0U)) { return ODX_ERR_INVALID_ARG; }
    if (effective > hd_limit) { effective = hd_limit; }
    if ((sess->cfg.rx_buf_cap < (size_t)(2U * (size_t)effective)) || (sess->cfg.tx_buf_cap < (size_t)effective)) {
        return ODX_ERR_BUFFER_TOO_SMALL;
    }
    *out_eff = effective;
    *out_crc_sz = crc_sz;
    return ODX_OK;
}

odx_status_t odx_session_configure_mtu(odx_session_t *sess, uint16_t max_frame_size, odx_crc_profile_t profile,
                                       bool strict_hd6) {
    if (sess == NULL) { return ODX_ERR_INVALID_ARG; }
    uint16_t effective = 0U;
    uint8_t crc_sz = 0U;
    odx_status_t st = odx_session_resolve_mtu(sess, max_frame_size, profile, strict_hd6, &effective, &crc_sz);
    if (st != ODX_OK) { return st; }
    sess->crc_profile = profile;
    sess->strict_hd6 = strict_hd6;
    sess->crc_size = crc_sz;
    if (!sess->crc_neg_staged) {
        sess->crc_neg_profile = (uint8_t)profile;
        sess->crc_neg_strict = strict_hd6;
    }
    sess->effective_max_frame = effective;
    uint16_t overhead =
        (uint16_t)((uint16_t)odx_frame_overhead(profile) + ((sess->dst_node_id != 0U) ? (uint16_t)ODX_ADDR_SIZE : 0U));
    sess->effective_max_payload = (effective > overhead) ? (uint16_t)(effective - overhead) : 0U;
    return ODX_OK;
}

void odx_session_set_dst_node_id(odx_session_t *sess, uint16_t dst_node_id) {
    if (sess == NULL) { return; }
    sess->dst_node_id = dst_node_id;
    if (sess->effective_max_frame > 0U) {
        (void)odx_session_configure_mtu(sess, 0U, sess->crc_profile, sess->strict_hd6);
    }
}

uint16_t odx_session_get_dst_node_id(const odx_session_t *sess) { return (sess != NULL) ? sess->dst_node_id : 0U; }

void odx_session_commit_staged_crc(odx_session_t *sess) {
    if ((sess == NULL) || !sess->crc_neg_staged) { return; }
    sess->crc_neg_staged = false;
    (void)odx_session_configure_mtu(sess, 0U, (odx_crc_profile_t)sess->crc_neg_profile, sess->crc_neg_strict);
    sess->crc_negotiated = true;
}

static size_t odx_session_rx_write_ring(odx_session_t *sess, const uint8_t *data, size_t rem, size_t avail) {
    size_t cap = sess->cfg.rx_buf_cap;
    size_t chunk = (rem < avail) ? rem : avail;
    size_t write_pos = sess->rx_off + sess->rx_count;
    if (write_pos >= cap) { write_pos -= cap; }
    size_t tail = cap - write_pos;
    size_t first = (chunk <= tail) ? chunk : tail;
    memcpy(sess->cfg.rx_buf + write_pos, data, first);
    if (chunk > first) { memcpy(sess->cfg.rx_buf, data + first, chunk - first); }
    sess->rx_count += chunk;
    return chunk;
}

odx_status_t odx_session_feed(odx_session_t *sess, const uint8_t *data, size_t len) {
    if ((sess == NULL) || ((len > 0U) && (data == NULL))) { return ODX_ERR_INVALID_ARG; }
    uint32_t now_ms = odx_session_current_ms(sess);
    size_t cap = sess->cfg.rx_buf_cap;
    size_t offset = 0U;
    while (offset < len) {
        size_t avail = cap - sess->rx_count;
        if (sess->rx_parsing && ((len - offset) > avail)) { return ODX_ERR_BUFFER_TOO_SMALL; }
        offset += odx_session_rx_write_ring(sess, data + offset, len - offset, avail);
        sess->rx_last_byte_ms = now_ms;
        if (!odx_session_parse_rx(sess, now_ms)) { return ODX_OK; }
    }
    return ODX_OK;
}

static void odx_session_seed_first_poll(odx_session_t *sess, uint32_t now_ms) {
    if ((sess->cfg.io != NULL) && (sess->cfg.io->get_tick_ms != NULL)) { return; }
    if (sess->client_txn.state != (uint8_t)ODX_TXN_IDLE) { sess->client_txn.started_ms = now_ms; }
    if (sess->pending_req.active) { sess->pending_req.sent_ms = now_ms; }
    if (sess->rx_count > 0U) { sess->rx_last_byte_ms = now_ms; }
    if (sess->tx_flush_stalled) { sess->tx_flush_stalled_ms = now_ms; }
}

static odx_status_t odx_session_poll_hb(odx_session_t *sess, uint32_t now_ms, odx_status_t ret) {
    if (sess->cfg.heartbeat_interval_ms == 0U) { return ret; }
    if (sess->hb_waiting_ack) {
        if ((sess->cfg.heartbeat_timeout_ms > 0U) &&
            ((now_ms - sess->hb_last_tx_ms) >= sess->cfg.heartbeat_timeout_ms)) {
            sess->hb_waiting_ack = false;
            sess->stats.heartbeat_timeouts++;
            odx_session_emit_err(sess, ODX_ERR_TIMEOUT, NULL);
            if (ret == ODX_OK) { ret = ODX_ERR_TIMEOUT; }
        }
        return ret;
    }
    if ((now_ms - sess->hb_last_tx_ms) < sess->cfg.heartbeat_interval_ms) { return ret; }
    bool prev_waiting = sess->hb_waiting_ack;
    uint32_t prev_tx_ms = sess->hb_last_tx_ms;
    sess->hb_last_tx_ms = now_ms;
    sess->hb_waiting_ack = true;
    odx_status_t st = odx_session_send_heartbeat(sess, NULL);
    if (st != ODX_OK) {
        sess->hb_waiting_ack = prev_waiting;
        sess->hb_last_tx_ms = prev_tx_ms;
        return (ret != ODX_OK) ? ret : st;
    }
    return ret;
}

static bool odx_session_poll_rx_resync(odx_session_t *sess, uint32_t now_ms) {
    if (!sess->rx_parsing && (sess->rx_count > 0U) && (sess->rx_assembly_timeout_ms > 0U) &&
        ((now_ms - sess->rx_last_byte_ms) >= sess->rx_assembly_timeout_ms)) {
        odx_session_rx_drop(sess, 1U);
        sess->stats.resync_bytes++;
        sess->rx_last_byte_ms = now_ms;
        return odx_session_parse_rx(sess, now_ms);
    }
    return true;
}

static odx_status_t odx_session_poll_timers(odx_session_t *sess, uint32_t now_ms) {
    if (sess->sbo_armed && ((now_ms - sess->sbo_armed_ms) > sess->sbo_ttl_ms)) {
        sess->sbo_armed = false;
        sess->sbo_token = 0ULL;
        sess->stats.sbo_expired++;
    }
    odx_status_t ret = odx_session_client_txn_poll(sess, now_ms);
    if (sess->pending_req.active && (sess->cfg.req_timeout_ms > 0U) &&
        ((now_ms - sess->pending_req.sent_ms) >= sess->cfg.req_timeout_ms)) {
        sess->pending_req.active = false;
        sess->stats.req_timeouts++;
        odx_session_emit_err(sess, ODX_ERR_TIMEOUT, NULL);
        if (ret == ODX_OK) { ret = ODX_ERR_TIMEOUT; }
    }
    return ret;
}

odx_status_t odx_session_poll(odx_session_t *sess, uint32_t now_ms) {
    if (sess == NULL) { return ODX_ERR_INVALID_ARG; }
    bool first_poll = !sess->has_clock;
    sess->has_clock = true;
    sess->last_poll_ms = now_ms;
    if (first_poll) { odx_session_seed_first_poll(sess, now_ms); }

    odx_status_t st = odx_session_flush_tx(sess);
    if (sess->tx_count > 0U) {
        sess->tx_flush_stalled = true;
        sess->tx_flush_stalled_ms = now_ms;
    }
    if (st != ODX_OK) { return st; }
    if (!odx_session_poll_rx_resync(sess, now_ms)) { return ODX_OK; }
    odx_status_t ret = odx_session_poll_timers(sess, now_ms);
    return odx_session_poll_hb(sess, now_ms, ret);
}
