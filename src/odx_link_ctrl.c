/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_link_internal.h"

#include <limits.h>
#include <string.h>

#include "ordatrix/odx_endian.h"

static uint32_t odx_min_u32(uint32_t a, uint32_t b) { return (a < b) ? a : b; }

static uint32_t odx_elapsed_rem_ms(uint32_t now_ms, uint32_t start_ms, uint32_t period_ms) {
    uint32_t elapsed = now_ms - start_ms;
    return (elapsed >= period_ms) ? 0U : (period_ms - elapsed);
}

static uint32_t odx_stream_eff_period(const odx_link_t *link, const odx_link_entry_t *e) {
    if ((e->flags & (ODX_LINK_CRITICAL | ODX_LINK_RELIABLE)) != 0U) { return e->period_ms; }
    uint32_t div = (uint32_t)odx_link_throttle_div(link);
    if (e->period_ms > (UINT32_MAX / div)) { return UINT32_MAX; }
    return e->period_ms * div;
}

static bool odx_val_to_f64(const odx_link_val_t *v, double *out) {
    switch (v->type) {
    case ODX_VAL_I32:
        *out = (double)v->v.i32;
        return true;
    case ODX_VAL_U32:
        *out = (double)v->v.u32;
        return true;
    case ODX_VAL_I64:
        *out = (double)v->v.i64;
        return true;
    case ODX_VAL_U64:
        *out = (double)v->v.u64;
        return true;
    case ODX_VAL_F32:
        *out = (double)v->v.f32;
        return true;
    case ODX_VAL_F64:
        *out = v->v.f64;
        return true;
    default:
        return false;
    }
}

bool odx_link_val_exceeds_deadband(const odx_link_entry_t *e, const odx_link_val_t *cur) {
    if ((e->deadband_delta <= 0.0) || !e->has_last_sent_val) { return true; }
    if (cur->type == (uint8_t)ODX_VAL_BOOL) { return cur->v.b != e->last_sent_val.v.b; }
    double a = 0.0;
    double b = 0.0;
    if (!odx_val_to_f64(cur, &a) || !odx_val_to_f64(&e->last_sent_val, &b)) { return true; }
    double diff = (a >= b) ? (a - b) : (b - a);
    return diff >= e->deadband_delta;
}

static odx_status_t odx_link_stream_bind_precheck(const odx_link_t *link, uint16_t id, uint32_t init_period_ms,
                                                  uint32_t min_period_ms, odx_val_type_t type) {
    if ((link == NULL) || (id < ODX_LINK_MIN_USER_ID) || (id > ODX_LINK_MAX_USER_ID) ||
        !odx_link_val_type_valid((uint8_t)type)) {
        return ODX_ERR_INVALID_ARG;
    }
    if ((init_period_ms > 0U) && (min_period_ms > 0U) && (init_period_ms < min_period_ms)) {
        return ODX_ERR_OUT_OF_RANGE;
    }
    if (link->entry_count >= link->cfg.entries_cap) { return ODX_ERR_BUFFER_TOO_SMALL; }
    return (odx_link_find_pub_entry_mut((odx_link_t *)link, id) != NULL) ? ODX_ERR_INVALID_ARG : ODX_OK;
}

odx_status_t odx_link_stream_bind_ex(odx_link_t *link, uint16_t id, const char *name, uint32_t init_period_ms,
                                     uint32_t min_period_ms, uint8_t flags, odx_val_type_t type, void *bound_ptr) {
    odx_status_t pst = odx_link_stream_bind_precheck(link, id, init_period_ms, min_period_ms, type);
    if (pst != ODX_OK) { return pst; }
    odx_link_entry_t *e = &link->cfg.entries[link->entry_count];
    memset(e, 0, sizeof(*e));
    if (odx_link_copy_name(e->name, name) != ODX_OK) {
        memset(e, 0, sizeof(*e));
        return ODX_ERR_INVALID_ARG;
    }
    e->id = id;
    e->kind = (uint8_t)ODX_LINK_KIND_STREAM;
    e->val_type = (uint8_t)type;
    e->flags = (uint8_t)(ODX_LINK_READ | (flags & (ODX_LINK_WRITE | ODX_LINK_CRITICAL | ODX_LINK_RELIABLE)));
    e->init_period_ms = init_period_ms;
    e->min_period_ms = min_period_ms;
    e->period_ms = init_period_ms;
    e->bound_ptr = bound_ptr;
    e->storage.type = (uint8_t)type;
    link->entry_count++;
    link->pub_count++;
    return ODX_OK;
}

odx_status_t odx_link_stream_set_deadband(odx_link_t *link, uint16_t id, double delta, uint32_t heartbeat_ms) {
    if ((link == NULL) || !odx_is_finite_f64(delta) || (delta < 0.0)) { return ODX_ERR_INVALID_ARG; }
    odx_link_entry_t *e = odx_link_find_entry_mut(link, id, (uint8_t)ODX_LINK_KIND_STREAM, false);
    if (e == NULL) { return ODX_ERR_SCHEMA_UNKNOWN; }
    e->deadband_delta = delta;
    e->heartbeat_ms = heartbeat_ms;
    return ODX_OK;
}

odx_status_t odx_link_stream_set_period(odx_link_t *link, uint16_t id, uint32_t period_ms, uint32_t timeout_ms,
                                        odx_cmd_done_fn_t done_cb, void *user_ctx) {
    if ((link == NULL) || !link->has_pipe || (id < ODX_LINK_MIN_USER_ID) || (id > ODX_LINK_MAX_USER_ID)) {
        return ODX_ERR_INVALID_ARG;
    }
    uint8_t cbor[32];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 2U);
    (void)odx_cbor_enc_cstr(&enc, "id");
    (void)odx_cbor_enc_uint(&enc, id);
    (void)odx_cbor_enc_cstr(&enc, "period");
    (void)odx_cbor_enc_uint(&enc, period_ms);
    uint16_t clen = (uint16_t)odx_cbor_enc_size(&enc);
    return odx_session_exec(&link->session, ODX_LINK_SYS_STREAM_CFG, cbor, clen, timeout_ms, done_cb, user_ctx, NULL);
}

typedef struct {
    uint8_t seen;
    uint16_t sid;
    uint32_t period;
    uint64_t rx_lost;
} odx_stream_cfg_acc_t;

static odx_status_t odx_link_stream_cfg_kv(odx_cbor_dec_t *dec, const char *k, size_t klen, odx_stream_cfg_acc_t *acc) {
    if (odx_link_key_eq(k, klen, "id")) {
        if ((acc->seen & 1U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        acc->seen |= 1U;
        return odx_link_dec_u16_key(dec, &acc->sid);
    }
    if (odx_link_key_eq(k, klen, "period")) {
        uint64_t u = 0ULL;
        if ((acc->seen & 2U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        acc->seen |= 2U;
        odx_status_t st = odx_cbor_dec_get_uint(dec, &u);
        if ((st == ODX_OK) && (u > (uint64_t)UINT32_MAX)) { return ODX_ERR_OUT_OF_RANGE; }
        acc->period = (uint32_t)u;
        return st;
    }
    if (odx_link_key_eq(k, klen, "rx_lost")) {
        if ((acc->seen & 4U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        acc->seen |= 4U;
        return odx_cbor_dec_get_uint(dec, &acc->rx_lost);
    }
    return odx_cbor_dec_skip(dec);
}

static odx_status_t odx_link_apply_stream_cfg(odx_link_t *link, const odx_stream_cfg_acc_t *acc) {
    if (acc->seen == 4U) {
        if (acc->rx_lost > link->last_peer_dgram_lost) {
            link->last_peer_dgram_lost = acc->rx_lost;
            odx_link_note_congestion(link);
        }
        return ODX_OK;
    }
    if ((acc->seen & 3U) != 3U) { return ODX_ERR_CBOR_MISSING; }
    odx_link_entry_t *e = odx_link_find_pub_entry_mut(link, acc->sid);
    if ((e == NULL) || (e->kind != (uint8_t)ODX_LINK_KIND_STREAM)) { return ODX_ERR_SCHEMA_UNKNOWN; }
    if ((e->flags & ODX_LINK_WRITE) == 0U) { return ODX_ERR_READ_ONLY; }
    if ((acc->period > 0U) && (e->min_period_ms > 0U) && (acc->period < e->min_period_ms)) {
        return ODX_ERR_OUT_OF_RANGE;
    }
    e->period_ms = acc->period;
    e->has_last_tx = false;
    e->last_sample_ms = 0U;
    e->has_last_sent_val = false;
    return ODX_OK;
}

odx_status_t odx_link_handle_stream_cfg(odx_link_t *link, const uint8_t *payload, uint16_t len) {
    if ((link == NULL) || (payload == NULL) || (len == 0U)) { return ODX_ERR_INVALID_ARG; }
    odx_cbor_dec_t dec;
    odx_cbor_dec_init(&dec, payload, len);
    size_t pairs = 0U;
    odx_status_t st = odx_cbor_dec_get_map(&dec, &pairs);
    if (st != ODX_OK) { return st; }
    odx_stream_cfg_acc_t acc = {0U, 0U, 0U, 0ULL};
    for (size_t i = 0U; i < pairs; ++i) {
        const char *k = NULL;
        size_t klen = 0U;
        st = odx_cbor_dec_get_text(&dec, &k, &klen);
        if (st == ODX_OK) { st = odx_link_stream_cfg_kv(&dec, k, klen, &acc); }
        if (st != ODX_OK) { return st; }
    }
    if (odx_cbor_dec_remaining(&dec) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
    return odx_link_apply_stream_cfg(link, &acc);
}

static void odx_link_reset_streams_and_blobs(odx_link_t *link) {
    for (uint16_t i = 0U; i < link->entry_count; ++i) {
        odx_link_entry_t *e = &link->cfg.entries[i];
        if ((e->kind == (uint8_t)ODX_LINK_KIND_STREAM) && ((e->flags & ODX_LINK_RX_BIND) == 0U) &&
            ((e->flags & ODX_LINK_WRITE) != 0U)) {
            e->period_ms = e->init_period_ms;
            e->has_last_tx = false;
            e->last_sample_ms = 0U;
            e->has_last_sent_val = false;
        }
    }
    odx_link_xfer_abort_tx(link, ODX_ERR_IO);
    if (link->has_pipe && link->session.blob_rx.active) {
        uint16_t btype = link->session.blob_rx.blob_type;
        memset(&link->session.blob_rx, 0, sizeof(link->session.blob_rx));
        if ((link->session.cfg.callbacks != NULL) && (link->session.cfg.callbacks->on_blob_abort != NULL)) {
            link->session.cfg.callbacks->on_blob_abort(link->session.cfg.app_ctx, btype, ODX_ERR_IO);
        } else {
            odx_link_on_blob_abort(link, btype, ODX_ERR_IO);
        }
    } else if (link->rx_xfer.active) {
        odx_link_on_blob_abort(link, link->rx_xfer.entry_id, ODX_ERR_IO);
    }
}

void odx_link_on_disconnect(odx_link_t *link) {
    if (link == NULL) { return; }
    link->circuit_tripped = true;
    link->throttle_div = 1U;
    link->throttle_ok_streak = 0U;
    link->dgram_flush_retry = false;
    link->last_peer_dgram_lost = 0U;
    if (link->has_pipe && link->auto_sbo_active) { odx_session_abort_txn(&link->session, ODX_ERR_IO); }
    link->auto_sbo_active = false;
    link->auto_sbo_user_cb = NULL;
    link->auto_sbo_user_ctx = NULL;
    odx_link_clear_pending_events(link);
    odx_link_reset_streams_and_blobs(link);
    uint16_t local_d = 0U;
    uint16_t local_p = 0U;
    odx_link_local_caps(link, &local_d, &local_p);
    if (link->has_pipe) {
        link->session.crc_neg_staged = false;
        (void)odx_session_configure_mtu(&link->session, local_p, link->cfg.crc_profile, link->cfg.strict_hd6);
        link->session.crc_negotiated = false;
        link->session.crc_neg_profile = (uint8_t)link->cfg.crc_profile;
        link->session.crc_neg_strict = link->cfg.strict_hd6;
        link->session.peer_epoch_locked = false;
        link->negotiated_pipe_mtu = link->session.effective_max_frame;
    } else {
        link->negotiated_pipe_mtu = 0U;
    }
    if (odx_link_dgram_tx_configured(link)) {
        link->dgram_tx.pending_schema_id = 0U;
        link->dgram_tx.pending_rec_size = 0U;
        link->dgram_tx.pending_rec_count = 0U;
        link->dgram_tx.pending_payload_len = 0U;
        (void)odx_dgram_tx_configure_mtu(&link->dgram_tx, local_d, link->cfg.crc_profile, link->cfg.strict_hd6);
    }
    (void)odx_dgram_rx_configure_mtu(&link->dgram_rx, local_d, link->cfg.crc_profile, link->cfg.strict_hd6);
    link->negotiated_dgram_mtu = link->dgram_rx.effective_max_frame;
    link->active_crc_profile = link->cfg.crc_profile;
    link->active_strict_hd6 = link->cfg.strict_hd6;
}

void odx_link_note_congestion(odx_link_t *link) {
    if (link == NULL) { return; }
    link->throttle_ok_streak = 0U;
    if (link->throttle_div < 8U) { link->throttle_div = (uint8_t)(link->throttle_div * 2U); }
}

void odx_link_note_healthy_tx(odx_link_t *link) {
    if ((link == NULL) || (link->throttle_div <= 1U)) { return; }
    link->throttle_ok_streak++;
    if (link->throttle_ok_streak >= 8U) {
        link->throttle_div = (uint8_t)(link->throttle_div / 2U);
        link->throttle_ok_streak = 0U;
    }
}

uint8_t odx_link_throttle_div(const odx_link_t *link) {
    if ((link == NULL) || (link->throttle_div == 0U)) { return 1U; }
    return link->throttle_div;
}

static bool odx_link_xfer_tx_can_pump_now(const odx_link_t *link) {
    const odx_session_t *s = &link->session;
    bool waiting_ack = link->tx_xfer.wait_start_ack || link->tx_xfer.wait_chunk_ack || link->tx_xfer.wait_finish_ack;
    return link->tx_xfer.active && !waiting_ack && (s->tx_count == 0U) && !odx_session_txn_busy(s) &&
           ((s->cfg.tx_buf_cap - s->tx_count) >= (size_t)s->effective_max_frame);
}

static uint32_t odx_link_wait_pipe_tx(const odx_link_t *link, uint32_t now_ms, bool link_up, uint32_t wait_ms) {
    if (!link_up) { return wait_ms; }
    const odx_session_t *s = &link->session;
    if (s->tx_count > 0U) {
        if (!s->tx_flush_stalled) { return 0U; }
        wait_ms = odx_min_u32(wait_ms, odx_elapsed_rem_ms(now_ms, s->tx_flush_stalled_ms, 1U));
    }
    return odx_link_xfer_tx_can_pump_now(link) ? 0U : wait_ms;
}

static uint32_t odx_link_wait_pending_singles(const odx_link_t *link, uint32_t now_ms, uint32_t wait_ms) {
    for (size_t i = 0U; i < ODX_LINK_MAX_PENDING_SINGLE; ++i) {
        if (link->pending_singles[i].active) {
            wait_ms = odx_min_u32(wait_ms, odx_elapsed_rem_ms(now_ms, link->pending_singles[i].sent_ms,
                                                              link->pending_singles[i].timeout_ms));
        }
    }
    return wait_ms;
}

static uint32_t odx_link_wait_pipe_io(const odx_link_t *link, uint32_t now_ms, bool link_up, uint32_t wait_ms) {
    if (!link->has_pipe) { return wait_ms; }
    wait_ms = odx_link_wait_pipe_tx(link, now_ms, link_up, wait_ms);
    if (wait_ms == 0U) { return 0U; }
    const odx_session_t *s = &link->session;
    if ((s->rx_count > 0U) && (s->rx_assembly_timeout_ms > 0U)) {
        wait_ms = odx_min_u32(wait_ms, odx_elapsed_rem_ms(now_ms, s->rx_last_byte_ms, s->rx_assembly_timeout_ms));
    }
    if (link->tx_xfer.active) {
        wait_ms = odx_min_u32(wait_ms, odx_elapsed_rem_ms(now_ms, link->tx_xfer.sent_ms, link->tx_xfer.timeout_ms));
    }
    return odx_link_wait_pending_singles(link, now_ms, wait_ms);
}

static bool odx_link_rel_slots_full(const odx_link_t *link) {
    if (!link->has_pipe || ((link->eff_transport_caps & ODX_TRANSPORT_CAP_RELIABLE_PIPE) != 0U)) { return false; }
    for (size_t i = 0U; i < ODX_LINK_MAX_PENDING_EVENTS; ++i) {
        if (!link->pending_events[i].active) { return false; }
    }
    return true;
}

static uint32_t odx_link_wait_dgram_batch(const odx_link_t *link, uint32_t now_ms, uint32_t wait_ms) {
    if (!link->has_dgram_tx || (link->dgram_tx.pending_rec_count == 0U)) { return wait_ms; }
    if (link->cfg.dgram_flush_interval_ms == 0U) {
        if (!link->dgram_flush_retry) { return 0U; }
        return odx_min_u32(wait_ms, odx_elapsed_rem_ms(now_ms, link->dgram_flush_retry_ms, 1U));
    }
    return odx_min_u32(wait_ms,
                       odx_elapsed_rem_ms(now_ms, link->dgram_tx.batch_start_ms, link->cfg.dgram_flush_interval_ms));
}

static bool odx_link_stream_wait_eligible(const odx_link_t *link, const odx_link_entry_t *e, bool rel_slots_full) {
    if ((e->kind != (uint8_t)ODX_LINK_KIND_STREAM) || ((e->flags & ODX_LINK_RX_BIND) != 0U) || (e->period_ms == 0U)) {
        return false;
    }
    bool is_rel = (e->flags & ODX_LINK_RELIABLE) != 0U;
    return (link->has_dgram_tx || is_rel) &&
           (!is_rel || (!odx_link_entry_event_pending(link, e->id) && !rel_slots_full));
}

static uint32_t odx_link_stream_wait_one(const odx_link_t *link, const odx_link_entry_t *e, uint32_t now_ms,
                                         bool rel_slots_full, uint32_t wait_ms) {
    if (!odx_link_stream_wait_eligible(link, e, rel_slots_full)) { return wait_ms; }
    if (!e->has_last_tx) { return 0U; }
    uint32_t eff = link->has_dgram_tx ? odx_stream_eff_period(link, e) : e->period_ms;
    return odx_min_u32(wait_ms, odx_elapsed_rem_ms(now_ms, e->last_sample_ms, eff));
}

static uint32_t odx_link_wait_streams(const odx_link_t *link, uint32_t now_ms, bool link_up, uint32_t wait_ms) {
    if (!link_up || (!link->has_dgram_tx && !link->has_pipe)) { return wait_ms; }
    wait_ms = odx_link_wait_dgram_batch(link, now_ms, wait_ms);
    if (wait_ms == 0U) { return 0U; }
    bool rel_slots_full = odx_link_rel_slots_full(link);
    for (uint16_t i = 0U; i < link->entry_count; ++i) {
        wait_ms = odx_link_stream_wait_one(link, &link->cfg.entries[i], now_ms, rel_slots_full, wait_ms);
        if (wait_ms == 0U) { return 0U; }
    }
    return wait_ms;
}

static uint32_t odx_link_wait_pending_events(const odx_link_t *link, uint32_t now_ms, bool link_up, uint32_t wait_ms) {
    if (!link->has_pipe || !link_up) { return wait_ms; }
    const uint32_t stall_rem =
        link->session.tx_flush_stalled ? odx_elapsed_rem_ms(now_ms, link->session.tx_flush_stalled_ms, 1U) : 0U;
    for (size_t i = 0U; i < ODX_LINK_MAX_PENDING_EVENTS; ++i) {
        if (link->pending_events[i].active && (link->pending_events[i].timeout_ms > 0U)) {
            uint32_t rem =
                odx_elapsed_rem_ms(now_ms, link->pending_events[i].sent_ms, link->pending_events[i].timeout_ms);
            wait_ms = odx_min_u32(wait_ms, (rem < stall_rem) ? stall_rem : rem);
        }
    }
    return wait_ms;
}

static uint32_t odx_link_wait_session_timers(const odx_link_t *link, uint32_t now_ms, uint32_t wait_ms) {
    const odx_session_t *s = &link->session;
    if (s->cfg.heartbeat_interval_ms > 0U) {
        uint32_t p = s->hb_waiting_ack ? s->cfg.heartbeat_timeout_ms : s->cfg.heartbeat_interval_ms;
        if (p > 0U) { wait_ms = odx_min_u32(wait_ms, odx_elapsed_rem_ms(now_ms, s->hb_last_tx_ms, p)); }
    }
    if (s->pending_req.active && (s->cfg.req_timeout_ms > 0U)) {
        wait_ms = odx_min_u32(wait_ms, odx_elapsed_rem_ms(now_ms, s->pending_req.sent_ms, s->cfg.req_timeout_ms));
    }
    if ((s->client_txn.state != (uint8_t)ODX_TXN_IDLE) && (s->client_txn.timeout_ms > 0U)) {
        wait_ms = odx_min_u32(wait_ms, odx_elapsed_rem_ms(now_ms, s->client_txn.started_ms, s->client_txn.timeout_ms));
    }
    if (s->sbo_armed) { wait_ms = odx_min_u32(wait_ms, odx_elapsed_rem_ms(now_ms, s->sbo_armed_ms, s->sbo_ttl_ms)); }
    return wait_ms;
}

static uint32_t odx_link_wait_events_and_timers(const odx_link_t *link, uint32_t now_ms, bool link_up,
                                                uint32_t wait_ms) {
    wait_ms = odx_link_wait_pending_events(link, now_ms, link_up, wait_ms);
    if (link->dgram_rx.has_peer && !link->dgram_rx.watchdog_reported && (link->dgram_rx.cfg.watchdog_timeout_ms > 0U)) {
        wait_ms = odx_min_u32(
            wait_ms, odx_elapsed_rem_ms(now_ms, link->dgram_rx.last_rx_ms, link->dgram_rx.cfg.watchdog_timeout_ms));
    }
    if (!link->has_pipe) { return wait_ms; }
    wait_ms = odx_link_wait_session_timers(link, now_ms, wait_ms);
    if ((link->pending_schema_kind != ODX_LINK_PEND_NONE) && (link->pending_schema_timeout_ms > 0U)) {
        wait_ms = odx_min_u32(
            wait_ms, odx_elapsed_rem_ms(now_ms, link->pending_schema_started_ms, link->pending_schema_timeout_ms));
    }
    return wait_ms;
}

uint32_t odx_link_next_wait(const odx_link_t *link, uint32_t now_ms) {
    if (link == NULL) { return ODX_WAIT_FOREVER; }
    bool ready_transport =
        (link->active_transport == NULL) || odx_transport_is_ready(link->active_transport, link->active_transport_ctx);
    bool link_up = ready_transport && !link->circuit_tripped;
    uint32_t wait_ms = odx_link_wait_pipe_io(link, now_ms, link_up, ODX_WAIT_FOREVER);
    if (wait_ms == 0U) { return 0U; }
    wait_ms = odx_link_wait_streams(link, now_ms, link_up, wait_ms);
    if (wait_ms == 0U) { return 0U; }
    return odx_link_wait_events_and_timers(link, now_ms, link_up, wait_ms);
}
