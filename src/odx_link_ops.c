/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_link_internal.h"
#include "odx_session_internal.h"
#include <limits.h>
#include <string.h>
#include "ordatrix/odx_endian.h"

bool odx_link_key_eq(const char *k, size_t klen, const char *lit) {
    size_t lit_len = strlen(lit);
    return (klen == lit_len) && (memcmp(k, lit, lit_len) == 0);
}

odx_status_t odx_link_dec_u16_key(odx_cbor_dec_t *dec, uint16_t *out) {
    uint64_t u = 0ULL;
    odx_status_t st = odx_cbor_dec_get_uint(dec, &u);
    if (st != ODX_OK) { return st; }
    if (u > 0xFFFFULL) { return ODX_ERR_REJECTED; }
    *out = (uint16_t)u;
    return ODX_OK;
}

static odx_status_t odx_link_param_write_kv(odx_cbor_dec_t *dec, const char *k, size_t klen, uint8_t *seen,
                                            uint16_t *param_id, size_t *val_off) {
    if (odx_link_key_eq(k, klen, "id")) {
        if ((*seen & 1U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        *seen |= 1U;
        return odx_link_dec_u16_key(dec, param_id);
    }
    if (odx_link_key_eq(k, klen, "val")) {
        if ((*seen & 2U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        *seen |= 2U;
        *val_off = dec->offset;
        return odx_cbor_dec_skip(dec);
    }
    return odx_cbor_dec_skip(dec);
}

static odx_status_t odx_link_decode_param_write_map(const uint8_t *payload, uint16_t len, odx_cbor_dec_t *dec,
                                                    uint16_t *param_id, size_t *val_off) {
    if ((payload == NULL) || (len == 0U)) { return ODX_ERR_INVALID_ARG; }
    odx_cbor_dec_init(dec, payload, len);
    size_t pairs = 0U;
    odx_status_t st = odx_cbor_dec_get_map(dec, &pairs);
    if (st != ODX_OK) { return st; }
    uint8_t seen = 0U;
    for (size_t i = 0U; i < pairs; ++i) {
        const char *k = NULL;
        size_t klen = 0U;
        st = odx_cbor_dec_get_text(dec, &k, &klen);
        if (st == ODX_OK) { st = odx_link_param_write_kv(dec, k, klen, &seen, param_id, val_off); }
        if (st != ODX_OK) { return st; }
    }
    if (odx_cbor_dec_remaining(dec) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
    return (seen == 3U) ? ODX_OK : ODX_ERR_CBOR_MISSING;
}

static odx_status_t odx_link_parse_param_write(odx_link_t *link, const uint8_t *payload, uint16_t len,
                                               odx_link_entry_t **out_entry, odx_link_val_t *out_val) {
    odx_cbor_dec_t dec;
    uint16_t param_id = 0U;
    size_t val_off = 0U;
    odx_status_t st = odx_link_decode_param_write_map(payload, len, &dec, &param_id, &val_off);
    if (st != ODX_OK) { return st; }
    odx_link_entry_t *e = odx_link_find_pub_entry_mut(link, param_id);
    if ((e == NULL) || (e->kind != (uint8_t)ODX_LINK_KIND_PARAM)) { return ODX_ERR_SCHEMA_UNKNOWN; }
    if ((e->flags & ODX_LINK_WRITE) == 0U) { return ODX_ERR_READ_ONLY; }
    dec.offset = val_off;
    st = odx_link_dec_cbor_val(&dec, e->val_type, out_val);
    if (st == ODX_OK) { st = odx_link_check_limits(e, out_val); }
    if (st == ODX_OK) { *out_entry = e; }
    return st;
}

static odx_status_t odx_link_cmd_arg_kv(odx_cbor_dec_t *dec, const char *k, size_t klen, bool *seen_arg,
                                        int64_t *out_arg) {
    if (!odx_link_key_eq(k, klen, "arg")) { return odx_cbor_dec_skip(dec); }
    if (*seen_arg) { return ODX_ERR_CBOR_SYNTAX; }
    *seen_arg = true;
    return odx_cbor_dec_get_int(dec, out_arg);
}

static odx_status_t odx_link_parse_cmd_arg(const uint8_t *payload, uint16_t len, int64_t *out_arg) {
    *out_arg = 0;
    if (len == 0U) { return ODX_OK; }
    if (payload == NULL) { return ODX_ERR_INVALID_ARG; }
    odx_cbor_dec_t dec;
    odx_cbor_dec_init(&dec, payload, len);
    size_t pairs = 0U;
    odx_status_t st = odx_cbor_dec_get_map(&dec, &pairs);
    if (st != ODX_OK) { return st; }
    bool seen_arg = false;
    for (size_t i = 0U; i < pairs; ++i) {
        const char *k = NULL;
        size_t klen = 0U;
        st = odx_cbor_dec_get_text(&dec, &k, &klen);
        if (st == ODX_OK) { st = odx_link_cmd_arg_kv(&dec, k, klen, &seen_arg, out_arg); }
        if (st != ODX_OK) { return st; }
    }
    if (odx_cbor_dec_remaining(&dec) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
    return seen_arg ? ODX_OK : ODX_ERR_CBOR_MISSING;
}

static odx_status_t odx_link_handle_event_push(odx_link_t *link, const uint8_t *payload, uint16_t len) {
    if ((payload == NULL) || (len < 6U)) { return ODX_ERR_BAD_LENGTH; }
    uint8_t kind = payload[0];
    uint32_t tick_ms = odx_le_read_u32(&payload[1]);
    const uint8_t *rec = payload + 5U;
    uint16_t rec_sz = (uint16_t)(len - 5U);
    if (kind == 1U) {
        if (rec_sz != ODX_LINK_STREAM_REC_SIZE) { return ODX_ERR_BAD_LENGTH; }
        return odx_link_handle_stream_rec_ex(link, tick_ms, rec, rec_sz, true);
    }
    if (kind == 2U) { return odx_link_handle_log_rec_ex(link, tick_ms, rec, rec_sz, true); }
    return ODX_ERR_INVALID_ARG;
}

static odx_status_t odx_link_exec_param_write(odx_link_t *link, const uint8_t *payload, uint16_t len) {
    odx_link_entry_t *e = NULL;
    odx_link_val_t val;
    odx_status_t st = odx_link_parse_param_write(link, payload, len, &e, &val);
    if (st != ODX_OK) { return st; }
    if ((e->flags & ODX_LINK_SBO) != 0U) { return ODX_ERR_SBO_NOT_ARMED; }
    if ((link->cfg.callbacks != NULL) && (link->cfg.callbacks->on_param_write != NULL)) {
        st = link->cfg.callbacks->on_param_write(link->cfg.app_ctx, e->id, &val);
        if (st != ODX_OK) { return st; }
    }
    st = odx_link_write_entry_val(e, &val);
    if ((st == ODX_OK) && (link->cfg.callbacks != NULL) && (link->cfg.callbacks->on_param_changed != NULL)) {
        link->cfg.callbacks->on_param_changed(link->cfg.app_ctx, e->id, &val);
    }
    return st;
}

static odx_status_t odx_link_exec_user_cmd(odx_link_t *link, uint16_t cmd_id, const uint8_t *payload, uint16_t len) {
    const odx_link_entry_t *e = odx_link_find_pub_entry_mut(link, cmd_id);
    if ((e == NULL) || (e->kind != (uint8_t)ODX_LINK_KIND_CMD)) { return ODX_ERR_NOT_SUPPORTED; }
    if ((e->flags & ODX_LINK_SBO) != 0U) { return ODX_ERR_SBO_NOT_ARMED; }
    int64_t arg = 0;
    odx_status_t st = odx_link_parse_cmd_arg(payload, len, &arg);
    return (st == ODX_OK) ? e->cmd_fn(e->cmd_ctx, arg) : st;
}

odx_status_t odx_link_on_cmd_exec(void *ctx, uint16_t cmd_id, const uint8_t *payload, uint16_t len) {
    odx_link_t *link = (odx_link_t *)ctx;
    if (link == NULL) { return ODX_ERR_INVALID_ARG; }
    if (cmd_id == ODX_LINK_SYS_HELLO) { return odx_link_handle_hello_cmd(link, payload, len); }
    if (cmd_id == ODX_LINK_SYS_STREAM_CFG) { return odx_link_handle_stream_cfg(link, payload, len); }
    if (cmd_id == ODX_LINK_SYS_EVENT_PUSH) { return odx_link_handle_event_push(link, payload, len); }
    if (cmd_id == ODX_LINK_SYS_PARAM_WRITE) { return odx_link_exec_param_write(link, payload, len); }
    if ((cmd_id >= ODX_LINK_MIN_USER_ID) && (cmd_id <= ODX_LINK_MAX_USER_ID)) {
        return odx_link_exec_user_cmd(link, cmd_id, payload, len);
    }
    return ODX_ERR_NOT_SUPPORTED;
}

static odx_status_t odx_link_prepare_param_write(odx_link_t *link, const uint8_t *payload, uint16_t len) {
    odx_link_entry_t *e = NULL;
    odx_link_val_t val;
    odx_status_t st = odx_link_parse_param_write(link, payload, len, &e, &val);
    if ((st == ODX_OK) && (link->cfg.callbacks != NULL) && (link->cfg.callbacks->on_param_write != NULL)) {
        st = link->cfg.callbacks->on_param_write(link->cfg.app_ctx, e->id, &val);
    }
    if (st != ODX_OK) { return st; }
    link->staged_param_valid = true;
    link->staged_param_id = e->id;
    link->staged_param_val = val;
    return ODX_OK;
}

static odx_status_t odx_link_prepare_user_cmd(odx_link_t *link, uint16_t cmd_id, const uint8_t *payload, uint16_t len) {
    const odx_link_entry_t *e = odx_link_find_pub_entry_mut(link, cmd_id);
    if ((e == NULL) || (e->kind != (uint8_t)ODX_LINK_KIND_CMD)) { return ODX_ERR_NOT_SUPPORTED; }
    int64_t arg = 0;
    odx_status_t st = odx_link_parse_cmd_arg(payload, len, &arg);
    if (st != ODX_OK) { return st; }
    link->staged_cmd_valid = true;
    link->staged_cmd_id = cmd_id;
    link->staged_cmd_arg = arg;
    return ODX_OK;
}

odx_status_t odx_link_on_cmd_prepare(void *ctx, uint16_t cmd_id, const uint8_t *payload, uint16_t len) {
    odx_link_t *link = (odx_link_t *)ctx;
    if (link == NULL) { return ODX_ERR_INVALID_ARG; }
    link->staged_param_valid = false;
    link->staged_cmd_valid = false;
    if (cmd_id == ODX_LINK_SYS_PARAM_WRITE) { return odx_link_prepare_param_write(link, payload, len); }
    if ((cmd_id >= ODX_LINK_MIN_USER_ID) && (cmd_id <= ODX_LINK_MAX_USER_ID)) {
        return odx_link_prepare_user_cmd(link, cmd_id, payload, len);
    }
    return ODX_ERR_NOT_SUPPORTED;
}

static odx_status_t odx_link_commit_param_write(odx_link_t *link) {
    if (!link->staged_param_valid) { return ODX_ERR_SBO_NOT_ARMED; }
    uint16_t pid = link->staged_param_id;
    odx_link_val_t val = link->staged_param_val;
    link->staged_param_valid = false;
    odx_link_entry_t *e = odx_link_find_pub_entry_mut(link, pid);
    if ((e == NULL) || (e->kind != (uint8_t)ODX_LINK_KIND_PARAM)) { return ODX_ERR_SCHEMA_UNKNOWN; }
    odx_status_t st = odx_link_write_entry_val(e, &val);
    if ((st == ODX_OK) && (link->cfg.callbacks != NULL) && (link->cfg.callbacks->on_param_changed != NULL)) {
        link->cfg.callbacks->on_param_changed(link->cfg.app_ctx, pid, &val);
    }
    return st;
}

static odx_status_t odx_link_commit_user_cmd(odx_link_t *link, uint16_t cmd_id) {
    if (!link->staged_cmd_valid || (link->staged_cmd_id != cmd_id)) { return ODX_ERR_SBO_NOT_ARMED; }
    int64_t arg = link->staged_cmd_arg;
    link->staged_cmd_valid = false;
    const odx_link_entry_t *e = odx_link_find_pub_entry_mut(link, cmd_id);
    if ((e == NULL) || (e->kind != (uint8_t)ODX_LINK_KIND_CMD)) { return ODX_ERR_NOT_SUPPORTED; }
    return e->cmd_fn(e->cmd_ctx, arg);
}

odx_status_t odx_link_on_cmd_commit(void *ctx, uint16_t cmd_id) {
    odx_link_t *link = (odx_link_t *)ctx;
    if (link == NULL) { return ODX_ERR_INVALID_ARG; }
    if (cmd_id == ODX_LINK_SYS_PARAM_WRITE) { return odx_link_commit_param_write(link); }
    if ((cmd_id >= ODX_LINK_MIN_USER_ID) && (cmd_id <= ODX_LINK_MAX_USER_ID)) {
        return odx_link_commit_user_cmd(link, cmd_id);
    }
    return ODX_ERR_SBO_NOT_ARMED;
}

void odx_link_on_cmd_cancel(void *ctx, uint16_t cmd_id) {
    (void)cmd_id;
    odx_link_t *link = (odx_link_t *)ctx;
    if (link == NULL) { return; }
    link->staged_param_valid = false;
    link->staged_cmd_valid = false;
}

static void odx_link_dispatch_cancel_cb(const odx_link_schema_req_t *snap, odx_status_t status) {
    if ((snap->kind == ODX_LINK_PEND_PARAM_GET) && (snap->pg_cb != NULL)) {
        snap->pg_cb(snap->cb_ctx, status, snap->arg, NULL);
    } else if ((snap->kind == ODX_LINK_PEND_HELLO) && (snap->hl_cb != NULL)) {
        snap->hl_cb(snap->cb_ctx, status, NULL);
    } else if ((snap->kind == ODX_LINK_PEND_ENUM_GET) && (snap->en_done_cb != NULL)) {
        snap->en_done_cb(snap->cb_ctx, status, snap->arg, NULL, 0U, 0U);
    } else if (snap->br_done_cb != NULL) {
        snap->br_done_cb(snap->cb_ctx, status, 0U, snap->arg);
    }
}

void odx_link_cancel_pending_schema(odx_link_t *link, odx_status_t status) {
    if ((link == NULL) || (link->pending_schema_kind == ODX_LINK_PEND_NONE)) { return; }
    odx_link_schema_req_t snap;
    memset(&snap, 0, sizeof(snap));
    snap.kind = link->pending_schema_kind;
    snap.arg = link->pending_schema_arg;
    snap.pg_cb = link->on_param_get_done;
    snap.hl_cb = link->on_hello_done;
    snap.br_done_cb = link->on_browse_done;
    snap.en_done_cb = link->on_enum_done;
    snap.cb_ctx = link->pending_schema_ctx;
    uint32_t req_id = link->pending_schema_req_id;
    link->pending_schema_kind = ODX_LINK_PEND_NONE;
    link->pending_schema_req_id = 0U;
    link->on_param_get_done = NULL;
    link->on_hello_done = NULL;
    link->on_browse_item = NULL;
    link->on_browse_done = NULL;
    link->on_enum_item = NULL;
    link->on_enum_done = NULL;
    link->pending_schema_ctx = NULL;
    link->connect_pending = false;
    if (link->has_pipe && link->session.pending_req.active && (link->session.pending_req.req_id == req_id)) {
        link->session.pending_req.active = false;
    }
    odx_link_dispatch_cancel_cb(&snap, status);
}

static void odx_link_clear_dgram_rx_state(odx_dgram_rx_t *rx) {
    rx->has_seq = false;
    rx->last_seq = 0U;
    rx->seen_mask = 0ULL;
    rx->has_clock_offset = false;
    rx->base_offset_ms = 0U;
    rx->watchdog_reported = false;
    rx->frag_active = false;
    rx->frag_complete = false;
    rx->frag_group_id = 0U;
    rx->frag_schema_id = 0U;
    rx->frag_total_size = 0U;
    rx->frag_part_total = 0U;
    rx->frag_tick_ms = 0U;
    rx->frag_part_mask = 0ULL;
}

static void odx_link_clear_rx_caches(odx_link_t *link) {
    link->staged_param_valid = false;
    link->staged_cmd_valid = false;
    for (uint16_t i = 0U; i < link->rx_cache_count; ++i) {
        link->cfg.rx_cache[i].valid = false;
    }
    link->rx_cache_count = 0U;
    for (uint16_t i = 0U; i < link->entry_count; ++i) {
        if ((link->cfg.entries[i].flags & ODX_LINK_RX_BIND) != 0U) { link->cfg.entries[i].has_last_tx = false; }
    }
}

static void odx_link_clear_session_state(odx_link_t *link, odx_status_t abort_status) {
    memset(link->session.idemp_cache, 0, sizeof(link->session.idemp_cache));
    bool had_blob = link->session.blob_rx.active;
    uint16_t btype = link->session.blob_rx.blob_type;
    memset(&link->session.blob_rx, 0, sizeof(link->session.blob_rx));
    if (had_blob && (link->session.cfg.callbacks != NULL) && (link->session.cfg.callbacks->on_blob_abort != NULL)) {
        link->session.cfg.callbacks->on_blob_abort(link->session.cfg.app_ctx, btype, abort_status);
    }
    link->session.sbo_armed = false;
    link->session.sbo_token = 0ULL;
    link->session.pending_req.active = false;
    odx_link_clear_pending_events(link);
    odx_session_abort_txn(&link->session, abort_status);
    odx_link_xfer_abort_tx(link, abort_status);
}

static bool odx_link_clear_dgram_peer_if_mismatch(odx_link_t *link, uint16_t expected_node_id) {
    if (!link->dgram_rx.has_peer ||
        ((expected_node_id != ODX_NODE_ID_ANY) && (link->dgram_rx.peer_node_id == expected_node_id))) {
        return false;
    }
    link->dgram_rx.has_peer = false;
    link->dgram_rx.peer_node_id = 0U;
    link->dgram_rx.peer_boot_id = 0U;
    odx_link_clear_dgram_rx_state(&link->dgram_rx);
    return true;
}

static bool odx_link_clear_pipe_peer_if_mismatch(odx_link_t *link, uint16_t expected_node_id) {
    if (!link->has_pipe || !link->session.has_peer ||
        ((expected_node_id != ODX_NODE_ID_ANY) && (link->session.peer_node_id == expected_node_id))) {
        return false;
    }
    link->session.has_peer = false;
    link->session.peer_node_id = 0U;
    link->session.peer_boot_id = 0U;
    return true;
}

void odx_link_reset_peer_latch(odx_link_t *link, uint16_t expected_node_id) {
    bool dgram_cleared = odx_link_clear_dgram_peer_if_mismatch(link, expected_node_id);
    bool pipe_cleared = odx_link_clear_pipe_peer_if_mismatch(link, expected_node_id);
    if (dgram_cleared || pipe_cleared) {
        odx_link_clear_rx_caches(link);
        odx_link_cancel_pending_schema(link, ODX_ERR_BAD_NODE_ID);
    }
    if (pipe_cleared) {
        link->last_peer_dgram_lost = 0U;
        odx_link_clear_session_state(link, ODX_ERR_BAD_NODE_ID);
    }
}

void odx_link_sync_peer_latch(odx_link_t *link, bool from_dgram) {
    if ((link->cfg.expected_node_id != ODX_NODE_ID_ANY) || !link->has_pipe || link->unified_mode) { return; }
    if (from_dgram) {
        if (link->dgram_rx.has_peer && !link->session.has_peer) {
            link->session.has_peer = true;
            link->session.peer_node_id = link->dgram_rx.peer_node_id;
            link->session.peer_boot_id = link->dgram_rx.peer_boot_id;
        }
    } else if (link->session.has_peer && !link->dgram_rx.has_peer) {
        link->dgram_rx.has_peer = true;
        link->dgram_rx.peer_node_id = link->session.peer_node_id;
        link->dgram_rx.peer_boot_id = link->session.peer_boot_id;
    }
}

void odx_link_on_peer_reboot(void *ctx, uint16_t node_id, uint32_t old_boot_id, uint32_t new_boot_id) {
    odx_link_t *link = (odx_link_t *)ctx;
    if (link == NULL) { return; }
    odx_link_clear_rx_caches(link);
    link->dgram_rx.has_peer = true;
    link->dgram_rx.peer_node_id = node_id;
    link->dgram_rx.peer_boot_id = new_boot_id;
    odx_link_clear_dgram_rx_state(&link->dgram_rx);
    bool preserve_hello = (link->pending_schema_kind == ODX_LINK_PEND_HELLO);
    odx_session_pending_req_t saved_req = link->session.pending_req;
    if (!preserve_hello) { odx_link_cancel_pending_schema(link, ODX_ERR_BAD_BOOT_ID); }
    if (link->has_pipe) {
        link->session.has_peer = true;
        link->session.peer_node_id = node_id;
        link->session.peer_boot_id = new_boot_id;
        odx_link_clear_session_state(link, ODX_ERR_BAD_BOOT_ID);
        if (preserve_hello && saved_req.active && (saved_req.req_id == link->pending_schema_req_id)) {
            link->session.pending_req = saved_req;
        }
    }
    link->peer_reboot_seq++;
    odx_link_on_disconnect(link);
    if ((link->cfg.callbacks != NULL) && (link->cfg.callbacks->on_peer_reboot != NULL)) {
        link->cfg.callbacks->on_peer_reboot(link->cfg.app_ctx, node_id, old_boot_id, new_boot_id);
    }
}

void odx_link_on_comm_error(void *ctx, odx_status_t err, const odx_hdr_t *hdr) {
    odx_link_t *link = (odx_link_t *)ctx;
    if (link == NULL) { return; }
    if ((hdr != NULL) && (hdr->msg_type == ODX_MSG_SCHEMA_RESP) && ((hdr->flags & ODX_FLAG_IS_RESPONSE) != 0U) &&
        (link->pending_schema_kind != ODX_LINK_PEND_NONE) && (hdr->seq_or_req_id == link->pending_schema_req_id)) {
        odx_link_cancel_pending_schema(link, err);
    }
    if ((link->cfg.callbacks != NULL) && (link->cfg.callbacks->on_comm_error != NULL)) {
        link->cfg.callbacks->on_comm_error(link->cfg.app_ctx, err, hdr);
    }
}

void odx_link_write_batch_hdr(uint8_t *dst, uint16_t rec_sz, uint32_t tick_ms) {
    odx_le_write_u16(&dst[0], rec_sz);
    odx_le_write_u16(&dst[2], 1U);
    odx_le_write_u16(&dst[4], 0U);
    odx_le_write_u16(&dst[6], 0U);
    odx_le_write_u32(&dst[ODX_DGRAM_BATCH_HDR_SIZE], tick_ms);
}

odx_status_t odx_link_send_reliable_log_pipe(odx_link_t *link, odx_log_level_t level, uint32_t tick_ms, const char *msg,
                                             size_t len) {
    uint8_t buf[ODX_DGRAM_BATCH_HDR_SIZE + ODX_DGRAM_BATCH_REC_HDR_SIZE + 2U + ODX_LINK_LOG_MAX_TEXT];
    uint16_t rec_len =
        odx_link_fill_log_rec(&buf[ODX_DGRAM_BATCH_HDR_SIZE + ODX_DGRAM_BATCH_REC_HDR_SIZE], level, msg, len);
    odx_link_write_batch_hdr(buf, rec_len, tick_ms);
    uint32_t seq = link->unified_mode ? link->dgram_tx.seq_num : odx_session_alloc_req_id(&link->session);
    uint16_t total_pl = (uint16_t)(ODX_DGRAM_BATCH_HDR_SIZE + ODX_DGRAM_BATCH_REC_HDR_SIZE + rec_len);
    odx_status_t fst = odx_session_send_frame(&link->session, ODX_MSG_TELEMETRY_BATCH, ODX_FLAG_NONE, seq, tick_ms,
                                              ODX_LINK_SCHEMA_LOG, buf, total_pl);
    if ((fst == ODX_OK) && link->unified_mode) { link->dgram_tx.seq_num++; }
    return fst;
}
