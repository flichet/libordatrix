/* SPDX-License-Identifier: Apache-2.0 */
#define ODX_NO_ABI_REDIRECT_
#include "odx_link_internal.h"

#include <string.h>

#include "ordatrix/odx_endian.h"

static bool odx_link_has_frag_room(const odx_link_t *link, const uint8_t *frame, uint16_t len) {
    size_t dgram_overhead = (size_t)odx_frame_overhead(link->dgram_tx.crc_profile) +
                            ((link->dgram_tx.dst_node_id != 0U) ? (size_t)ODX_ADDR_SIZE : 0U);
    if ((frame == NULL) || (len < (dgram_overhead + ODX_DGRAM_FRAG_HDR_SIZE)) || (frame[3] != ODX_MSG_TELEMETRY_FRAG)) {
        return true;
    }
    const uint8_t *pl = frame + ODX_HDR_SIZE;
    uint16_t rec_size = odx_le_read_u16(&pl[4]);
    uint16_t part_idx = odx_le_read_u16(&pl[6]);
    uint16_t part_total = odx_le_read_u16(&pl[8]);
    if ((part_idx != 0U) || (part_total <= 1U) || (link->session.tx_count == 0U)) { return true; }
    size_t total_bytes = (size_t)part_total * (dgram_overhead + ODX_DGRAM_FRAG_HDR_SIZE) + (size_t)rec_size;
    return (link->session.cfg.tx_buf_cap >= total_bytes) &&
           ((link->session.cfg.tx_buf_cap - link->session.tx_count) >= total_bytes);
}

static int32_t odx_link_unified_send_dgram(void *io_ctx, const uint8_t *frame, uint16_t len) {
    odx_link_t *link = (odx_link_t *)io_ctx;
    if (link == NULL) { return (int32_t)ODX_ERR_INVALID_ARG; }
    if (!odx_link_has_frag_room(link, frame, len)) { return (int32_t)ODX_ERR_TX_BUSY; }
    odx_status_t st = odx_session_send_raw_frame(&link->session, frame, len);
    return (st == ODX_OK) ? (int32_t)len : (int32_t)st;
}

static uint32_t odx_link_unified_get_tick_ms(void *io_ctx) {
    const odx_link_t *link = (const odx_link_t *)io_ctx;
    return odx_pipe_io_now_ms(link->session.cfg.io, link->session.cfg.io_ctx);
}

static void odx_link_dispatch_batch_recs(odx_link_t *link, uint16_t schema_or_cmd, const uint8_t *cursor,
                                         uint16_t rec_size, uint16_t rec_count) {
    uint32_t entry_size = (uint32_t)ODX_DGRAM_BATCH_REC_HDR_SIZE + (uint32_t)rec_size;
    for (uint16_t i = 0U; i < rec_count; ++i) {
        uint32_t rec_tick = odx_le_read_u32(cursor);
        const uint8_t *rec_data = cursor + ODX_DGRAM_BATCH_REC_HDR_SIZE;
        if (schema_or_cmd == ODX_LINK_SCHEMA_STREAM) {
            (void)odx_link_handle_stream_rec_ex(link, rec_tick, rec_data, rec_size, true);
        } else if (schema_or_cmd == ODX_LINK_SCHEMA_LOG) {
            (void)odx_link_handle_log_rec_ex(link, rec_tick, rec_data, rec_size, true);
        }
        cursor += entry_size;
    }
}

static void odx_link_dispatch_reliable_batch(odx_link_t *link, const uint8_t *raw_frame, uint16_t raw_len) {
    if ((raw_frame == NULL) || (raw_len < (ODX_HDR_SIZE + 1U))) { return; }
    odx_hdr_t hdr;
    if ((odx_hdr_decode(raw_frame, &hdr) != ODX_OK) || (hdr.msg_type != ODX_MSG_TELEMETRY_BATCH) ||
        (hdr.payload_len < ODX_DGRAM_BATCH_HDR_SIZE) ||
        ((size_t)ODX_HDR_SIZE + (size_t)hdr.payload_len > (size_t)raw_len)) {
        return;
    }
    const uint8_t *payload = raw_frame + ODX_HDR_SIZE;
    uint16_t rec_size = odx_le_read_u16(&payload[0]);
    uint16_t rec_count = odx_le_read_u16(&payload[2]);
    uint32_t entry_size = (uint32_t)ODX_DGRAM_BATCH_REC_HDR_SIZE + (uint32_t)rec_size;
    uint32_t expected_len = (uint32_t)ODX_DGRAM_BATCH_HDR_SIZE + (uint32_t)rec_count * entry_size;
    if ((rec_size == 0U) || (rec_count == 0U) || ((uint32_t)hdr.payload_len != expected_len)) { return; }
    odx_link_dispatch_batch_recs(link, hdr.schema_or_cmd, payload + ODX_DGRAM_BATCH_HDR_SIZE, rec_size, rec_count);
}

static void odx_link_on_session_dgram_frame(void *app_ctx, const uint8_t *raw_frame, uint16_t raw_len,
                                            uint32_t now_ms) {
    odx_link_t *link = (odx_link_t *)app_ctx;
    if (link == NULL) { return; }
    if (link->unified_mode) {
        bool force_rel = false;
        if (((link->eff_transport_caps & ODX_TRANSPORT_CAP_RELIABLE_PIPE) != 0U) && (raw_len >= (ODX_HDR_SIZE + 8U))) {
            odx_hdr_t hdr;
            if ((odx_hdr_decode(raw_frame, &hdr) == ODX_OK) && (hdr.msg_type == ODX_MSG_TELEMETRY_BATCH) &&
                (hdr.payload_len >= ODX_DGRAM_BATCH_HDR_SIZE) &&
                ((size_t)ODX_HDR_SIZE + (size_t)hdr.payload_len <= (size_t)raw_len)) {
                if (odx_le_read_u16(raw_frame + ODX_HDR_SIZE + 4U) == 0U) { force_rel = true; }
            }
        }
        bool prev = link->rx_force_reliable;
        link->rx_force_reliable = force_rel;
        (void)odx_dgram_feed(&link->dgram_rx, raw_frame, raw_len, now_ms);
        link->rx_force_reliable = prev;
    } else {
        odx_link_dispatch_reliable_batch(link, raw_frame, raw_len);
    }
}

void odx_link_cfg_init(odx_link_cfg_t *cfg, uint16_t node_id, uint32_t boot_id) {
    if (cfg == NULL) { return; }
    memset(cfg, 0, sizeof(*cfg));
    cfg->node_id = node_id;
    cfg->boot_id = boot_id;
    cfg->dgram_ttl_ms = (uint16_t)ODX_DEFAULT_DGRAM_TTL_MS;
    cfg->pipe_sbo_ttl_ms = ODX_SBO_DEFAULT_TTL_MS;
    cfg->pipe_req_timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS;
}

static odx_status_t odx_link_init_dgram_pair(odx_link_t *link, const odx_dgram_io_t *io, void *io_ctx,
                                             uint16_t max_frame, bool init_tx) {
    const odx_link_cfg_t *cfg = &link->cfg;
    if (init_tx) {
        odx_dgram_tx_cfg_t utx_cfg;
        memset(&utx_cfg, 0, sizeof(utx_cfg));
        utx_cfg.io = io;
        utx_cfg.io_ctx = io_ctx;
        utx_cfg.tx_buf = cfg->dgram_tx_buf;
        utx_cfg.tx_buf_cap = cfg->dgram_tx_buf_cap;
        utx_cfg.node_id = cfg->node_id;
        utx_cfg.boot_id = cfg->boot_id;
        utx_cfg.ttl_ms = cfg->dgram_ttl_ms;
        utx_cfg.flush_interval_ms = cfg->dgram_flush_interval_ms;
        utx_cfg.max_frame_size = max_frame;
        odx_status_t st = odx_dgram_tx_init(&link->dgram_tx, &utx_cfg);
        if (st == ODX_OK) {
            st = odx_dgram_tx_configure_mtu(&link->dgram_tx, max_frame, cfg->crc_profile, cfg->strict_hd6);
        }
        if (st != ODX_OK) { return st; }
        link->has_dgram_tx = true;
    }
    odx_dgram_rx_cfg_t urx_cfg;
    memset(&urx_cfg, 0, sizeof(urx_cfg));
    urx_cfg.io = io;
    urx_cfg.callbacks = &link->dgram_cbs;
    urx_cfg.app_ctx = link;
    urx_cfg.expected_node_id = cfg->expected_node_id;
    urx_cfg.watchdog_timeout_ms = cfg->dgram_watchdog_timeout_ms;
    urx_cfg.reasm_buf = link->dgram_reasm_buf;
    urx_cfg.reasm_buf_cap = (uint16_t)sizeof(link->dgram_reasm_buf);
    urx_cfg.max_frame_size = max_frame;
    odx_status_t rst = odx_dgram_rx_init(&link->dgram_rx, &urx_cfg);
    if (rst == ODX_OK) {
        odx_dgram_rx_set_local_node_id(&link->dgram_rx, cfg->node_id);
        rst = odx_dgram_rx_configure_mtu(&link->dgram_rx, max_frame, cfg->crc_profile, cfg->strict_hd6);
    }
    link->negotiated_dgram_mtu = link->dgram_rx.effective_max_frame;
    return rst;
}

static odx_status_t odx_link_init_pipe(odx_link_t *link, const odx_pipe_io_t *eff_pipe_io, void *eff_pipe_ctx) {
    if (eff_pipe_io == NULL) { return ODX_ERR_INVALID_ARG; }
    const odx_link_cfg_t *cfg = &link->cfg;
    link->pipe_cbs.on_schema_read = odx_link_on_schema_read;
    link->pipe_cbs.on_schema_resp = odx_link_on_schema_resp;
    link->pipe_cbs.on_cmd_exec = odx_link_on_cmd_exec;
    link->pipe_cbs.on_cmd_prepare = odx_link_on_cmd_prepare;
    link->pipe_cbs.on_cmd_commit = odx_link_on_cmd_commit;
    link->pipe_cbs.on_cmd_cancel = odx_link_on_cmd_cancel;
    link->pipe_cbs.on_response = odx_link_on_response;
    link->pipe_cbs.on_peer_reboot = odx_link_on_peer_reboot;
    link->pipe_cbs.on_comm_error = odx_link_on_comm_error;
    link->pipe_cbs.on_buf_single = odx_link_on_buf_single;
    link->pipe_cbs.on_blob_start = odx_link_on_blob_start;
    link->pipe_cbs.on_blob_chunk = odx_link_on_blob_chunk;
    link->pipe_cbs.on_blob_finish = odx_link_on_blob_finish;
    link->pipe_cbs.on_blob_abort = odx_link_on_blob_abort;
    odx_session_cfg_t scfg;
    memset(&scfg, 0, sizeof(scfg));
    scfg.io = eff_pipe_io;
    scfg.io_ctx = eff_pipe_ctx;
    scfg.callbacks = &link->pipe_cbs;
    scfg.app_ctx = link;
    scfg.rx_buf = cfg->pipe_rx_buf;
    scfg.rx_buf_cap = cfg->pipe_rx_buf_cap;
    scfg.tx_buf = cfg->pipe_tx_buf;
    scfg.tx_buf_cap = cfg->pipe_tx_buf_cap;
    scfg.node_id = cfg->node_id;
    scfg.boot_id = cfg->boot_id;
    scfg.expected_node_id = cfg->expected_node_id;
    scfg.sbo_ttl_ms = cfg->pipe_sbo_ttl_ms;
    scfg.req_timeout_ms = cfg->pipe_req_timeout_ms;
    scfg.heartbeat_interval_ms = cfg->pipe_hb_interval_ms;
    scfg.heartbeat_timeout_ms = cfg->pipe_hb_timeout_ms;
    scfg.max_frame_size = cfg->pipe_max_frame;
    scfg.allow_dgram_frames = true;
    scfg.on_dgram_frame = odx_link_on_session_dgram_frame;
    odx_status_t tst = odx_session_init(&link->session, &scfg);
    if (tst == ODX_OK) {
        tst = odx_session_configure_mtu(&link->session, cfg->pipe_max_frame, cfg->crc_profile, cfg->strict_hd6);
    }
    if (tst != ODX_OK) { return tst; }
    link->has_pipe = true;
    link->negotiated_pipe_mtu = link->session.effective_max_frame;
    return ODX_OK;
}

static bool odx_link_cfg_bufs_valid(const odx_link_cfg_t *cfg) {
    if ((cfg->entries_cap > 0U) && (cfg->entries == NULL)) { return false; }
    if ((cfg->rx_cache_cap > 0U) && (cfg->rx_cache == NULL)) { return false; }
    return (cfg->dgram_tx_buf != NULL) || (cfg->dgram_tx_buf_cap == 0U);
}

static odx_status_t odx_link_validate_cfg(const odx_link_cfg_t *cfg, uint64_t abi_stamp) {
    if ((abi_stamp != ODX_ABI_STAMP) || (cfg == NULL) || !odx_link_cfg_bufs_valid(cfg)) { return ODX_ERR_INVALID_ARG; }
    if (cfg->node_id == ODX_NODE_ID_ANY) { return ODX_ERR_BAD_NODE_ID; }
    if (cfg->boot_id == 0U) { return ODX_ERR_BAD_BOOT_ID; }
    return ODX_OK;
}

static odx_status_t odx_link_init_unified(odx_link_t *link, const odx_link_cfg_t *cfg,
                                          const odx_pipe_io_t *eff_pipe_io) {
    if ((cfg->dgram_max_frame != 0U) &&
        (odx_channel_effective_max_frame(ODX_CHANNEL_DGRAM, cfg->dgram_max_frame) == 0U)) {
        return ODX_ERR_INVALID_ARG;
    }
    link->unified_mode = true;
    link->unified_dgram_io.send_dgram = odx_link_unified_send_dgram;
    link->unified_dgram_io.get_tick_ms = (eff_pipe_io->get_tick_ms != NULL) ? odx_link_unified_get_tick_ms : NULL;
    link->unified_dgram_io.crc = eff_pipe_io->crc;
    return odx_link_init_dgram_pair(link, &link->unified_dgram_io, link, link->session.effective_max_frame,
                                    cfg->dgram_tx_buf != NULL);
}

static odx_status_t odx_link_init_transports(odx_link_t *link, const odx_link_cfg_t *cfg) {
    const odx_dgram_io_t *eff_dgram_io = NULL;
    void *eff_dgram_ctx = NULL;
    const odx_pipe_io_t *eff_pipe_io = NULL;
    void *eff_pipe_ctx = NULL;
    odx_link_setup_transports(link, &eff_dgram_io, &eff_dgram_ctx, &eff_pipe_io, &eff_pipe_ctx);
    bool want_pipe = (eff_pipe_io != NULL) || (cfg->pipe_rx_buf != NULL) || (cfg->pipe_tx_buf != NULL);
    bool unified = (eff_dgram_io == NULL) && want_pipe;
    if (want_pipe) {
        odx_status_t pst = odx_link_init_pipe(link, eff_pipe_io, eff_pipe_ctx);
        if (pst != ODX_OK) { return pst; }
    }
    if (unified) { return odx_link_init_unified(link, cfg, eff_pipe_io); }
    return odx_link_init_dgram_pair(link, eff_dgram_io, eff_dgram_ctx, cfg->dgram_max_frame,
                                    (eff_dgram_io != NULL) && (eff_dgram_io->send_dgram != NULL));
}

odx_status_t odx_link_init_abi(odx_link_t *link, const odx_link_cfg_t *cfg, uint64_t abi_stamp) {
    if (link == NULL) { return ODX_ERR_INVALID_ARG; }
    odx_status_t st = odx_link_validate_cfg(cfg, abi_stamp);
    if (st != ODX_OK) { return st; }
    memset(link, 0, sizeof(*link));
    link->cfg = *cfg;
    if (cfg->entries_cap > 0U) { memset(cfg->entries, 0, (size_t)cfg->entries_cap * sizeof(odx_link_entry_t)); }
    if (cfg->rx_cache_cap > 0U) { memset(cfg->rx_cache, 0, (size_t)cfg->rx_cache_cap * sizeof(odx_link_rx_sample_t)); }
    link->dgram_cbs.on_telemetry = odx_link_on_dgram_telemetry;
    link->dgram_cbs.on_peer_reboot = odx_link_on_peer_reboot;
    link->dgram_cbs.on_comm_error = odx_link_on_comm_error;
    link->throttle_div = 1U;
    link->eff_transport_caps = cfg->transport_caps | ((cfg->transport != NULL) ? cfg->transport->caps : 0U);
    link->active_crc_profile = cfg->crc_profile;
    link->active_strict_hd6 = cfg->strict_hd6;
    bool ready = odx_link_transport_ready(link);
    link->transport_ready = ready;
    link->circuit_tripped = !ready;
    return odx_link_init_transports(link, cfg);
}

odx_status_t odx_link_feed_dgram(odx_link_t *link, const uint8_t *frame, uint16_t len, uint32_t rx_now_ms) {
    if (link == NULL) { return ODX_ERR_INVALID_ARG; }
    uint64_t prev_ok = link->dgram_rx.stats.frames_ok;
    uint32_t prev_reb = link->peer_reboot_seq;
    odx_status_t st = odx_dgram_feed(&link->dgram_rx, frame, len, rx_now_ms);
    odx_link_sync_peer_latch(link, true);
    odx_link_unlatch_on_live_rx(link, link->dgram_rx.stats.frames_ok, prev_ok, prev_reb);
    return st;
}

odx_status_t odx_link_feed_bytes(odx_link_t *link, const uint8_t *data, size_t len) {
    if ((link == NULL) || !link->has_pipe) { return ODX_ERR_INVALID_ARG; }
    uint64_t prev_ok = link->session.stats.frames_rx_ok;
    uint32_t prev_reb = link->peer_reboot_seq;
    odx_status_t st = odx_session_feed(&link->session, data, len);
    odx_link_sync_peer_latch(link, false);
    odx_link_unlatch_on_live_rx(link, link->session.stats.frames_rx_ok, prev_ok, prev_reb);
    if (!link->session.sbo_armed) {
        link->staged_param_valid = false;
        link->staged_cmd_valid = false;
    }
    return st;
}

static void odx_link_seed_pending_arrays(odx_link_t *link, uint32_t now_ms) {
    for (size_t i = 0U; i < ODX_LINK_MAX_PENDING_SINGLE; ++i) {
        if (link->pending_singles[i].active) { link->pending_singles[i].sent_ms = now_ms; }
    }
    for (size_t i = 0U; i < ODX_LINK_MAX_PENDING_EVENTS; ++i) {
        if (link->pending_events[i].active) { link->pending_events[i].sent_ms = now_ms; }
    }
}

static void odx_link_seed_poll_clock(odx_link_t *link, uint32_t now_ms) {
    if (!link->has_pipe || ((link->session.cfg.io != NULL) && (link->session.cfg.io->get_tick_ms != NULL))) { return; }
    if (link->pending_schema_kind != ODX_LINK_PEND_NONE) { link->pending_schema_started_ms = now_ms; }
    if (link->auto_sbo_active) { link->auto_sbo_started_ms = now_ms; }
    if (link->tx_xfer.active) { link->tx_xfer.sent_ms = now_ms; }
    odx_link_seed_pending_arrays(link, now_ms);
}

static odx_status_t odx_link_check_schema_timeout(odx_link_t *link, uint32_t now_ms, odx_status_t res) {
    if ((link->pending_schema_kind != ODX_LINK_PEND_NONE) && (link->pending_schema_timeout_ms > 0U) &&
        ((now_ms - link->pending_schema_started_ms) >= link->pending_schema_timeout_ms)) {
        if (link->pending_schema_kind == ODX_LINK_PEND_HELLO) { odx_link_on_disconnect(link); }
        if (link->session.pending_req.active && (link->session.pending_req.req_id == link->pending_schema_req_id)) {
            link->session.pending_req.active = false;
        }
        odx_link_cancel_pending_schema(link, ODX_ERR_TIMEOUT);
        if (res == ODX_OK) { res = ODX_ERR_TIMEOUT; }
    }
    return res;
}

static odx_status_t odx_link_poll_pipe(odx_link_t *link, uint32_t now_ms) {
    uint64_t prev_hb_to = link->session.stats.heartbeat_timeouts;
    odx_status_t res = odx_session_poll(&link->session, now_ms);
    if (link->session.stats.heartbeat_timeouts > prev_hb_to) {
        odx_link_on_disconnect(link);
    } else if (!link->circuit_tripped) {
        odx_link_xfer_poll(link, now_ms);
    }
    if (!link->session.sbo_armed) {
        link->staged_param_valid = false;
        link->staged_cmd_valid = false;
    }
    return odx_link_check_schema_timeout(link, now_ms, res);
}

static odx_status_t odx_link_poll_transport_state(odx_link_t *link, uint32_t now_ms) {
    odx_status_t res = ODX_OK;
    if ((link->active_transport != NULL) && (link->active_transport->poll != NULL)) {
        int32_t tp = link->active_transport->poll(link->active_transport_ctx, link, now_ms);
        if (tp < 0) { res = (odx_status_t)tp; }
    }
    bool ready = odx_link_transport_ready(link);
    if (!ready && !link->circuit_tripped) {
        odx_link_on_disconnect(link);
    } else if (ready && !link->transport_ready) {
        link->circuit_tripped = false;
    }
    link->transport_ready = ready;
    return res;
}

static odx_status_t odx_link_poll_dgram_streams(odx_link_t *link, uint32_t now_ms, odx_status_t res) {
    odx_status_t spst = odx_link_poll_streams(link, now_ms);
    if ((spst != ODX_OK) && (res == ODX_OK)) { res = spst; }
    bool was_wd = link->dgram_rx.watchdog_reported;
    odx_status_t urst = odx_dgram_rx_poll(&link->dgram_rx, now_ms);
    if (!was_wd && link->dgram_rx.watchdog_reported) { odx_link_on_disconnect(link); }
    if ((urst != ODX_OK) && (res == ODX_OK)) { res = urst; }
    return res;
}

odx_status_t odx_link_poll(odx_link_t *link, uint32_t now_ms) {
    if (link == NULL) { return ODX_ERR_INVALID_ARG; }
    bool first_poll = !link->has_poll_clock;
    link->has_poll_clock = true;
    link->last_now_ms = now_ms;
    if (first_poll) { odx_link_seed_poll_clock(link, now_ms); }
    odx_status_t res = odx_link_poll_transport_state(link, now_ms);
    if (link->has_pipe) { odx_link_poll_pending_events(link, now_ms); }
    res = odx_link_poll_dgram_streams(link, now_ms, res);
    if (link->has_pipe) {
        odx_status_t pst = odx_link_poll_pipe(link, now_ms);
        if ((pst != ODX_OK) && (res == ODX_OK)) { res = pst; }
    }
    return res;
}

odx_status_t odx_link_init(odx_link_t *link, const odx_link_cfg_t *cfg) {
    return odx_link_init_abi(link, cfg, ODX_ABI_STAMP);
}

uint32_t odx_link_now_ms(const odx_link_t *link) {
    if (link == NULL) { return 0U; }
    if (link->has_pipe && (link->session.cfg.io != NULL) && (link->session.cfg.io->get_tick_ms != NULL)) {
        return link->session.cfg.io->get_tick_ms(link->session.cfg.io_ctx);
    }
    if ((link->cfg.dgram_io != NULL) && (link->cfg.dgram_io->get_tick_ms != NULL)) {
        return link->cfg.dgram_io->get_tick_ms(link->cfg.dgram_io_ctx);
    }
    if ((link->cfg.transport != NULL) && (link->cfg.transport->get_tick_ms != NULL)) {
        return link->cfg.transport->get_tick_ms(link->cfg.transport_ctx);
    }
    return link->last_now_ms;
}
