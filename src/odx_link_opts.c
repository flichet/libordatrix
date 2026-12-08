/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_link_internal.h"

#include <string.h>

static bool odx_link_entry_matches_name(const odx_link_entry_t *e, const char *name, bool rx_bind, uint32_t rx_hash) {
    if ((e->name[0] != '\0') && (strcmp(e->name, name) == 0)) { return true; }
    return rx_bind && (e->kind == (uint8_t)ODX_LINK_KIND_STREAM) && (e->name[0] == '\0') && (e->rx_name_hash != 0U) &&
           (e->rx_name_hash == rx_hash);
}

static bool odx_link_name_taken(const odx_link_t *link, const char *name, bool rx_bind) {
    uint32_t rx_hash = rx_bind ? odx_link_name_fnv1a32(name) : 0U;
    for (uint16_t i = 0U; i < link->entry_count; ++i) {
        const odx_link_entry_t *e = &link->cfg.entries[i];
        bool is_rx = (e->flags & ODX_LINK_RX_BIND) != 0U;
        if ((is_rx == rx_bind) && odx_link_entry_matches_name(e, name, rx_bind, rx_hash)) { return true; }
    }
    return false;
}

static odx_status_t odx_link_alloc_free_id(const odx_link_t *link, const char *name, bool rx_bind, uint16_t *out_id) {
    uint16_t id = odx_link_name_id(name);
    if (id == 0U) { return ODX_ERR_INVALID_ARG; }
    uint16_t start = id;
    for (;;) {
        bool clash =
            rx_bind ? (odx_link_find_entry_mut((odx_link_t *)link, id, (uint8_t)ODX_LINK_KIND_STREAM, true) != NULL)
                    : (odx_link_find_pub_entry_mut((odx_link_t *)link, id) != NULL);
        if (!clash) {
            *out_id = id;
            return ODX_OK;
        }
        id = (uint16_t)((id % (uint16_t)ODX_LINK_MAX_USER_ID) + 1U);
        if (id == start) { return ODX_ERR_BUFFER_TOO_SMALL; }
    }
}

odx_status_t odx_link_resolve_entry_id(const odx_link_t *link, const char *name, uint16_t explicit_id, bool rx_bind,
                                       uint16_t *out_id) {
    size_t max_len = rx_bind ? (size_t)ODX_LINK_REMOTE_NAME_MAX : (size_t)ODX_LINK_NAME_MAX;
    if ((name[0] == '\0') || (strlen(name) >= max_len)) { return ODX_ERR_INVALID_ARG; }
    if (odx_link_name_taken(link, name, rx_bind)) { return ODX_ERR_INVALID_ARG; }
    if (explicit_id != 0U) {
        *out_id = explicit_id;
        return ODX_OK;
    }
    return odx_link_alloc_free_id(link, name, rx_bind, out_id);
}

static uint16_t odx_link_find_entry_id(const odx_link_t *link, const char *name, uint8_t kind, bool rx_bind) {
    uint32_t rx_hash = (rx_bind && (kind == (uint8_t)ODX_LINK_KIND_STREAM)) ? odx_link_name_fnv1a32(name) : 0U;
    for (uint16_t i = 0U; i < link->entry_count; ++i) {
        const odx_link_entry_t *e = &link->cfg.entries[i];
        bool is_rx = (e->flags & ODX_LINK_RX_BIND) != 0U;
        if ((e->kind == kind) && (is_rx == rx_bind) && odx_link_entry_matches_name(e, name, rx_bind, rx_hash)) {
            return e->id;
        }
    }
    return odx_link_name_id(name);
}

static uint16_t odx_link_lookup_name_id(const odx_link_t *link, const char *name, uint8_t kind, bool rx_bind) {
    if ((link != NULL) && (name != NULL)) { return odx_link_find_entry_id(link, name, kind, rx_bind); }
    return odx_link_name_id(name);
}

static void odx_link_rollback_last_entry(odx_link_t *link) {
    link->entry_count--;
    link->pub_count--;
    memset(&link->cfg.entries[link->entry_count], 0, sizeof(odx_link_entry_t));
}

static odx_status_t odx_link_apply_unit_enum(odx_link_t *link, uint16_t id, uint8_t kind, const odx_enum_desc_t *edef,
                                             uint8_t bound_size, uint16_t unit_code, int8_t si_prefix) {
    if ((unit_code != ODX_UNIT_NONE) || (si_prefix != 0)) {
        odx_status_t ust = odx_link_set_kind_unit(link, id, (odx_link_kind_t)kind, unit_code, si_prefix);
        if (ust != ODX_OK) {
            odx_link_rollback_last_entry(link);
            return ust;
        }
    }
    if ((edef != NULL) || (bound_size != 0U)) {
        odx_link_entry_t *e = odx_link_find_entry_mut(link, id, kind, false);
        odx_status_t est = odx_link_attach_enum_entry(link, e, edef, bound_size);
        if (est != ODX_OK) {
            odx_link_rollback_last_entry(link);
            return est;
        }
    }
    return ODX_OK;
}

static bool odx_link_param_opts_valid(const odx_param_opts_t *opts) {
    return (opts == NULL) || !opts->read_only || (!opts->sbo && !opts->double_confirm);
}

static uint8_t odx_link_resolve_param_flags(const odx_param_opts_t *opts) {
    if (opts == NULL) { return (uint8_t)ODX_RW; }
    uint8_t flags = opts->flags;
    if ((flags & (ODX_LINK_READ | ODX_LINK_WRITE)) == 0U) {
        flags |= opts->read_only ? (uint8_t)ODX_RO : (uint8_t)ODX_RW;
    }
    if (opts->read_only) {
        flags = (uint8_t)((flags & (uint8_t)((~(uint32_t)ODX_LINK_WRITE) & 0xFFU)) | ODX_LINK_READ);
    }
    if (opts->sbo || opts->double_confirm) { flags |= (uint8_t)ODX_LINK_SBO; }
    return flags;
}

static odx_status_t odx_link_bind_param_with_opts(odx_link_t *link, uint16_t id, const char *name, odx_val_type_t type,
                                                  void *bound_ptr, const odx_param_opts_t *opts) {
    uint8_t flags = odx_link_resolve_param_flags(opts);
    bool has_limits = (opts != NULL) && opts->has_limits;
    odx_link_val_t lo;
    odx_link_val_t hi;
    if (has_limits) {
        lo = opts->min_val;
        hi = opts->max_val;
        lo.type = (uint8_t)type;
        hi.type = (uint8_t)type;
    } else {
        memset(&lo, 0, sizeof(lo));
        memset(&hi, 0, sizeof(hi));
    }
    return odx_link_param_bind_val(link, id, name, type, bound_ptr, has_limits, has_limits ? &lo : NULL,
                                   has_limits ? &hi : NULL, flags);
}

odx_status_t odx_link_param_add(odx_link_t *link, const char *name, odx_val_type_t type, void *bound_ptr,
                                const odx_param_opts_t *opts) {
    if ((link == NULL) || (name == NULL) || !odx_link_param_opts_valid(opts)) { return ODX_ERR_INVALID_ARG; }
    uint16_t id = 0U;
    odx_status_t st = odx_link_resolve_entry_id(link, name, (opts != NULL) ? opts->id : 0U, false, &id);
    if (st != ODX_OK) { return st; }
    st = odx_link_bind_param_with_opts(link, id, name, type, bound_ptr, opts);
    if ((st != ODX_OK) || (opts == NULL)) { return st; }
    return odx_link_apply_unit_enum(link, id, (uint8_t)ODX_LINK_KIND_PARAM, opts->enum_def, opts->bound_size,
                                    opts->unit_code, opts->si_prefix);
}

static odx_status_t odx_link_bind_stream_with_opts(odx_link_t *link, uint16_t id, const char *name, odx_val_type_t type,
                                                   void *bound_ptr, const odx_stream_opts_t *opts) {
    uint32_t period_ms = (opts != NULL) ? opts->period_ms : 0U;
    uint32_t min_period_ms = (opts != NULL) ? ((opts->min_period_ms > 0U) ? opts->min_period_ms : opts->period_ms) : 0U;
    uint8_t flags = (opts != NULL) ? opts->flags : (uint8_t)ODX_RO;
    if ((opts != NULL) && (opts->qos == ODX_QOS_RELIABLE)) { flags |= (uint8_t)ODX_LINK_RELIABLE; }
    return odx_link_stream_bind_ex(link, id, name, period_ms, min_period_ms, flags, type, bound_ptr);
}

odx_status_t odx_link_stream_add(odx_link_t *link, const char *name, odx_val_type_t type, void *bound_ptr,
                                 const odx_stream_opts_t *opts) {
    if ((link == NULL) || (name == NULL)) { return ODX_ERR_INVALID_ARG; }
    uint16_t id = 0U;
    odx_status_t st = odx_link_resolve_entry_id(link, name, (opts != NULL) ? opts->id : 0U, false, &id);
    if (st != ODX_OK) { return st; }
    st = odx_link_bind_stream_with_opts(link, id, name, type, bound_ptr, opts);
    if ((st != ODX_OK) || (opts == NULL)) { return st; }
    if ((opts->deadband != 0.0) || (opts->heartbeat_ms > 0U)) {
        odx_status_t dst = odx_link_stream_set_deadband(link, id, opts->deadband, opts->heartbeat_ms);
        if (dst != ODX_OK) {
            odx_link_rollback_last_entry(link);
            return dst;
        }
    }
    return odx_link_apply_unit_enum(link, id, (uint8_t)ODX_LINK_KIND_STREAM, opts->enum_def, opts->bound_size,
                                    opts->unit_code, opts->si_prefix);
}

odx_status_t odx_link_stream_rx_add(odx_link_t *link, const char *name, odx_val_type_t type, void *bound_ptr,
                                    uint16_t explicit_id) {
    return odx_link_stream_rx_add_sized(link, name, type, bound_ptr, explicit_id, 0U);
}

odx_status_t odx_link_stream_rx_add_sized(odx_link_t *link, const char *name, odx_val_type_t type, void *bound_ptr,
                                          uint16_t explicit_id, uint8_t bound_size) {
    if ((link == NULL) || (name == NULL) || !odx_link_bound_size_valid((uint8_t)type, bound_size)) {
        return ODX_ERR_INVALID_ARG;
    }
    uint16_t id = 0U;
    odx_status_t st = odx_link_resolve_entry_id(link, name, explicit_id, true, &id);
    if (st != ODX_OK) { return st; }
    st = odx_link_stream_bind_val(link, id, name, type, bound_ptr, 0U, true);
    if ((st == ODX_OK) && (bound_size != 0U)) { link->cfg.entries[link->entry_count - 1U].bound_size = bound_size; }
    return st;
}

odx_status_t odx_link_cmd_add(odx_link_t *link, const char *name, odx_cmd_fn_t fn, void *user_ctx,
                              const odx_cmd_opts_t *opts) {
    if ((link == NULL) || (name == NULL)) { return ODX_ERR_INVALID_ARG; }
    uint16_t req_id = (opts != NULL) ? opts->id : 0U;
    uint16_t id = 0U;
    odx_status_t st = odx_link_resolve_entry_id(link, name, req_id, false, &id);
    if (st != ODX_OK) { return st; }
    uint8_t flags = (opts != NULL) ? opts->flags : (uint8_t)ODX_RW;
    if ((opts != NULL) && (opts->sbo || opts->double_confirm)) { flags |= (uint8_t)ODX_LINK_SBO; }
    return odx_link_cmd_bind(link, id, name, fn, user_ctx, flags);
}

static uint32_t odx_link_opts_now_ms(const odx_link_t *link) { return odx_link_now_ms(link); }

static void odx_link_auto_sbo_done(void *ctx, const odx_cmd_result_t *res) {
    odx_link_t *link = (odx_link_t *)ctx;
    odx_cmd_done_fn_t user_cb = link->auto_sbo_user_cb;
    void *user_ctx = link->auto_sbo_user_ctx;
    uint16_t cmd_id = link->auto_sbo_cmd_id;
    uint32_t started_ms = link->auto_sbo_started_ms;
    uint32_t budget_ms = link->auto_sbo_timeout_ms;
    uint16_t plen = link->auto_sbo_payload_len;
    link->auto_sbo_active = false;
    link->auto_sbo_user_cb = NULL;
    link->auto_sbo_user_ctx = NULL;
    if ((res->status == ODX_ERR_SBO_NOT_ARMED) && (res->nack_reason == ODX_NACK_SBO_NOT_ARMED)) {
        uint32_t elapsed = odx_link_opts_now_ms(link) - started_ms;
        uint32_t rem = (budget_ms > elapsed) ? (budget_ms - elapsed) : 1U;
        odx_status_t st = odx_session_exec_sbo(&link->session, cmd_id, (plen > 0U) ? link->auto_sbo_payload : NULL,
                                               plen, rem, user_cb, user_ctx, NULL);
        if (st == ODX_OK) { return; }
        if (user_cb != NULL) {
            odx_cmd_result_t fail = *res;
            fail.status = st;
            user_cb(user_ctx, &fail);
        }
        return;
    }
    if (user_cb != NULL) { user_cb(user_ctx, res); }
}

static odx_status_t odx_link_exec_auto_sbo(odx_link_t *link, uint16_t cmd_id, const uint8_t *payload, uint16_t plen,
                                           uint32_t timeout_ms, odx_cmd_done_fn_t done_cb, void *user_ctx) {
    if ((link == NULL) || !link->has_pipe) { return ODX_ERR_INVALID_ARG; }
    if (link->auto_sbo_active || odx_session_txn_busy(&link->session)) { return ODX_ERR_TX_BUSY; }
    link->auto_sbo_cmd_id = cmd_id;
    link->auto_sbo_started_ms = odx_link_opts_now_ms(link);
    link->auto_sbo_timeout_ms = (timeout_ms > 0U) ? timeout_ms : link->cfg.pipe_req_timeout_ms;
    link->auto_sbo_payload_len = plen;
    if (plen > 0U) { memcpy(link->auto_sbo_payload, payload, plen); }
    link->auto_sbo_user_cb = done_cb;
    link->auto_sbo_user_ctx = user_ctx;
    link->auto_sbo_active = true;
    odx_status_t st = odx_session_exec(&link->session, cmd_id, (plen > 0U) ? link->auto_sbo_payload : NULL, plen,
                                       timeout_ms, &odx_link_auto_sbo_done, link, NULL);
    if (st != ODX_OK) {
        link->auto_sbo_active = false;
        link->auto_sbo_user_cb = NULL;
        link->auto_sbo_user_ctx = NULL;
    }
    return st;
}

odx_status_t odx_link_param_set_name_sbo(odx_link_t *link, const char *name, const odx_link_val_t *val, int8_t sbo_mode,
                                         uint32_t timeout_ms, odx_cmd_done_fn_t done_cb, void *user_ctx) {
    uint16_t id = odx_link_lookup_name_id(link, name, (uint8_t)ODX_LINK_KIND_PARAM, false);
    if (id == 0U) { return ODX_ERR_INVALID_ARG; }
    if (sbo_mode >= 0) { return odx_link_param_set_val(link, id, val, (sbo_mode > 0), timeout_ms, done_cb, user_ctx); }
    if ((link == NULL) || !link->has_pipe || (val == NULL) || !odx_link_val_type_valid(val->type)) {
        return ODX_ERR_INVALID_ARG;
    }
    if (!odx_link_val_is_finite(val)) { return ODX_ERR_NOT_FINITE; }
    const odx_link_entry_t *local = odx_link_find_entry(link, id, (uint8_t)ODX_LINK_KIND_PARAM);
    if ((local != NULL) && ((local->flags & ODX_LINK_SBO) != 0U)) {
        return odx_link_param_set_val(link, id, val, true, timeout_ms, done_cb, user_ctx);
    }
    uint8_t cbor[32];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 2U);
    (void)odx_cbor_enc_cstr(&enc, "id");
    (void)odx_cbor_enc_uint(&enc, id);
    (void)odx_cbor_enc_cstr(&enc, "val");
    (void)odx_link_enc_cbor_val(&enc, val);
    return odx_link_exec_auto_sbo(link, ODX_LINK_SYS_PARAM_WRITE, cbor, (uint16_t)odx_cbor_enc_size(&enc), timeout_ms,
                                  done_cb, user_ctx);
}

odx_status_t odx_link_param_set_name(odx_link_t *link, const char *name, const odx_link_val_t *val, bool use_sbo,
                                     uint32_t timeout_ms, odx_cmd_done_fn_t done_cb, void *user_ctx) {
    return odx_link_param_set_name_sbo(link, name, val, use_sbo ? 1 : 0, timeout_ms, done_cb, user_ctx);
}

odx_status_t odx_link_param_get_name(odx_link_t *link, const char *name, uint32_t timeout_ms,
                                     odx_link_param_get_fn_t cb, void *user_ctx) {
    uint16_t id = odx_link_lookup_name_id(link, name, (uint8_t)ODX_LINK_KIND_PARAM, false);
    if (id == 0U) { return ODX_ERR_INVALID_ARG; }
    return odx_link_param_get_async(link, id, timeout_ms, cb, user_ctx);
}

odx_status_t odx_link_cmd_send_name_sbo(odx_link_t *link, const char *name, int64_t arg, int8_t sbo_mode,
                                        uint32_t timeout_ms, odx_cmd_done_fn_t done_cb, void *user_ctx) {
    uint16_t id = odx_link_lookup_name_id(link, name, (uint8_t)ODX_LINK_KIND_CMD, false);
    if (id == 0U) { return ODX_ERR_INVALID_ARG; }
    if (sbo_mode >= 0) { return odx_link_cmd_send(link, id, arg, (sbo_mode > 0), timeout_ms, done_cb, user_ctx); }
    const odx_link_entry_t *local = odx_link_find_entry(link, id, (uint8_t)ODX_LINK_KIND_CMD);
    if ((local != NULL) && ((local->flags & ODX_LINK_SBO) != 0U)) {
        return odx_link_cmd_send(link, id, arg, true, timeout_ms, done_cb, user_ctx);
    }
    uint8_t cbor[24];
    uint16_t clen = 0U;
    if (arg != 0) {
        odx_cbor_enc_t enc;
        odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
        (void)odx_cbor_enc_map(&enc, 1U);
        (void)odx_cbor_enc_cstr(&enc, "arg");
        (void)odx_cbor_enc_int(&enc, arg);
        clen = (uint16_t)odx_cbor_enc_size(&enc);
    }
    return odx_link_exec_auto_sbo(link, id, (clen > 0U) ? cbor : NULL, clen, timeout_ms, done_cb, user_ctx);
}

odx_status_t odx_link_cmd_send_name(odx_link_t *link, const char *name, int64_t arg, bool use_sbo, uint32_t timeout_ms,
                                    odx_cmd_done_fn_t done_cb, void *user_ctx) {
    return odx_link_cmd_send_name_sbo(link, name, arg, use_sbo ? 1 : 0, timeout_ms, done_cb, user_ctx);
}

odx_status_t odx_link_stream_push_name(odx_link_t *link, const char *name, const odx_link_val_t *val, uint32_t tick_ms,
                                       odx_qos_t qos) {
    uint16_t id = odx_link_lookup_name_id(link, name, (uint8_t)ODX_LINK_KIND_STREAM, false);
    if ((id == 0U) || (val == NULL)) { return ODX_ERR_INVALID_ARG; }
    const odx_link_entry_t *e = odx_link_find_entry(link, id, (uint8_t)ODX_LINK_KIND_STREAM);
    if ((e != NULL) && (e->val_type != val->type)) {
        odx_link_val_t conv;
        odx_status_t st = odx_link_val_convert(val, e->val_type, &conv);
        if (st != ODX_OK) { return st; }
        return odx_link_stream_val_qos(link, id, &conv, tick_ms, qos);
    }
    return odx_link_stream_val_qos(link, id, val, tick_ms, qos);
}

odx_status_t odx_link_push_auto_name(odx_link_t *link, const char *name, const odx_link_val_t *val) {
    if ((link == NULL) || (name == NULL) || (val == NULL)) { return ODX_ERR_INVALID_ARG; }
    uint16_t id = odx_link_lookup_name_id(link, name, (uint8_t)ODX_LINK_KIND_STREAM, false);
    if (id == 0U) { return ODX_ERR_INVALID_ARG; }
    const odx_link_entry_t *e = odx_link_find_entry(link, id, (uint8_t)ODX_LINK_KIND_STREAM);
    odx_qos_t qos = ((e != NULL) && ((e->flags & ODX_LINK_RELIABLE) != 0U)) ? ODX_QOS_RELIABLE : ODX_QOS_BEST_EFFORT;
    return odx_link_stream_push_name(link, name, val, odx_link_now_ms(link), qos);
}

odx_status_t odx_link_stream_last_name(const odx_link_t *link, const char *name, odx_link_val_t *out_val,
                                       uint32_t *out_tick_ms) {
    uint16_t id = odx_link_lookup_name_id(link, name, (uint8_t)ODX_LINK_KIND_STREAM, true);
    if (id == 0U) { return ODX_ERR_INVALID_ARG; }
    return odx_link_stream_last_val(link, id, out_val, out_tick_ms);
}

static bool odx_link_mode_bits(odx_mode_flags_t flags, uint16_t *out_bits) {
    if (flags == 0U) {
        *out_bits = 0U;
        return true;
    }
    if (((flags & 0x8000U) == 0U) || ((flags & (odx_mode_flags_t)((~0x803FU) & 0xFFFFU)) != 0U) || (flags == 0x8000U)) {
        return false;
    }
    *out_bits = (uint16_t)(flags & 0x3FU);
    return true;
}

static odx_status_t odx_link_mode_to_param_flags(odx_mode_flags_t flags, uint8_t *out_flags) {
    uint16_t bits = 0U;
    if (!odx_link_mode_bits(flags, &bits)) { return ODX_ERR_INVALID_ARG; }
    if ((bits & 0x31U) != 0U) { return ODX_ERR_INVALID_ARG; }
    if (((bits & 0x02U) != 0U) && ((bits & 0x04U) != 0U)) { return ODX_ERR_INVALID_ARG; }
    if (((bits & 0x04U) != 0U) && ((bits & 0x08U) != 0U)) { return ODX_ERR_INVALID_ARG; }
    uint8_t lf = ((bits & 0x04U) != 0U) ? (uint8_t)ODX_RO : (uint8_t)ODX_RW;
    if ((bits & 0x08U) != 0U) { lf |= (uint8_t)ODX_LINK_SBO; }
    *out_flags = lf;
    return ODX_OK;
}

odx_status_t odx_link_mode_to_rw_flags(odx_mode_flags_t flags, uint8_t *out_flags) {
    uint8_t lf = 0U;
    odx_status_t st = odx_link_mode_to_param_flags(flags, &lf);
    if ((st != ODX_OK) || ((lf & (uint8_t)ODX_LINK_SBO) != 0U)) { return ODX_ERR_INVALID_ARG; }
    *out_flags = lf;
    return ODX_OK;
}

static odx_status_t odx_link_mode_to_stream_flags(odx_mode_flags_t flags, uint8_t *out_flags, odx_qos_t *out_qos) {
    uint16_t bits = 0U;
    if (!odx_link_mode_bits(flags, &bits)) { return ODX_ERR_INVALID_ARG; }
    if ((bits & 0x08U) != 0U) { return ODX_ERR_INVALID_ARG; }
    if (((bits & 0x02U) != 0U) && ((bits & 0x04U) != 0U)) { return ODX_ERR_INVALID_ARG; }
    if (((bits & 0x10U) != 0U) && ((bits & 0x04U) != 0U)) { return ODX_ERR_INVALID_ARG; }
    uint8_t lf = ((bits & 0x12U) != 0U) ? (uint8_t)ODX_RW : (uint8_t)ODX_RO;
    if ((bits & 0x20U) != 0U) { lf |= (uint8_t)ODX_LINK_CRITICAL; }
    *out_qos = ((bits & 0x01U) != 0U) ? ODX_QOS_RELIABLE : ODX_QOS_BEST_EFFORT;
    *out_flags = lf;
    return ODX_OK;
}

odx_status_t odx_link_param_flat(odx_link_t *link, const char *name, odx_val_type_t type, void *bound_ptr,
                                 uint8_t bound_size, odx_mode_flags_t flags) {
    return odx_link_param_enum_flat(link, name, type, bound_ptr, NULL, bound_size, flags);
}

odx_status_t odx_link_param_range_val(odx_link_t *link, const char *name, odx_val_type_t type, void *bound_ptr,
                                      uint8_t bound_size, const odx_link_val_t *min_v, const odx_link_val_t *max_v,
                                      odx_mode_flags_t flags) {
    if ((min_v == NULL) || (max_v == NULL)) { return ODX_ERR_INVALID_ARG; }
    uint8_t lf = 0U;
    odx_status_t fst = odx_link_mode_to_param_flags(flags, &lf);
    if (fst != ODX_OK) { return fst; }
    odx_param_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.flags = lf;
    opts.read_only = (lf == (uint8_t)ODX_RO);
    opts.sbo = (lf & (uint8_t)ODX_LINK_SBO) != 0U;
    opts.has_limits = true;
    opts.min_val = *min_v;
    opts.max_val = *max_v;
    opts.bound_size = bound_size;
    return odx_link_param_add(link, name, type, bound_ptr, &opts);
}

odx_status_t odx_link_param_enum_flat(odx_link_t *link, const char *name, odx_val_type_t type, void *bound_ptr,
                                      const odx_enum_desc_t *desc, uint8_t bound_size, odx_mode_flags_t flags) {
    uint8_t lf = 0U;
    odx_status_t fst = odx_link_mode_to_param_flags(flags, &lf);
    if (fst != ODX_OK) { return fst; }
    odx_param_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.flags = lf;
    opts.read_only = (lf == (uint8_t)ODX_RO);
    opts.sbo = (lf & (uint8_t)ODX_LINK_SBO) != 0U;
    opts.enum_def = desc;
    opts.bound_size = bound_size;
    return odx_link_param_add(link, name, type, bound_ptr, &opts);
}

odx_status_t odx_link_stream_flat(odx_link_t *link, const char *name, odx_val_type_t type, void *bound_ptr,
                                  uint8_t bound_size, uint32_t period_ms, odx_mode_flags_t flags) {
    return odx_link_stream_enum_flat(link, name, type, bound_ptr, NULL, bound_size, period_ms, flags);
}

odx_status_t odx_link_stream_enum_flat(odx_link_t *link, const char *name, odx_val_type_t type, void *bound_ptr,
                                       const odx_enum_desc_t *desc, uint8_t bound_size, uint32_t period_ms,
                                       odx_mode_flags_t flags) {
    uint8_t lf = 0U;
    odx_qos_t qos = ODX_QOS_BEST_EFFORT;
    odx_status_t fst = odx_link_mode_to_stream_flags(flags, &lf, &qos);
    if (fst != ODX_OK) { return fst; }
    odx_stream_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.period_ms = period_ms;
    opts.flags = lf;
    opts.qos = qos;
    opts.enum_def = desc;
    opts.bound_size = bound_size;
    return odx_link_stream_add(link, name, type, bound_ptr, &opts);
}

odx_status_t odx_cmd(odx_link_t *link, const char *name, odx_cmd_fn_t fn, void *user_ctx, odx_mode_flags_t flags) {
    uint16_t bits = 0U;
    if (!odx_link_mode_bits(flags, &bits) || ((bits & 0x37U) != 0U)) { return ODX_ERR_INVALID_ARG; }
    odx_cmd_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.sbo = (bits & 0x08U) != 0U;
    opts.double_confirm = opts.sbo;
    opts.flags = opts.sbo ? (uint8_t)ODX_ACCESS_RW_SBO : (uint8_t)ODX_ACCESS_RW;
    return odx_link_cmd_add(link, name, fn, user_ctx, &opts);
}
