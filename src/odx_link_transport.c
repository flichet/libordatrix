/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_link_internal.h"
#include "odx_session_internal.h"

#include <string.h>

static int32_t odx_tbridge_send_dgram(void *io_ctx, const uint8_t *frame, uint16_t len) {
    odx_link_t *link = (odx_link_t *)io_ctx;
    if ((link == NULL) || (link->active_transport == NULL) || (link->active_transport->send_fast == NULL)) {
        return (int32_t)ODX_ERR_IO;
    }
    return link->active_transport->send_fast(link->active_transport_ctx, frame, len);
}

static int32_t odx_tbridge_send_bytes(void *io_ctx, const uint8_t *data, uint16_t len) {
    odx_link_t *link = (odx_link_t *)io_ctx;
    if ((link == NULL) || (link->active_transport == NULL) || (link->active_transport->send_reliable == NULL)) {
        return (int32_t)ODX_ERR_IO;
    }
    return link->active_transport->send_reliable(link->active_transport_ctx, data, len);
}

static uint32_t odx_tbridge_get_tick_ms(void *io_ctx) {
    const odx_link_t *link = (const odx_link_t *)io_ctx;
    return (link != NULL) ? odx_transport_now_ms(link->active_transport, link->active_transport_ctx) : 0U;
}

static int32_t odx_legacy_send_fast(void *ctx, const uint8_t *frame, uint16_t len) {
    const odx_link_t *link = (const odx_link_t *)ctx;
    if ((link == NULL) || (link->cfg.dgram_io == NULL) || (link->cfg.dgram_io->send_dgram == NULL)) {
        return (int32_t)ODX_ERR_IO;
    }
    return link->cfg.dgram_io->send_dgram(link->cfg.dgram_io_ctx, frame, len);
}

static int32_t odx_legacy_send_reliable(void *ctx, const uint8_t *data, uint16_t len) {
    const odx_link_t *link = (const odx_link_t *)ctx;
    if ((link == NULL) || (link->cfg.pipe_io == NULL) || (link->cfg.pipe_io->send_bytes == NULL)) {
        return (int32_t)ODX_ERR_IO;
    }
    return link->cfg.pipe_io->send_bytes(link->cfg.pipe_io_ctx, data, len);
}

static uint32_t odx_legacy_get_tick_ms(void *ctx) {
    const odx_link_t *link = (const odx_link_t *)ctx;
    if (link == NULL) { return 0U; }
    if ((link->cfg.pipe_io != NULL) && (link->cfg.pipe_io->get_tick_ms != NULL)) {
        return link->cfg.pipe_io->get_tick_ms(link->cfg.pipe_io_ctx);
    }
    if ((link->cfg.dgram_io != NULL) && (link->cfg.dgram_io->get_tick_ms != NULL)) {
        return link->cfg.dgram_io->get_tick_ms(link->cfg.dgram_io_ctx);
    }
    return 0U;
}

static bool odx_legacy_is_ready(void *ctx) {
    const odx_link_t *link = (const odx_link_t *)ctx;
    if (link == NULL) { return false; }
    bool has_d = (link->cfg.dgram_io != NULL) && (link->cfg.dgram_io->send_dgram != NULL);
    bool has_p = (link->cfg.pipe_io != NULL) && (link->cfg.pipe_io->send_bytes != NULL);
    return has_d || has_p;
}

static void odx_link_setup_modern_transport(odx_link_t *link, const odx_dgram_io_t **out_dgram_io, void **out_dgram_ctx,
                                            const odx_pipe_io_t **out_pipe_io, void **out_pipe_ctx) {
    const odx_transport_t *t = link->cfg.transport;
    link->active_transport = t;
    link->active_transport_ctx = link->cfg.transport_ctx;
    *out_dgram_io = NULL;
    *out_dgram_ctx = NULL;
    *out_pipe_io = NULL;
    *out_pipe_ctx = NULL;
    if (t->send_fast != NULL) {
        link->dgram_bridge_io.send_dgram = odx_tbridge_send_dgram;
        link->dgram_bridge_io.get_tick_ms = (t->get_tick_ms != NULL) ? odx_tbridge_get_tick_ms : NULL;
        link->dgram_bridge_io.crc = t->crc;
        *out_dgram_io = &link->dgram_bridge_io;
        *out_dgram_ctx = link;
    }
    if (t->send_reliable != NULL) {
        link->pipe_bridge_io.send_bytes = odx_tbridge_send_bytes;
        link->pipe_bridge_io.get_tick_ms = (t->get_tick_ms != NULL) ? odx_tbridge_get_tick_ms : NULL;
        link->pipe_bridge_io.crc = t->crc;
        *out_pipe_io = &link->pipe_bridge_io;
        *out_pipe_ctx = link;
    }
}

static odx_crc_fn_t odx_link_pick_legacy_crc(const odx_link_cfg_t *cfg) {
    if (cfg->pipe_io != NULL) { return cfg->pipe_io->crc; }
    return (cfg->dgram_io != NULL) ? cfg->dgram_io->crc : NULL;
}

static void odx_link_setup_legacy_transport(odx_link_t *link) {
    link->transport_bridge.send_fast =
        ((link->cfg.dgram_io != NULL) && (link->cfg.dgram_io->send_dgram != NULL)) ? odx_legacy_send_fast : NULL;
    link->transport_bridge.send_reliable =
        ((link->cfg.pipe_io != NULL) && (link->cfg.pipe_io->send_bytes != NULL)) ? odx_legacy_send_reliable : NULL;
    link->transport_bridge.poll = NULL;
    bool has_pipe_tick = (link->cfg.pipe_io != NULL) && (link->cfg.pipe_io->get_tick_ms != NULL);
    bool has_dgram_tick = (link->cfg.dgram_io != NULL) && (link->cfg.dgram_io->get_tick_ms != NULL);
    link->transport_bridge.get_tick_ms = (has_pipe_tick || has_dgram_tick) ? odx_legacy_get_tick_ms : NULL;
    link->transport_bridge.crc = odx_link_pick_legacy_crc(&link->cfg);
    link->transport_bridge.is_ready = odx_legacy_is_ready;
    link->active_transport = &link->transport_bridge;
    link->active_transport_ctx = link;
}

void odx_link_setup_transports(odx_link_t *link, const odx_dgram_io_t **out_dgram_io, void **out_dgram_ctx,
                               const odx_pipe_io_t **out_pipe_io, void **out_pipe_ctx) {
    if (link->cfg.transport != NULL) {
        odx_link_setup_modern_transport(link, out_dgram_io, out_dgram_ctx, out_pipe_io, out_pipe_ctx);
        return;
    }
    odx_link_setup_legacy_transport(link);
    *out_dgram_io = link->cfg.dgram_io;
    *out_dgram_ctx = link->cfg.dgram_io_ctx;
    *out_pipe_io = link->cfg.pipe_io;
    *out_pipe_ctx = link->cfg.pipe_io_ctx;
}

static void odx_link_report_dgram_loss(odx_link_t *link, uint32_t now_ms) {
    if (link->dgram_rx.stats.packets_lost <= link->last_dgram_lost) { return; }
    if (!link->has_pipe) {
        link->last_dgram_lost = link->dgram_rx.stats.packets_lost;
        return;
    }
    if (link->circuit_tripped) { return; }
    uint8_t cbor[24];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 1U);
    (void)odx_cbor_enc_cstr(&enc, "rx_lost");
    (void)odx_cbor_enc_uint(&enc, link->dgram_rx.stats.packets_lost);
    uint16_t clen = (uint16_t)odx_cbor_enc_size(&enc);
    uint32_t req_id = odx_session_alloc_req_id(&link->session);
    if (odx_session_send_frame(&link->session, ODX_MSG_CMD_EXEC, ODX_FLAG_NONE, req_id, now_ms, ODX_LINK_SYS_STREAM_CFG,
                               cbor, clen) == ODX_OK) {
        link->last_dgram_lost = link->dgram_rx.stats.packets_lost;
    }
}

typedef struct {
    odx_status_t res;
    bool congested;
    bool sent_non_critical;
    bool pushed_periodic;
} odx_stream_poll_acc_t;

static void odx_link_send_entry_dgram(odx_link_t *link, odx_link_entry_t *e, const odx_link_val_t *val, uint32_t now_ms,
                                      odx_stream_poll_acc_t *acc) {
    odx_status_t pst = odx_link_stream_val_qos(link, e->id, val, now_ms, ODX_QOS_BEST_EFFORT);
    if (pst == ODX_OK) {
        e->has_last_tx = true;
        e->last_tx_ms = now_ms;
        e->last_sample_ms = now_ms;
        e->last_sent_val = *val;
        e->has_last_sent_val = true;
        acc->pushed_periodic = true;
        if ((e->flags & ODX_LINK_CRITICAL) == 0U) { acc->sent_non_critical = true; }
        return;
    }
    if ((pst == ODX_ERR_TX_BUSY) || (pst == ODX_ERR_IO)) {
        acc->congested = true;
        odx_link_note_congestion(link);
    }
    if (acc->res == ODX_OK) { acc->res = pst; }
}

static bool odx_link_stream_due(const odx_link_t *link, const odx_link_entry_t *e, uint32_t div, uint32_t now_ms,
                                bool is_rel) {
    if (is_rel && (!link->has_pipe || odx_link_entry_event_pending(link, e->id))) { return false; }
    if (!is_rel && !link->has_dgram_tx) { return false; }
    uint32_t eff_p = ((e->flags & (ODX_LINK_CRITICAL | ODX_LINK_RELIABLE)) != 0U)
                         ? e->period_ms
                         : ((e->period_ms > (0xFFFFFFFFU / div)) ? 0xFFFFFFFFU : (e->period_ms * div));
    return !e->has_last_tx || ((now_ms - e->last_sample_ms) >= eff_p);
}

static void odx_link_poll_one_stream(odx_link_t *link, odx_link_entry_t *e, uint32_t div, uint32_t now_ms,
                                     odx_stream_poll_acc_t *acc) {
    bool is_rel = (e->flags & ODX_LINK_RELIABLE) != 0U;
    if (!odx_link_stream_due(link, e, div, now_ms, is_rel)) { return; }
    odx_link_val_t val;
    if (odx_link_read_entry_val(e, &val) != ODX_OK) { return; }
    bool send_now = !e->has_last_tx || odx_link_val_exceeds_deadband(e, &val) ||
                    ((e->heartbeat_ms > 0U) && ((now_ms - e->last_tx_ms) >= e->heartbeat_ms));
    if (!send_now) {
        e->last_sample_ms = now_ms;
        return;
    }
    if (is_rel) {
        odx_status_t pst = odx_link_send_entry_reliable(link, e, &val, now_ms);
        if ((pst != ODX_OK) && (acc->res == ODX_OK)) { acc->res = pst; }
        return;
    }
    odx_link_send_entry_dgram(link, e, &val, now_ms, acc);
}

static void odx_link_try_dgram_flush(odx_link_t *link, uint32_t now_ms, odx_stream_poll_acc_t *acc) {
    if (!acc->pushed_periodic && link->dgram_flush_retry && ((now_ms - link->dgram_flush_retry_ms) < 1U)) {
        acc->congested = true;
        return;
    }
    odx_status_t fst = odx_dgram_flush(&link->dgram_tx);
    if (fst == ODX_OK) {
        link->dgram_flush_retry = false;
        return;
    }
    link->dgram_flush_retry = true;
    link->dgram_flush_retry_ms = now_ms;
    if ((fst == ODX_ERR_TX_BUSY) || (fst == ODX_ERR_IO)) {
        acc->congested = true;
        odx_link_note_congestion(link);
    }
    if (acc->res == ODX_OK) { acc->res = fst; }
}

static void odx_link_poll_dgram_flush(odx_link_t *link, uint32_t now_ms, odx_stream_poll_acc_t *acc) {
    if (link->dgram_tx.pending_rec_count == 0U) {
        link->dgram_flush_retry = false;
    } else if (link->cfg.dgram_flush_interval_ms == 0U) {
        odx_link_try_dgram_flush(link, now_ms, acc);
    }
    odx_status_t utst = odx_dgram_tx_poll(&link->dgram_tx, now_ms);
    if (utst != ODX_OK) {
        if ((utst == ODX_ERR_TX_BUSY) || (utst == ODX_ERR_IO)) { odx_link_note_congestion(link); }
        if (acc->res == ODX_OK) { acc->res = utst; }
    } else if (acc->sent_non_critical && !acc->congested) {
        odx_link_note_healthy_tx(link);
    }
}

odx_status_t odx_link_poll_streams(odx_link_t *link, uint32_t now_ms) {
    odx_link_report_dgram_loss(link, now_ms);
    if ((!link->has_dgram_tx && !link->has_pipe) || link->circuit_tripped) { return ODX_OK; }
    odx_stream_poll_acc_t acc = {ODX_OK, false, false, false};
    uint32_t div = (uint32_t)odx_link_throttle_div(link);
    for (uint16_t i = 0U; i < link->entry_count; ++i) {
        odx_link_entry_t *e = &link->cfg.entries[i];
        if ((e->kind == (uint8_t)ODX_LINK_KIND_STREAM) && ((e->flags & ODX_LINK_RX_BIND) == 0U) &&
            (e->period_ms > 0U)) {
            odx_link_poll_one_stream(link, e, div, now_ms, &acc);
        }
    }
    if (link->has_dgram_tx) { odx_link_poll_dgram_flush(link, now_ms, &acc); }
    return acc.res;
}

typedef struct {
    uint16_t id;
    const char *name;
    uint8_t kind;
    uint8_t flags;
    uint8_t *rx_buf;
    size_t rx_cap;
    odx_buf_ready_fn_t on_ready;
    odx_blob_chunk_fn_t on_chunk;
    odx_blob_commit_fn_t on_commit;
    odx_blob_abort_fn_t on_abort;
    void *user_ctx;
} odx_link_xfer_reg_t;

static bool odx_link_reg_xfer_buf_blob_ok(const odx_link_xfer_reg_t *reg, uint8_t clean_flags) {
    if ((reg->kind == (uint8_t)ODX_LINK_KIND_BUF) && ((clean_flags & ODX_LINK_WRITE) != 0U)) {
        return (reg->rx_buf != NULL) && (reg->rx_cap > 0U);
    }
    return (reg->kind != (uint8_t)ODX_LINK_KIND_BLOB) || (reg->on_chunk != NULL);
}

static odx_status_t odx_link_reg_xfer_precheck(odx_link_t *link, const odx_link_xfer_reg_t *reg, uint8_t clean_flags) {
    if ((link == NULL) || (reg->id < ODX_LINK_MIN_USER_ID) || (reg->id > ODX_LINK_MAX_USER_ID) ||
        ((reg->flags & ODX_LINK_SBO) != 0U)) {
        return ODX_ERR_INVALID_ARG;
    }
    if (link->entry_count >= link->cfg.entries_cap) { return ODX_ERR_BUFFER_TOO_SMALL; }
    if (odx_link_find_pub_entry_mut(link, reg->id) != NULL) { return ODX_ERR_INVALID_ARG; }
    return odx_link_reg_xfer_buf_blob_ok(reg, clean_flags) ? ODX_OK : ODX_ERR_INVALID_ARG;
}

static odx_status_t odx_link_reg_xfer_entry(odx_link_t *link, const odx_link_xfer_reg_t *reg) {
    uint8_t clean_flags = (uint8_t)(reg->flags & (ODX_LINK_READ | ODX_LINK_WRITE));
    if (clean_flags == 0U) { clean_flags = (uint8_t)ODX_ACCESS_RW; }
    odx_status_t pst = odx_link_reg_xfer_precheck(link, reg, clean_flags);
    if (pst != ODX_OK) { return pst; }

    odx_link_entry_t *e = &link->cfg.entries[link->entry_count];
    memset(e, 0, sizeof(*e));
    if (odx_link_copy_name(e->name, reg->name) != ODX_OK) {
        memset(e, 0, sizeof(*e));
        return ODX_ERR_INVALID_ARG;
    }
    e->id = reg->id;
    e->kind = reg->kind;
    e->val_type = (uint8_t)ODX_VAL_NONE;
    e->flags = clean_flags;
    e->rx_buf = reg->rx_buf;
    e->rx_cap = reg->rx_cap;
    e->on_buf_ready = reg->on_ready;
    e->on_blob_chunk = reg->on_chunk;
    e->on_blob_commit = reg->on_commit;
    e->on_blob_abort = reg->on_abort;
    e->xfer_ctx = reg->user_ctx;
    link->entry_count++;
    link->pub_count++;
    return ODX_OK;
}

odx_status_t odx_buf_bind(odx_link_t *link, uint16_t id, const char *name, uint8_t *rx_buf, size_t rx_cap,
                          uint8_t flags, odx_buf_ready_fn_t on_ready, void *user_ctx) {
    const odx_link_xfer_reg_t reg = {
        id, name, (uint8_t)ODX_LINK_KIND_BUF, flags, rx_buf, rx_cap, on_ready, NULL, NULL, NULL, user_ctx};
    return odx_link_reg_xfer_entry(link, &reg);
}

odx_status_t odx_blob_bind_sink(odx_link_t *link, uint16_t id, const char *name, uint8_t flags,
                                odx_blob_chunk_fn_t on_chunk, odx_blob_commit_fn_t on_commit,
                                odx_blob_abort_fn_t on_abort, void *user_ctx) {
    const odx_link_xfer_reg_t reg = {
        id, name, (uint8_t)ODX_LINK_KIND_BLOB, flags, NULL, 0U, NULL, on_chunk, on_commit, on_abort, user_ctx};
    return odx_link_reg_xfer_entry(link, &reg);
}

static odx_status_t odx_link_resolve_rw_xfer(const odx_link_t *link, const char *name, odx_mode_flags_t flags,
                                             uint16_t *out_id, uint8_t *out_flags) {
    if ((link == NULL) || (name == NULL)) { return ODX_ERR_INVALID_ARG; }
    odx_status_t st = odx_link_mode_to_rw_flags(flags, out_flags);
    if (st != ODX_OK) { return st; }
    return odx_link_resolve_entry_id(link, name, 0U, false, out_id);
}

odx_status_t odx_buf(odx_link_t *link, const char *name, uint8_t *rx_buf, size_t rx_cap, odx_mode_flags_t flags,
                     odx_buf_ready_fn_t on_ready, void *user_ctx) {
    uint16_t id = 0U;
    uint8_t lflags = 0U;
    odx_status_t st = odx_link_resolve_rw_xfer(link, name, flags, &id, &lflags);
    if (st != ODX_OK) { return st; }
    return odx_buf_bind(link, id, name, rx_buf, rx_cap, lflags, on_ready, user_ctx);
}

odx_status_t odx_blob(odx_link_t *link, const char *name, odx_mode_flags_t flags, odx_blob_chunk_fn_t on_chunk,
                      odx_blob_commit_fn_t on_commit, odx_blob_abort_fn_t on_abort, void *user_ctx) {
    uint16_t id = 0U;
    uint8_t lflags = 0U;
    odx_status_t st = odx_link_resolve_rw_xfer(link, name, flags, &id, &lflags);
    if (st != ODX_OK) { return st; }
    return odx_blob_bind_sink(link, id, name, lflags, on_chunk, on_commit, on_abort, user_ctx);
}
