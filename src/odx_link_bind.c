/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_link_internal.h"

#include <limits.h>
#include <string.h>

uint32_t odx_link_name_fnv1a32(const char *name) {
    if ((name == NULL) || (name[0] == '\0')) { return 0U; }
    size_t len = strlen(name);
    if (len >= ODX_LINK_REMOTE_NAME_MAX) { return 0U; }
    uint32_t h = 0x811C9DC5U;
    for (size_t i = 0U; i < len; ++i) {
        h ^= (uint32_t)(uint8_t)name[i];
        h *= 0x01000193U;
    }
    return (h == 0U) ? 1U : h;
}

uint64_t odx_link_fnv1a64(uint64_t h, const uint8_t *p, size_t n) {
    for (size_t j = 0U; j < n; ++j) {
        h ^= (uint64_t)p[j];
        h *= 0x100000001B3ULL;
    }
    return h;
}

uint16_t odx_link_name_id(const char *name) {
    uint32_t h = odx_link_name_fnv1a32(name);
    if (h == 0U) { return 0U; }
    uint16_t id = (uint16_t)(((h >> 15U) ^ h) & (uint32_t)ODX_LINK_MAX_USER_ID);
    return (id == 0U) ? 1U : id;
}

odx_status_t odx_link_copy_name(char dst[ODX_LINK_NAME_MAX], const char *src) {
    memset(dst, 0, ODX_LINK_NAME_MAX);
    if (src == NULL) { return ODX_OK; }
    size_t len = strlen(src);
    if (len >= ODX_LINK_NAME_MAX) { return ODX_ERR_INVALID_ARG; }
    if (len > 0U) { memcpy(dst, src, len + 1U); }
    return ODX_OK;
}

void odx_link_set_local_dgram_ep(odx_link_t *link, uint16_t ep) {
    if (link != NULL) { link->cfg.local_dgram_ep = ep; }
}

void odx_link_set_expected_node_id(odx_link_t *link, uint16_t expected_node_id) {
    if (link == NULL) { return; }
    link->cfg.expected_node_id = expected_node_id;
    link->dgram_rx.cfg.expected_node_id = expected_node_id;
    if (link->has_pipe) { link->session.cfg.expected_node_id = expected_node_id; }
    odx_link_reset_peer_latch(link, expected_node_id);
}

void odx_link_set_dst_node_id(odx_link_t *link, uint16_t dst_node_id) {
    if (link == NULL) { return; }
    link->dst_node_id = dst_node_id;
    odx_dgram_tx_set_dst_node_id(&link->dgram_tx, dst_node_id);
    if (link->has_pipe) { odx_session_set_dst_node_id(&link->session, dst_node_id); }
}

uint16_t odx_link_get_dst_node_id(const odx_link_t *link) { return (link != NULL) ? link->dst_node_id : 0U; }

static bool odx_link_peer_changed(const odx_link_t *link, uint16_t exp_id) {
    bool pipe_chg = link->has_pipe && link->session.has_peer && (link->session.peer_node_id != exp_id);
    bool dgram_chg = link->dgram_rx.has_peer && (link->dgram_rx.peer_node_id != exp_id);
    return pipe_chg || dgram_chg;
}

void odx_link_select_peer(odx_link_t *link, uint16_t peer_node_id) {
    if (link == NULL) { return; }
    if (link->has_dgram_tx && (link->dgram_tx.pending_rec_count > 0U) && (link->dst_node_id != peer_node_id)) {
        (void)odx_dgram_flush(&link->dgram_tx);
    }
    uint16_t exp_id = (peer_node_id == ODX_NODE_ID_BROADCAST) ? ODX_NODE_ID_ANY : peer_node_id;
    if (odx_link_peer_changed(link, exp_id)) {
        odx_link_on_disconnect(link);
        if (odx_link_transport_ready(link)) { link->circuit_tripped = false; }
    }
    odx_link_set_dst_node_id(link, peer_node_id);
    odx_link_set_expected_node_id(link, exp_id);
}

static bool odx_link_param_limits_ok(odx_val_type_t type, const odx_link_val_t *min_val,
                                     const odx_link_val_t *max_val) {
    return (type != ODX_VAL_BOOL) && (min_val != NULL) && (max_val != NULL) && (min_val->type == (uint8_t)type) &&
           (max_val->type == (uint8_t)type) && odx_link_val_is_finite(min_val) && odx_link_val_is_finite(max_val);
}

static bool odx_link_apply_param_limits(odx_link_entry_t *e, odx_val_type_t type, const odx_link_val_t *min_val,
                                        const odx_link_val_t *max_val, void *bound_ptr) {
    e->flags |= ODX_LINK_LIMITS;
    e->min_val = *min_val;
    e->max_val = *max_val;
    e->min_val.type = (uint8_t)type;
    e->max_val.type = (uint8_t)type;
    if (odx_link_check_limits(e, &e->max_val) != ODX_OK) { return false; }
    if (bound_ptr == NULL) { e->storage = e->min_val; }
    return true;
}

static odx_status_t odx_link_param_bind_precheck(odx_link_t *link, uint16_t id, odx_val_type_t type) {
    if ((link == NULL) || (id < ODX_LINK_MIN_USER_ID) || (id > ODX_LINK_MAX_USER_ID) ||
        !odx_link_val_type_valid((uint8_t)type)) {
        return ODX_ERR_INVALID_ARG;
    }
    if (link->entry_count >= link->cfg.entries_cap) { return ODX_ERR_BUFFER_TOO_SMALL; }
    return (odx_link_find_pub_entry_mut(link, id) != NULL) ? ODX_ERR_INVALID_ARG : ODX_OK;
}

odx_status_t odx_link_param_bind_val(odx_link_t *link, uint16_t id, const char *name, odx_val_type_t type,
                                     void *bound_ptr, bool has_limits, const odx_link_val_t *min_val,
                                     const odx_link_val_t *max_val, uint8_t flags) {
    odx_status_t pst = odx_link_param_bind_precheck(link, id, type);
    if (pst != ODX_OK) { return pst; }
    if (has_limits && !odx_link_param_limits_ok(type, min_val, max_val)) { return ODX_ERR_INVALID_ARG; }
    odx_link_entry_t *e = &link->cfg.entries[link->entry_count];
    memset(e, 0, sizeof(*e));
    if (odx_link_copy_name(e->name, name) != ODX_OK) {
        memset(e, 0, sizeof(*e));
        return ODX_ERR_INVALID_ARG;
    }
    e->id = id;
    e->kind = (uint8_t)ODX_LINK_KIND_PARAM;
    e->val_type = (uint8_t)type;
    e->flags = (uint8_t)((flags & (ODX_LINK_READ | ODX_LINK_WRITE | ODX_LINK_SBO | ODX_LINK_CRITICAL)));
    if ((e->flags & (ODX_LINK_READ | ODX_LINK_WRITE)) == 0U) { e->flags |= ODX_LINK_READ; }
    e->bound_ptr = bound_ptr;
    e->storage.type = (uint8_t)type;
    if (has_limits && !odx_link_apply_param_limits(e, type, min_val, max_val, bound_ptr)) {
        memset(e, 0, sizeof(*e));
        return ODX_ERR_INVALID_ARG;
    }
    link->entry_count++;
    link->pub_count++;
    return ODX_OK;
}

static bool odx_link_set_rx_name(odx_link_entry_t *e, const char *name) {
    if (name == NULL) { return true; }
    size_t nlen = strlen(name);
    if (nlen >= ODX_LINK_REMOTE_NAME_MAX) { return false; }
    if (nlen < ODX_LINK_NAME_MAX) { memcpy(e->name, name, nlen + 1U); }
    e->rx_name_hash = odx_link_name_fnv1a32(name);
    return true;
}

odx_status_t odx_link_stream_bind_val(odx_link_t *link, uint16_t id, const char *name, odx_val_type_t type,
                                      void *bound_ptr, uint32_t period_ms, bool rx_bind) {
    if (!rx_bind) { return odx_link_stream_bind_ex(link, id, name, period_ms, period_ms, ODX_RO, type, bound_ptr); }
    if ((link == NULL) || (id < ODX_LINK_MIN_USER_ID) || (id > ODX_LINK_MAX_USER_ID) ||
        !odx_link_val_type_valid((uint8_t)type)) {
        return ODX_ERR_INVALID_ARG;
    }
    if (odx_link_find_entry_mut(link, id, ODX_LINK_KIND_STREAM, true) != NULL) { return ODX_ERR_INVALID_ARG; }
    if (link->entry_count >= link->cfg.entries_cap) { return ODX_ERR_BUFFER_TOO_SMALL; }
    odx_link_entry_t *e = &link->cfg.entries[link->entry_count];
    memset(e, 0, sizeof(*e));
    if (!odx_link_set_rx_name(e, name)) {
        memset(e, 0, sizeof(*e));
        return ODX_ERR_INVALID_ARG;
    }
    e->id = id;
    e->kind = (uint8_t)ODX_LINK_KIND_STREAM;
    e->val_type = (uint8_t)type;
    e->flags = (uint8_t)ODX_LINK_RX_BIND;
    e->bound_ptr = bound_ptr;
    e->storage.type = (uint8_t)type;
    link->entry_count++;
    return ODX_OK;
}

odx_status_t odx_link_cmd_bind(odx_link_t *link, uint16_t id, const char *name, odx_cmd_fn_t fn, void *user_ctx,
                               uint8_t flags) {
    if ((link == NULL) || (id < ODX_LINK_MIN_USER_ID) || (id > ODX_LINK_MAX_USER_ID) || (fn == NULL)) {
        return ODX_ERR_INVALID_ARG;
    }
    if (odx_link_find_pub_entry_mut(link, id) != NULL) { return ODX_ERR_INVALID_ARG; }
    if (link->entry_count >= link->cfg.entries_cap) { return ODX_ERR_BUFFER_TOO_SMALL; }

    odx_link_entry_t *e = &link->cfg.entries[link->entry_count];
    memset(e, 0, sizeof(*e));
    if (odx_link_copy_name(e->name, name) != ODX_OK) {
        memset(e, 0, sizeof(*e));
        return ODX_ERR_INVALID_ARG;
    }
    e->id = id;
    e->kind = (uint8_t)ODX_LINK_KIND_CMD;
    e->val_type = (uint8_t)ODX_VAL_NONE;
    e->flags = (uint8_t)(ODX_LINK_WRITE | (flags & (ODX_LINK_SBO | ODX_LINK_CRITICAL)));
    e->cmd_fn = fn;
    e->cmd_ctx = user_ctx;
    link->entry_count++;
    link->pub_count++;
    return ODX_OK;
}

const odx_link_entry_t *odx_link_find_entry(const odx_link_t *link, uint16_t id, uint8_t kind) {
    if (link == NULL) { return NULL; }
    for (uint16_t i = 0U; i < link->entry_count; ++i) {
        const odx_link_entry_t *e = &link->cfg.entries[i];
        if ((e->id == id) && ((kind == 0U) || (e->kind == kind)) && ((e->flags & ODX_LINK_RX_BIND) == 0U)) { return e; }
    }
    return NULL;
}

static bool odx_link_enum_item_fits(uint8_t val_type, uint8_t bound_size, int64_t val) {
    odx_link_val_t box;
    memset(&box, 0, sizeof(box));
    box.type = val_type;
    if (val_type == (uint8_t)ODX_VAL_I32) {
        if ((val < INT32_MIN) || (val > INT32_MAX)) { return false; }
        box.v.i32 = (int32_t)val;
    } else if (val_type == (uint8_t)ODX_VAL_U32) {
        if ((val < 0) || ((uint64_t)val > UINT32_MAX)) { return false; }
        box.v.u32 = (uint32_t)val;
    } else if (val_type == (uint8_t)ODX_VAL_I64) {
        box.v.i64 = val;
    } else if (val_type == (uint8_t)ODX_VAL_U64) {
        if (val < 0) { return false; }
        box.v.u64 = (uint64_t)val;
    } else {
        return false;
    }
    return odx_link_check_bound_size_range(val_type, bound_size, &box) == ODX_OK;
}

static bool odx_link_box_enum_i64(uint8_t val_type, int64_t raw, odx_link_val_t *out) {
    memset(out, 0, sizeof(*out));
    out->type = val_type;
    if (val_type == (uint8_t)ODX_VAL_I32) {
        out->v.i32 = (int32_t)raw;
        return true;
    }
    if (val_type == (uint8_t)ODX_VAL_U32) {
        out->v.u32 = (uint32_t)raw;
        return true;
    }
    if (val_type == (uint8_t)ODX_VAL_I64) {
        out->v.i64 = raw;
        return true;
    }
    if (val_type == (uint8_t)ODX_VAL_U64) {
        out->v.u64 = (uint64_t)raw;
        return true;
    }
    return false;
}

static bool odx_link_validate_enum_item(uint8_t val_type, uint8_t bound_size, const odx_enum_desc_t *desc, uint8_t i) {
    if (desc->items[i].name == NULL) { return false; }
    size_t ilen = strlen(desc->items[i].name);
    if ((ilen == 0U) || (ilen >= (size_t)ODX_LINK_REMOTE_NAME_MAX) ||
        !odx_link_enum_item_fits(val_type, bound_size, desc->items[i].val)) {
        return false;
    }
    for (uint8_t k = 0U; k < i; ++k) {
        if ((desc->items[k].val == desc->items[i].val) || (strcmp(desc->items[k].name, desc->items[i].name) == 0)) {
            return false;
        }
    }
    return true;
}

static bool odx_link_enum_val_type_valid(uint8_t val_type) {
    return (val_type == (uint8_t)ODX_VAL_I32) || (val_type == (uint8_t)ODX_VAL_U32) ||
           (val_type == (uint8_t)ODX_VAL_I64) || (val_type == (uint8_t)ODX_VAL_U64);
}

static odx_status_t odx_link_validate_enum_desc(uint8_t val_type, uint8_t bound_size, const odx_enum_desc_t *desc) {
    if (!odx_link_enum_val_type_valid(val_type) || (desc->type_name == NULL) || (desc->items == NULL) ||
        (desc->count == 0U) || (desc->count > (uint8_t)ODX_ENUM_MAX_ITEMS)) {
        return ODX_ERR_INVALID_ARG;
    }
    size_t tlen = strlen(desc->type_name);
    if ((tlen == 0U) || (tlen >= (size_t)ODX_ENUM_NAME_MAX)) { return ODX_ERR_INVALID_ARG; }
    for (uint8_t i = 0U; i < desc->count; ++i) {
        if (!odx_link_validate_enum_item(val_type, bound_size, desc, i)) { return ODX_ERR_INVALID_ARG; }
    }
    return ODX_OK;
}

static bool odx_link_enum_desc_eq(const odx_enum_desc_t *a, const odx_enum_desc_t *b) {
    if (a == b) { return true; }
    if ((a->count != b->count) || (strcmp(a->type_name, b->type_name) != 0)) { return false; }
    for (uint8_t i = 0U; i < a->count; ++i) {
        if ((a->items[i].val != b->items[i].val) || (strcmp(a->items[i].name, b->items[i].name) != 0)) { return false; }
    }
    return true;
}

static size_t odx_link_cbor_uint_size(uint64_t u) {
    if (u <= 23ULL) { return 1U; }
    if (u <= 0xFFULL) { return 2U; }
    if (u <= 0xFFFFULL) { return 3U; }
    if (u <= 0xFFFFFFFFULL) { return 5U; }
    return 9U;
}

static size_t odx_link_cbor_int_size(int64_t v) {
    return (v >= 0) ? odx_link_cbor_uint_size((uint64_t)v) : odx_link_cbor_uint_size((uint64_t)(-(v + 1)));
}

static size_t odx_link_cbor_cstr_size(const char *s) {
    size_t n = strlen(s);
    return odx_link_cbor_uint_size((uint64_t)n) + n;
}

static size_t odx_link_enum_cbor_size(const odx_enum_desc_t *desc) {
    size_t sz =
        1U + 5U + odx_link_cbor_cstr_size(desc->type_name) + 6U + odx_link_cbor_uint_size((uint64_t)desc->count * 2ULL);
    for (uint8_t i = 0U; i < desc->count; ++i) {
        sz += odx_link_cbor_int_size(desc->items[i].val) + odx_link_cbor_cstr_size(desc->items[i].name);
    }
    return sz;
}

static bool odx_link_enum_id_used(const odx_link_t *link, const odx_link_entry_t *e, uint8_t cand) {
    for (uint16_t i = 0U; i < link->entry_count; ++i) {
        const odx_link_entry_t *other = &link->cfg.entries[i];
        if ((other != e) && ((other->flags & ODX_LINK_RX_BIND) == 0U) && (other->enum_id == cand)) { return true; }
    }
    return false;
}

static uint8_t odx_link_alloc_enum_id(const odx_link_t *link, const odx_link_entry_t *e, const odx_enum_desc_t *desc) {
    for (uint16_t i = 0U; i < link->entry_count; ++i) {
        const odx_link_entry_t *other = &link->cfg.entries[i];
        if ((other != e) && ((other->flags & ODX_LINK_RX_BIND) == 0U) && (other->enum_id != 0U) &&
            odx_link_enum_desc_eq(other->enum_desc, desc)) {
            return other->enum_id;
        }
    }
    for (uint16_t cand = 1U; cand <= (uint16_t)ODX_LINK_MAX_ENUM_TYPES; ++cand) {
        if (!odx_link_enum_id_used(link, e, (uint8_t)cand)) { return (uint8_t)cand; }
    }
    return 0U;
}

static bool odx_link_find_first_valid_enum(const odx_link_entry_t *e, const odx_enum_desc_t *desc,
                                           odx_link_val_t *out_val) {
    for (uint8_t k = 0U; k < desc->count; ++k) {
        odx_link_val_t cand;
        if (odx_link_box_enum_i64(e->val_type, desc->items[k].val, &cand) &&
            (odx_link_check_limits(e, &cand) == ODX_OK)) {
            *out_val = cand;
            return true;
        }
    }
    return false;
}

static odx_status_t odx_link_enum_precheck(const odx_link_entry_t *e, uint8_t bound_size) {
    if (((e->flags & ODX_LINK_RX_BIND) != 0U) ||
        ((e->kind != (uint8_t)ODX_LINK_KIND_PARAM) && (e->kind != (uint8_t)ODX_LINK_KIND_STREAM))) {
        return ODX_ERR_INVALID_ARG;
    }
    return odx_link_bound_size_valid(e->val_type, bound_size) ? ODX_OK : ODX_ERR_INVALID_ARG;
}

static void odx_link_sync_enum_storage(odx_link_entry_t *e, const odx_link_val_t *first_valid) {
    if ((e->kind == (uint8_t)ODX_LINK_KIND_PARAM) && (e->bound_ptr == NULL) && (e->atomic_rw == NULL) &&
        (odx_link_check_limits(e, &e->storage) != ODX_OK)) {
        e->storage = *first_valid;
    }
}

odx_status_t odx_link_attach_enum_entry(odx_link_t *link, odx_link_entry_t *e, const odx_enum_desc_t *desc,
                                        uint8_t bound_size) {
    if ((link == NULL) || (e == NULL)) { return ODX_ERR_INVALID_ARG; }
    odx_status_t pst = odx_link_enum_precheck(e, bound_size);
    if (pst != ODX_OK) { return pst; }
    if (desc == NULL) {
        e->bound_size = bound_size;
        e->enum_id = 0U;
        e->enum_desc = NULL;
        return ODX_OK;
    }
    odx_status_t vst = odx_link_validate_enum_desc(e->val_type, bound_size, desc);
    if (vst != ODX_OK) { return vst; }
    size_t max_pl = link->has_pipe ? (size_t)link->session.effective_max_payload : (size_t)ODX_MAX_PAYLOAD_1B_CRC;
    if (odx_link_enum_cbor_size(desc) > max_pl) { return ODX_ERR_MTU_EXCEEDED; }
    uint8_t assigned_id = odx_link_alloc_enum_id(link, e, desc);
    if (assigned_id == 0U) { return ODX_ERR_TOO_LARGE; }
    const uint8_t prev_bound_size = e->bound_size;
    const uint8_t prev_enum_id = e->enum_id;
    const odx_enum_desc_t *prev_enum_desc = e->enum_desc;
    e->bound_size = bound_size;
    e->enum_id = assigned_id;
    e->enum_desc = desc;

    odx_link_val_t first_valid;
    if (!odx_link_find_first_valid_enum(e, desc, &first_valid)) {
        e->bound_size = prev_bound_size;
        e->enum_id = prev_enum_id;
        e->enum_desc = prev_enum_desc;
        return ODX_ERR_INVALID_ARG;
    }
    odx_link_sync_enum_storage(e, &first_valid);
    return ODX_OK;
}

odx_status_t odx_link_set_enum(odx_link_t *link, uint16_t id, odx_link_kind_t kind, const odx_enum_desc_t *desc,
                               uint8_t bound_size) {
    if ((link == NULL) || ((kind != ODX_LINK_KIND_PARAM) && (kind != ODX_LINK_KIND_STREAM))) {
        return ODX_ERR_INVALID_ARG;
    }
    odx_link_entry_t *e = odx_link_find_entry_mut(link, id, (uint8_t)kind, false);
    if (e == NULL) { return ODX_ERR_SCHEMA_UNKNOWN; }
    return odx_link_attach_enum_entry(link, e, desc, bound_size);
}

odx_status_t odx_link_set_rx_bound_size(odx_link_t *link, uint16_t id, uint8_t bound_size) {
    if (link == NULL) { return ODX_ERR_INVALID_ARG; }
    odx_link_entry_t *e = odx_link_find_entry_mut(link, id, (uint8_t)ODX_LINK_KIND_STREAM, true);
    if (e == NULL) { return ODX_ERR_SCHEMA_UNKNOWN; }
    if (!odx_link_bound_size_valid(e->val_type, bound_size)) { return ODX_ERR_INVALID_ARG; }
    e->bound_size = bound_size;
    return ODX_OK;
}
