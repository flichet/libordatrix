/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_link_internal.h"
#include "odx_session_internal.h"

#include <limits.h>
#include <string.h>

#include "ordatrix/odx_endian.h"

static uint16_t odx_link_find_oldest_rx_slot(const odx_link_t *link) {
    uint16_t slot_idx = 0U;
    for (uint16_t i = 1U; i < link->rx_cache_count; ++i) {
        uint32_t ahead = link->cfg.rx_cache[slot_idx].tick_ms - link->cfg.rx_cache[i].tick_ms;
        if ((ahead > 0U) && (ahead < 0x80000000U)) { slot_idx = i; }
    }
    return slot_idx;
}

static bool odx_link_upsert_rx_sample(odx_link_t *link, uint16_t id, uint32_t tick_ms, const odx_link_val_t *val,
                                      bool bypass_stale) {
    if ((link->cfg.rx_cache == NULL) || (link->cfg.rx_cache_cap == 0U)) { return true; }
    for (uint16_t i = 0U; i < link->rx_cache_count; ++i) {
        odx_link_rx_sample_t *s = &link->cfg.rx_cache[i];
        if (s->id == id) {
            if (!bypass_stale && ((uint32_t)(tick_ms - s->tick_ms) >= 0x80000000U)) { return false; }
            s->val_type = val->type;
            s->valid = true;
            s->tick_ms = tick_ms;
            s->value = *val;
            return true;
        }
    }
    uint16_t slot_idx =
        (link->rx_cache_count < link->cfg.rx_cache_cap) ? link->rx_cache_count++ : odx_link_find_oldest_rx_slot(link);
    odx_link_rx_sample_t *s = &link->cfg.rx_cache[slot_idx];
    s->id = id;
    s->val_type = val->type;
    s->valid = true;
    s->tick_ms = tick_ms;
    s->value = *val;
    return true;
}

static bool odx_link_val_is_int_type(uint8_t vt) {
    return (vt == (uint8_t)ODX_VAL_I32) || (vt == (uint8_t)ODX_VAL_U32) || (vt == (uint8_t)ODX_VAL_I64) ||
           (vt == (uint8_t)ODX_VAL_U64);
}

static odx_status_t odx_link_decode_stream_32(uint8_t vt, const uint8_t *raw, odx_link_val_t *val) {
    if (vt == (uint8_t)ODX_VAL_I32) {
        int64_t tmp = odx_le_read_i64(raw);
        if ((tmp < (int64_t)INT32_MIN) || (tmp > (int64_t)INT32_MAX)) { return ODX_ERR_REJECTED; }
        val->v.i32 = (int32_t)tmp;
        return ODX_OK;
    }
    uint64_t tmp = odx_le_read_u64(raw);
    if (tmp > (uint64_t)UINT32_MAX) { return ODX_ERR_REJECTED; }
    val->v.u32 = (uint32_t)tmp;
    return ODX_OK;
}

static odx_status_t odx_link_decode_stream_float(uint8_t vt, const uint8_t *raw, odx_link_val_t *val) {
    if (vt == (uint8_t)ODX_VAL_F32) {
        return (odx_f32_le_read(raw, &val->v.f32) == ODX_OK) ? ODX_OK : ODX_ERR_NOT_FINITE;
    }
    return (odx_f64_le_read(raw, &val->v.f64) == ODX_OK) ? ODX_OK : ODX_ERR_NOT_FINITE;
}

static odx_status_t odx_link_decode_stream_val(uint8_t vt, const uint8_t *raw, odx_link_val_t *val) {
    memset(val, 0, sizeof(*val));
    val->type = vt;
    switch (vt) {
    case ODX_VAL_BOOL:
        if (raw[0] > 1U) { return ODX_ERR_INVALID_ARG; }
        val->v.b = (raw[0] != 0U);
        return ODX_OK;
    case ODX_VAL_I32:
    case ODX_VAL_U32:
        return odx_link_decode_stream_32(vt, raw, val);
    case ODX_VAL_I64:
        val->v.i64 = odx_le_read_i64(raw);
        return ODX_OK;
    case ODX_VAL_U64:
        val->v.u64 = odx_le_read_u64(raw);
        return ODX_OK;
    case ODX_VAL_F32:
    case ODX_VAL_F64:
        return odx_link_decode_stream_float(vt, raw, val);
    default:
        return ODX_ERR_INVALID_ARG;
    }
}

static bool odx_link_apply_rx_stream_entry(odx_link_entry_t *rx_e, uint32_t tick_ms, const odx_link_val_t *val,
                                           bool bypass_stale) {
    const odx_link_val_t *wval = val;
    odx_link_val_t conv;
    if (rx_e->val_type != val->type) {
        if (!odx_link_val_is_int_type(rx_e->val_type) || !odx_link_val_is_int_type(val->type) ||
            (odx_link_val_convert(val, rx_e->val_type, &conv) != ODX_OK)) {
            return true;
        }
        wval = &conv;
    }
    if (!bypass_stale && rx_e->has_last_tx && ((uint32_t)(tick_ms - rx_e->last_tx_ms) >= 0x80000000U)) { return false; }
    if (odx_link_write_entry_val(rx_e, wval) == ODX_OK) {
        rx_e->has_last_tx = true;
        rx_e->last_tx_ms = tick_ms;
    }
    return true;
}

static void odx_link_notify_stream_cb(odx_link_t *link, uint16_t id, uint32_t tick_ms, const odx_link_val_t *val,
                                      bool bypass_stale) {
    if ((link->cfg.callbacks != NULL) && (link->cfg.callbacks->on_stream != NULL)) {
        bool prev_rel = link->rx_from_reliable;
        link->rx_from_reliable = bypass_stale;
        link->cfg.callbacks->on_stream(link->cfg.app_ctx, id, tick_ms, val);
        link->rx_from_reliable = prev_rel;
    }
}

static odx_status_t odx_link_parse_stream_rec(const uint8_t *rec, uint16_t rec_sz, uint16_t *out_id,
                                              odx_link_val_t *out_val) {
    if ((rec == NULL) || (rec_sz != ODX_LINK_STREAM_REC_SIZE)) { return ODX_ERR_BAD_LENGTH; }
    uint16_t id = odx_le_read_u16(&rec[0]);
    uint8_t vt = rec[2];
    if ((id < ODX_LINK_MIN_USER_ID) || (id > ODX_LINK_MAX_USER_ID) || !odx_link_val_type_valid(vt)) {
        return ODX_ERR_INVALID_ARG;
    }
    *out_id = id;
    return odx_link_decode_stream_val(vt, &rec[4], out_val);
}

odx_status_t odx_link_handle_stream_rec_ex(odx_link_t *link, uint32_t tick_ms, const uint8_t *rec, uint16_t rec_sz,
                                           bool from_reliable) {
    if (link == NULL) { return ODX_ERR_BAD_LENGTH; }
    uint16_t id = 0U;
    odx_link_val_t val;
    odx_status_t st = odx_link_parse_stream_rec(rec, rec_sz, &id, &val);
    if (st != ODX_OK) { return st; }

    odx_link_entry_t *rx_e = odx_link_find_entry_mut(link, id, ODX_LINK_KIND_STREAM, true);
    bool bypass_stale = from_reliable || ((rx_e != NULL) && ((rx_e->flags & ODX_LINK_RELIABLE) != 0U));
    if (!odx_link_upsert_rx_sample(link, id, tick_ms, &val, bypass_stale)) { return ODX_OK; }
    if ((rx_e != NULL) && !odx_link_apply_rx_stream_entry(rx_e, tick_ms, &val, bypass_stale)) { return ODX_OK; }
    odx_link_notify_stream_cb(link, id, tick_ms, &val, bypass_stale);
    return ODX_OK;
}

void odx_link_on_dgram_telemetry(void *ctx, const odx_hdr_t *hdr, const uint8_t *rec, uint16_t rec_sz) {
    odx_link_t *link = (odx_link_t *)ctx;
    if ((link == NULL) || (hdr == NULL)) { return; }
    bool from_rel = link->rx_force_reliable;
    if (hdr->schema_or_cmd == ODX_LINK_SCHEMA_STREAM) {
        (void)odx_link_handle_stream_rec_ex(link, hdr->tick_ms, rec, rec_sz, from_rel);
    } else if (hdr->schema_or_cmd == ODX_LINK_SCHEMA_LOG) {
        (void)odx_link_handle_log_rec_ex(link, hdr->tick_ms, rec, rec_sz, from_rel);
    }
}

static odx_status_t odx_link_encode_stream_val(const odx_link_val_t *val, uint8_t *raw) {
    switch (val->type) {
    case ODX_VAL_BOOL:
        raw[0] = val->v.b ? 1U : 0U;
        return ODX_OK;
    case ODX_VAL_I32:
        odx_le_write_i64(raw, (int64_t)val->v.i32);
        return ODX_OK;
    case ODX_VAL_U32:
        odx_le_write_u64(raw, (uint64_t)val->v.u32);
        return ODX_OK;
    case ODX_VAL_I64:
        odx_le_write_i64(raw, val->v.i64);
        return ODX_OK;
    case ODX_VAL_U64:
        odx_le_write_u64(raw, val->v.u64);
        return ODX_OK;
    case ODX_VAL_F32:
        return odx_f32_le_write(raw, val->v.f32);
    case ODX_VAL_F64:
        return odx_f64_le_write(raw, val->v.f64);
    default:
        return ODX_ERR_INVALID_ARG;
    }
}

static odx_status_t odx_link_encode_stream_rec(uint16_t id, const odx_link_val_t *val,
                                               uint8_t rec[ODX_LINK_STREAM_REC_SIZE]) {
    if ((val == NULL) || (id < ODX_LINK_MIN_USER_ID) || (id > ODX_LINK_MAX_USER_ID) ||
        !odx_link_val_type_valid(val->type)) {
        return ODX_ERR_INVALID_ARG;
    }
    memset(rec, 0, ODX_LINK_STREAM_REC_SIZE);
    odx_le_write_u16(&rec[0], id);
    rec[2] = val->type;
    return odx_link_encode_stream_val(val, &rec[4]);
}

static odx_link_event_pending_t *odx_link_alloc_event_slot(odx_link_t *link) {
    for (size_t i = 0U; i < ODX_LINK_MAX_PENDING_EVENTS; ++i) {
        if (!link->pending_events[i].active) { return &link->pending_events[i]; }
    }
    return NULL;
}

static odx_status_t odx_link_send_reliable_scalar_batch(odx_link_t *link, uint32_t tick_ms,
                                                        const uint8_t rec[ODX_LINK_STREAM_REC_SIZE]) {
    uint8_t payload[ODX_DGRAM_BATCH_HDR_SIZE + ODX_DGRAM_BATCH_REC_HDR_SIZE + ODX_LINK_STREAM_REC_SIZE];
    odx_link_write_batch_hdr(payload, ODX_LINK_STREAM_REC_SIZE, tick_ms);
    memcpy(&payload[ODX_DGRAM_BATCH_HDR_SIZE + ODX_DGRAM_BATCH_REC_HDR_SIZE], rec, ODX_LINK_STREAM_REC_SIZE);
    uint32_t seq = link->unified_mode ? link->dgram_tx.seq_num : odx_session_alloc_req_id(&link->session);
    odx_status_t st = odx_session_send_frame(&link->session, ODX_MSG_TELEMETRY_BATCH, ODX_FLAG_NONE, seq, tick_ms,
                                             ODX_LINK_SCHEMA_STREAM, payload, (uint16_t)sizeof(payload));
    if ((st == ODX_OK) && link->unified_mode) { link->dgram_tx.seq_num++; }
    return st;
}

static odx_status_t odx_link_send_event_stream_payload(odx_link_t *link, uint32_t req_id, uint32_t hdr_tick_ms,
                                                       uint32_t orig_tick_ms, uint16_t entry_id,
                                                       const odx_link_val_t *val) {
    uint8_t payload[5U + ODX_LINK_STREAM_REC_SIZE];
    payload[0] = 1U;
    odx_le_write_u32(&payload[1], orig_tick_ms);
    (void)odx_link_encode_stream_rec(entry_id, val, &payload[5]);
    return odx_session_send_frame(&link->session, ODX_MSG_CMD_EXEC, ODX_FLAG_NONE, req_id, hdr_tick_ms,
                                  ODX_LINK_SYS_EVENT_PUSH, payload, (uint16_t)sizeof(payload));
}

typedef struct {
    uint8_t kind;
    uint16_t entry_id;
    bool commit_entry;
    uint32_t tick_ms;
    const odx_link_val_t *val;
    const uint8_t *rec;
    uint16_t rec_sz;
} odx_link_event_push_t;

static uint32_t odx_link_event_sent_ms(const odx_link_t *link, uint32_t tick_ms) {
    if ((link->session.cfg.io != NULL) && (link->session.cfg.io->get_tick_ms != NULL)) {
        return link->session.cfg.io->get_tick_ms(link->session.cfg.io_ctx);
    }
    return link->has_poll_clock ? link->last_now_ms : tick_ms;
}

static odx_status_t odx_link_enqueue_event_push(odx_link_t *link, const odx_link_event_push_t *spec) {
    if ((spec->kind == 2U) && (link->pending_log_len > 0U)) { return ODX_ERR_TX_BUSY; }
    odx_link_event_pending_t *pe = odx_link_alloc_event_slot(link);
    if (pe == NULL) { return ODX_ERR_TX_BUSY; }
    uint32_t sent_ms = odx_link_event_sent_ms(link, spec->tick_ms);
    uint32_t req_id = odx_session_alloc_req_id(&link->session);
    odx_status_t st;
    if (spec->kind == 1U) {
        st = odx_link_send_event_stream_payload(link, req_id, spec->tick_ms, spec->tick_ms, spec->entry_id, spec->val);
    } else {
        link->pending_log_payload[0] = 2U;
        odx_le_write_u32(&link->pending_log_payload[1], spec->tick_ms);
        if (spec->rec != NULL) { memcpy(&link->pending_log_payload[5], spec->rec, spec->rec_sz); }
        uint16_t pl = (uint16_t)(5U + spec->rec_sz);
        st = odx_session_send_frame(&link->session, ODX_MSG_CMD_EXEC, ODX_FLAG_NONE, req_id, spec->tick_ms,
                                    ODX_LINK_SYS_EVENT_PUSH, link->pending_log_payload, pl);
        if (st == ODX_OK) { link->pending_log_len = pl; }
    }
    if (st != ODX_OK) {
        memset(pe, 0, sizeof(*pe));
        return st;
    }
    pe->active = true;
    pe->commit_entry = spec->commit_entry;
    pe->kind = spec->kind;
    pe->retries = 0U;
    pe->entry_id = spec->entry_id;
    pe->req_id = req_id;
    pe->orig_tick_ms = spec->tick_ms;
    pe->sent_ms = sent_ms;
    pe->timeout_ms = (link->cfg.pipe_req_timeout_ms > 0U) ? link->cfg.pipe_req_timeout_ms : ODX_DEFAULT_REQ_TIMEOUT_MS;
    if (spec->val != NULL) { pe->sent_val = *spec->val; }
    return ODX_OK;
}

odx_status_t odx_link_stream_val_qos(odx_link_t *link, uint16_t id, const odx_link_val_t *val, uint32_t tick_ms,
                                     odx_qos_t qos) {
    if (link == NULL) { return ODX_ERR_INVALID_ARG; }
    uint8_t rec[ODX_LINK_STREAM_REC_SIZE];
    odx_status_t st = odx_link_encode_stream_rec(id, val, rec);
    if (st != ODX_OK) { return st; }
    if (qos == ODX_QOS_RELIABLE) {
        if (!link->has_pipe) { return ODX_ERR_INVALID_ARG; }
        if ((link->eff_transport_caps & ODX_TRANSPORT_CAP_RELIABLE_PIPE) != 0U) {
            return odx_link_send_reliable_scalar_batch(link, tick_ms, rec);
        }
        const odx_link_event_push_t push = {1U, id, false, tick_ms, val, rec, (uint16_t)sizeof(rec)};
        return odx_link_enqueue_event_push(link, &push);
    }
    if (!link->has_dgram_tx) { return ODX_ERR_INVALID_ARG; }
    return odx_dgram_push_record(&link->dgram_tx, ODX_LINK_SCHEMA_STREAM, tick_ms, rec, (uint16_t)sizeof(rec));
}

odx_status_t odx_link_stream_val(odx_link_t *link, uint16_t id, const odx_link_val_t *val, uint32_t tick_ms) {
    if (link == NULL) { return ODX_ERR_INVALID_ARG; }
    const odx_link_entry_t *e = odx_link_find_entry(link, id, (uint8_t)ODX_LINK_KIND_STREAM);
    odx_qos_t qos = ((e != NULL) && ((e->flags & ODX_LINK_RELIABLE) != 0U)) ? ODX_QOS_RELIABLE : ODX_QOS_BEST_EFFORT;
    return odx_link_stream_val_qos(link, id, val, tick_ms, qos);
}

odx_status_t odx_link_stream_flush(odx_link_t *link) {
    if ((link == NULL) || !link->has_dgram_tx) { return ODX_ERR_INVALID_ARG; }
    return odx_dgram_flush(&link->dgram_tx);
}

static odx_status_t odx_link_validate_log_args(const odx_link_t *link, odx_log_level_t level, const char *msg,
                                               size_t len) {
    if ((link == NULL) || ((uint32_t)level > (uint32_t)ODX_LOG_ERROR) || ((len > 0U) && (msg == NULL))) {
        return ODX_ERR_INVALID_ARG;
    }
    if (len > ODX_LINK_LOG_MAX_TEXT) { return ODX_ERR_MTU_EXCEEDED; }
    if ((len > 0U) && (memchr(msg, '\0', len) != NULL)) { return ODX_ERR_INVALID_ARG; }
    return ODX_OK;
}

uint16_t odx_link_fill_log_rec(uint8_t *rec, odx_log_level_t level, const char *msg, size_t len) {
    rec[0] = (uint8_t)level;
    rec[1] = (uint8_t)len;
    if (len > 0U) { memcpy(&rec[2], msg, len); }
    return (uint16_t)(2U + len);
}

static odx_status_t odx_link_send_reliable_log_event(odx_link_t *link, odx_log_level_t level, uint32_t tick_ms,
                                                     const char *msg, size_t len) {
    if (link->pending_log_len > 0U) { return ODX_ERR_TX_BUSY; }
    uint16_t rec_len = odx_link_fill_log_rec(&link->pending_log_payload[5], level, msg, len);
    const odx_link_event_push_t push = {2U, 0U, false, tick_ms, NULL, NULL, rec_len};
    return odx_link_enqueue_event_push(link, &push);
}

odx_status_t odx_link_log_at_n_qos(odx_link_t *link, odx_log_level_t level, uint32_t tick_ms, const char *msg,
                                   size_t len, odx_qos_t qos) {
    odx_status_t vst = odx_link_validate_log_args(link, level, msg, len);
    if (vst != ODX_OK) { return vst; }
    if (qos == ODX_QOS_RELIABLE) {
        if (!link->has_pipe) { return ODX_ERR_INVALID_ARG; }
        if ((link->eff_transport_caps & ODX_TRANSPORT_CAP_RELIABLE_PIPE) != 0U) {
            return odx_link_send_reliable_log_pipe(link, level, tick_ms, msg, len);
        }
        return odx_link_send_reliable_log_event(link, level, tick_ms, msg, len);
    }
    if (!link->has_dgram_tx) { return ODX_ERR_INVALID_ARG; }
    uint8_t rec[2U + ODX_LINK_LOG_MAX_TEXT];
    uint16_t rec_len = odx_link_fill_log_rec(rec, level, msg, len);
    odx_status_t st = odx_dgram_push_record(&link->dgram_tx, ODX_LINK_SCHEMA_LOG, tick_ms, rec, rec_len);
    return (st == ODX_OK) ? odx_dgram_flush(&link->dgram_tx) : st;
}

odx_status_t odx_link_log_n_qos(odx_link_t *link, odx_log_level_t level, const char *msg, size_t len, odx_qos_t qos) {
    if (link == NULL) { return ODX_ERR_INVALID_ARG; }
    uint32_t tick_ms = link->last_now_ms;
    if (link->has_dgram_tx && (link->dgram_tx.cfg.io != NULL) && (link->dgram_tx.cfg.io->get_tick_ms != NULL)) {
        tick_ms = link->dgram_tx.cfg.io->get_tick_ms(link->dgram_tx.cfg.io_ctx);
    } else if (link->has_pipe && (link->session.cfg.io != NULL) && (link->session.cfg.io->get_tick_ms != NULL)) {
        tick_ms = link->session.cfg.io->get_tick_ms(link->session.cfg.io_ctx);
    }
    return odx_link_log_at_n_qos(link, level, tick_ms, msg, len, qos);
}

odx_status_t odx_link_log_at_n(odx_link_t *link, odx_log_level_t level, uint32_t tick_ms, const char *msg, size_t len) {
    return odx_link_log_at_n_qos(link, level, tick_ms, msg, len, ODX_QOS_BEST_EFFORT);
}

odx_status_t odx_link_log_n(odx_link_t *link, odx_log_level_t level, const char *msg, size_t len) {
    return odx_link_log_n_qos(link, level, msg, len, ODX_QOS_BEST_EFFORT);
}

void odx_link_clear_pending_events(odx_link_t *link) {
    if (link != NULL) {
        memset(link->pending_events, 0, sizeof(link->pending_events));
        link->pending_log_len = 0U;
    }
}

bool odx_link_entry_event_pending(const odx_link_t *link, uint16_t entry_id) {
    if (link == NULL) { return false; }
    for (size_t i = 0U; i < ODX_LINK_MAX_PENDING_EVENTS; ++i) {
        if (link->pending_events[i].active && (link->pending_events[i].kind == 1U) &&
            (link->pending_events[i].entry_id == entry_id)) {
            return true;
        }
    }
    return false;
}

static void odx_link_poll_one_pending_event(odx_link_t *link, odx_link_event_pending_t *pe, uint32_t now_ms) {
    if (pe->retries >= ODX_LINK_EVENT_MAX_RETRIES) {
        if (pe->kind == 2U) { link->pending_log_len = 0U; }
        memset(pe, 0, sizeof(*pe));
        return;
    }
    if (!link->has_pipe || link->circuit_tripped || !odx_link_transport_ready(link)) { return; }
    odx_status_t st = (pe->kind == 1U) ? odx_link_send_event_stream_payload(link, pe->req_id, now_ms, pe->orig_tick_ms,
                                                                            pe->entry_id, &pe->sent_val)
                                       : odx_session_send_frame(&link->session, ODX_MSG_CMD_EXEC, ODX_FLAG_NONE,
                                                                pe->req_id, now_ms, ODX_LINK_SYS_EVENT_PUSH,
                                                                link->pending_log_payload, link->pending_log_len);
    if (st == ODX_OK) {
        pe->retries++;
        pe->sent_ms = now_ms;
    } else if (st != ODX_ERR_TX_BUSY) {
        if (pe->kind == 2U) { link->pending_log_len = 0U; }
        memset(pe, 0, sizeof(*pe));
    }
}

void odx_link_poll_pending_events(odx_link_t *link, uint32_t now_ms) {
    if (link == NULL) { return; }
    for (size_t i = 0U; i < ODX_LINK_MAX_PENDING_EVENTS; ++i) {
        odx_link_event_pending_t *pe = &link->pending_events[i];
        if (pe->active && ((now_ms - pe->sent_ms) >= pe->timeout_ms)) {
            odx_link_poll_one_pending_event(link, pe, now_ms);
        }
    }
}

static bool odx_link_event_ack_ok(const odx_hdr_t *hdr, const uint8_t *payload, uint16_t len) {
    if (hdr->msg_type != ODX_MSG_ACK) { return false; }
    if ((len == ODX_ACK_PAYLOAD_SIZE) && (payload != NULL)) { return odx_le_read_i32(payload) == 0; }
    return true;
}

static void odx_link_mark_entry_sent(odx_link_entry_t *e, uint32_t tick_ms, const odx_link_val_t *val) {
    e->has_last_tx = true;
    e->last_tx_ms = tick_ms;
    e->last_sample_ms = tick_ms;
    e->last_sent_val = *val;
    e->has_last_sent_val = true;
}

static void odx_link_commit_pending_event_entry(odx_link_t *link, const odx_link_event_pending_t *pe) {
    odx_link_entry_t *e = odx_link_find_entry_mut(link, pe->entry_id, (uint8_t)ODX_LINK_KIND_STREAM, false);
    if (e != NULL) { odx_link_mark_entry_sent(e, pe->orig_tick_ms, &pe->sent_val); }
}

bool odx_link_event_on_response(odx_link_t *link, const odx_hdr_t *hdr, const uint8_t *payload, uint16_t len) {
    if ((link == NULL) || (hdr == NULL) || ((hdr->flags & ODX_FLAG_IS_RESPONSE) == 0U)) { return false; }
    for (size_t i = 0U; i < ODX_LINK_MAX_PENDING_EVENTS; ++i) {
        odx_link_event_pending_t *pe = &link->pending_events[i];
        if (!pe->active || (pe->req_id != hdr->seq_or_req_id)) { continue; }
        if (odx_link_event_ack_ok(hdr, payload, len) && pe->commit_entry) {
            odx_link_commit_pending_event_entry(link, pe);
        }
        if (pe->kind == 2U) { link->pending_log_len = 0U; }
        memset(pe, 0, sizeof(*pe));
        return true;
    }
    return false;
}

odx_status_t odx_link_send_entry_reliable(odx_link_t *link, odx_link_entry_t *e, const odx_link_val_t *val,
                                          uint32_t now_ms) {
    if ((link == NULL) || (e == NULL) || (val == NULL) || !link->has_pipe) { return ODX_ERR_INVALID_ARG; }
    uint8_t rec[ODX_LINK_STREAM_REC_SIZE];
    odx_status_t st = odx_link_encode_stream_rec(e->id, val, rec);
    if (st != ODX_OK) { return st; }
    if ((link->eff_transport_caps & ODX_TRANSPORT_CAP_RELIABLE_PIPE) != 0U) {
        st = odx_link_send_reliable_scalar_batch(link, now_ms, rec);
        if (st == ODX_OK) { odx_link_mark_entry_sent(e, now_ms, val); }
        return st;
    }
    const odx_link_event_push_t push = {1U, e->id, true, now_ms, val, rec, (uint16_t)sizeof(rec)};
    return odx_link_enqueue_event_push(link, &push);
}

odx_status_t odx_link_log_at(odx_link_t *link, odx_log_level_t level, uint32_t tick_ms, const char *msg) {
    return (msg != NULL) ? odx_link_log_at_n(link, level, tick_ms, msg, strlen(msg)) : ODX_ERR_INVALID_ARG;
}

odx_status_t odx_link_log(odx_link_t *link, odx_log_level_t level, const char *msg) {
    return (msg != NULL) ? odx_link_log_n(link, level, msg, strlen(msg)) : ODX_ERR_INVALID_ARG;
}
