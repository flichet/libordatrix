/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_link_internal.h"
#include "ordatrix/odx_endian.h"

#include <string.h>

odx_link_entry_t *odx_link_find_entry_mut(odx_link_t *link, uint16_t id, uint8_t kind, bool rx_bind) {
    for (uint16_t i = 0U; i < link->entry_count; ++i) {
        odx_link_entry_t *e = &link->cfg.entries[i];
        bool is_rx = (e->flags & ODX_LINK_RX_BIND) != 0U;
        if ((e->id == id) && (e->kind == kind) && (is_rx == rx_bind)) { return e; }
    }
    return NULL;
}

odx_link_entry_t *odx_link_find_pub_entry_mut(odx_link_t *link, uint16_t id) {
    for (uint16_t i = 0U; i < link->entry_count; ++i) {
        odx_link_entry_t *e = &link->cfg.entries[i];
        if ((e->id == id) && ((e->flags & ODX_LINK_RX_BIND) == 0U)) { return e; }
    }
    return NULL;
}

static odx_status_t odx_enc_kv_u64(odx_cbor_enc_t *enc, const char *key, uint64_t val) {
    odx_status_t st = odx_cbor_enc_cstr(enc, key);
    return (st == ODX_OK) ? odx_cbor_enc_uint(enc, val) : st;
}

static odx_status_t odx_enc_kv_val(odx_cbor_enc_t *enc, const char *key, const odx_link_val_t *val) {
    odx_status_t st = odx_cbor_enc_cstr(enc, key);
    return (st == ODX_OK) ? odx_link_enc_cbor_val(enc, val) : st;
}

static odx_status_t odx_link_encode_item_unit_enum(const odx_link_entry_t *e, odx_cbor_enc_t *enc, odx_status_t st) {
    if ((st == ODX_OK) && (e->unit_code != ODX_UNIT_NONE)) { st = odx_enc_kv_u64(enc, "u", e->unit_code); }
    if ((st == ODX_OK) && (e->si_prefix != 0)) {
        st = odx_cbor_enc_cstr(enc, "p");
        if (st == ODX_OK) { st = odx_cbor_enc_int(enc, e->si_prefix); }
    }
    if ((st == ODX_OK) && (e->enum_id != 0U)) { st = odx_enc_kv_u64(enc, "e", e->enum_id); }
    return st;
}

static odx_status_t odx_link_encode_item_opt(const odx_link_entry_t *e, odx_cbor_enc_t *enc, bool has_val,
                                             const odx_link_val_t *cur_val) {
    odx_status_t st = ODX_OK;
    if ((e->flags & ODX_LINK_LIMITS) != 0U) {
        st = odx_enc_kv_val(enc, "min", &e->min_val);
        if (st == ODX_OK) { st = odx_enc_kv_val(enc, "max", &e->max_val); }
    }
    if ((st == ODX_OK) && has_val) { st = odx_enc_kv_val(enc, "val", cur_val); }
    return odx_link_encode_item_unit_enum(e, enc, st);
}

static odx_status_t odx_link_encode_item_core(const odx_link_entry_t *e, odx_cbor_enc_t *enc, size_t pairs,
                                              bool is_stream) {
    odx_status_t st = odx_cbor_enc_map(enc, pairs);
    if (st == ODX_OK) { st = odx_enc_kv_u64(enc, "id", e->id); }
    if (st == ODX_OK) { st = odx_enc_kv_u64(enc, "kind", e->kind); }
    if (st == ODX_OK) { st = odx_enc_kv_u64(enc, "type", e->val_type); }
    if (st == ODX_OK) { st = odx_enc_kv_u64(enc, "flags", e->flags); }
    if (st == ODX_OK) { st = odx_enc_kv_u64(enc, "period", e->period_ms); }
    if ((st == ODX_OK) && is_stream) { st = odx_enc_kv_u64(enc, "min_period", e->min_period_ms); }
    if (st == ODX_OK) { st = odx_cbor_enc_cstr(enc, "name"); }
    if (st == ODX_OK) { st = odx_cbor_enc_cstr(enc, e->name); }
    return st;
}

static odx_status_t odx_link_encode_item(const odx_link_entry_t *e, uint8_t *buf, size_t cap, size_t *out_len) {
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, buf, cap);
    odx_link_val_t cur_val;
    bool has_val = (e->kind == (uint8_t)ODX_LINK_KIND_PARAM) && ((e->flags & ODX_LINK_READ) != 0U) &&
                   (odx_link_read_entry_val(e, &cur_val) == ODX_OK);
    bool is_stream = (e->kind == (uint8_t)ODX_LINK_KIND_STREAM);
    size_t pairs = 6U + (size_t)is_stream + (((e->flags & ODX_LINK_LIMITS) != 0U) ? 2U : 0U) + (size_t)has_val +
                   (size_t)(e->unit_code != ODX_UNIT_NONE) + (size_t)(e->si_prefix != 0) + (size_t)(e->enum_id != 0U);
    odx_status_t st = odx_link_encode_item_core(e, &enc, pairs, is_stream);
    if (st == ODX_OK) { st = odx_link_encode_item_opt(e, &enc, has_val, &cur_val); }
    if (st == ODX_OK) { *out_len = odx_cbor_enc_size(&enc); }
    return st;
}

static odx_status_t odx_link_encode_browse_page(odx_link_t *link, uint16_t cursor, uint8_t *out, uint16_t *out_len) {
    uint16_t max_budget = *out_len;
    if (max_budget < 28U) { return ODX_ERR_BUFFER_TOO_SMALL; }

    size_t items_off = 28U;
    size_t items_bytes = 0U;
    uint16_t items_cnt = 0U;
    uint16_t seen_pub = 0U;
    uint16_t next_cursor = (cursor <= link->pub_count) ? cursor : link->pub_count;

    for (uint16_t i = 0U; i < link->entry_count; ++i) {
        const odx_link_entry_t *e = &link->cfg.entries[i];
        if ((e->flags & ODX_LINK_RX_BIND) != 0U) { continue; }
        if (seen_pub < cursor) {
            seen_pub++;
            continue;
        }
        size_t rem_cap = (size_t)max_budget - items_off - items_bytes;
        size_t item_len = 0U;
        if (odx_link_encode_item(e, out + items_off + items_bytes, rem_cap, &item_len) != ODX_OK) { break; }
        items_bytes += item_len;
        items_cnt++;
        next_cursor = (uint16_t)(cursor + items_cnt);
        seen_pub++;
    }
    if ((items_cnt == 0U) && (cursor < link->pub_count)) { return ODX_ERR_BUFFER_TOO_SMALL; }

    uint8_t hdr_buf[32];
    odx_cbor_enc_t henc;
    odx_cbor_enc_init(&henc, hdr_buf, sizeof(hdr_buf));
    (void)odx_cbor_enc_map(&henc, 3U);
    (void)odx_cbor_enc_cstr(&henc, "total");
    (void)odx_cbor_enc_uint(&henc, link->pub_count);
    (void)odx_cbor_enc_cstr(&henc, "next");
    (void)odx_cbor_enc_uint(&henc, next_cursor);
    (void)odx_cbor_enc_cstr(&henc, "items");
    (void)odx_cbor_enc_array(&henc, items_cnt);
    size_t hdr_len = odx_cbor_enc_size(&henc);
    if (items_bytes > 0U) { memmove(out + hdr_len, out + items_off, items_bytes); }
    memcpy(out, hdr_buf, hdr_len);
    *out_len = (uint16_t)(hdr_len + items_bytes);
    return ODX_OK;
}

static const odx_enum_desc_t *odx_link_find_enum_desc(const odx_link_t *link, uint16_t enum_id) {
    for (uint16_t i = 0U; i < link->entry_count; ++i) {
        const odx_link_entry_t *e = &link->cfg.entries[i];
        if (((e->flags & ODX_LINK_RX_BIND) == 0U) && (e->enum_id == (uint8_t)enum_id) && (e->enum_desc != NULL)) {
            return e->enum_desc;
        }
    }
    return NULL;
}

static odx_status_t odx_link_encode_enum_items(odx_cbor_enc_t *enc, const odx_enum_desc_t *desc) {
    odx_status_t st = odx_cbor_enc_array(enc, (size_t)desc->count * 2U);
    for (uint8_t i = 0U; (st == ODX_OK) && (i < desc->count); ++i) {
        st = odx_cbor_enc_int(enc, desc->items[i].val);
        if (st == ODX_OK) { st = odx_cbor_enc_cstr(enc, desc->items[i].name); }
    }
    return st;
}

static odx_status_t odx_link_encode_enum_schema(const odx_link_t *link, uint16_t enum_id, uint8_t *out,
                                                uint16_t *out_len) {
    if ((enum_id == 0U) || (enum_id > (uint16_t)ODX_LINK_MAX_ENUM_TYPES)) { return ODX_ERR_SCHEMA_UNKNOWN; }
    const odx_enum_desc_t *desc = odx_link_find_enum_desc(link, enum_id);
    if (desc == NULL) { return ODX_ERR_SCHEMA_UNKNOWN; }
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, out, *out_len);
    odx_status_t st = odx_cbor_enc_map(&enc, 2U);
    if (st == ODX_OK) { st = odx_cbor_enc_cstr(&enc, "name"); }
    if (st == ODX_OK) { st = odx_cbor_enc_cstr(&enc, desc->type_name); }
    if (st == ODX_OK) { st = odx_cbor_enc_cstr(&enc, "items"); }
    if (st == ODX_OK) { st = odx_link_encode_enum_items(&enc, desc); }
    if (st == ODX_OK) { *out_len = (uint16_t)odx_cbor_enc_size(&enc); }
    return st;
}

static odx_status_t odx_link_encode_hello_full(odx_link_t *link, odx_cbor_enc_t *enc, uint16_t d_mtu, uint16_t p_mtu) {
    odx_status_t st = odx_enc_kv_u64(enc, "dgram_mtu", d_mtu);
    if (st == ODX_OK) { st = odx_enc_kv_u64(enc, "pipe_mtu", p_mtu); }
    if (st == ODX_OK) { st = odx_enc_kv_u64(enc, "crc", (uint64_t)link->cfg.crc_profile); }
    if (st == ODX_OK) { st = odx_enc_kv_u64(enc, "strict_hd6", link->cfg.strict_hd6 ? 1ULL : 0ULL); }
    if (st == ODX_OK) { st = odx_enc_kv_u64(enc, "hash", odx_link_catalog_hash(link)); }
    return st;
}

static bool odx_link_hello_fits_full(const odx_link_t *link) {
    uint8_t hello_overhead =
        (uint8_t)(odx_frame_overhead(link->session.crc_negotiated ? link->session.crc_profile : ODX_CRC32C) +
                  (((link->session.reply_dst_node_id != 0U) || (link->session.dst_node_id != 0U)) ? ODX_ADDR_SIZE
                                                                                                  : 0U));
    uint16_t max_hello_pl = (link->session.effective_max_frame > (uint16_t)hello_overhead)
                                ? (uint16_t)(link->session.effective_max_frame - hello_overhead)
                                : 0U;
    return max_hello_pl >= 90U;
}

static odx_status_t odx_link_encode_hello(odx_link_t *link, uint8_t *out, uint16_t *out_len) {
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, out, *out_len);
    bool full = odx_link_hello_fits_full(link);
    uint16_t d_mtu = 0U;
    uint16_t p_mtu = 0U;
    odx_link_local_caps(link, &d_mtu, &p_mtu);
    odx_status_t st = odx_cbor_enc_map(&enc, full ? 8U : 3U);
    if (st == ODX_OK) { st = odx_enc_kv_u64(&enc, "node_id", link->cfg.node_id); }
    if (st == ODX_OK) { st = odx_enc_kv_u64(&enc, "dgram_ep", link->cfg.local_dgram_ep); }
    if (st == ODX_OK) { st = odx_enc_kv_u64(&enc, "count", link->pub_count); }
    if ((st == ODX_OK) && full) { st = odx_link_encode_hello_full(link, &enc, d_mtu, p_mtu); }
    if (st == ODX_OK) { *out_len = (uint16_t)odx_cbor_enc_size(&enc); }
    return st;
}

static odx_status_t odx_link_encode_param_val(const odx_link_t *link, uint16_t schema_id, uint8_t *out,
                                              uint16_t *out_len) {
    const odx_link_entry_t *e = odx_link_find_entry(link, schema_id, ODX_LINK_KIND_PARAM);
    if (e == NULL) { return ODX_ERR_SCHEMA_UNKNOWN; }
    if ((e->flags & ODX_LINK_READ) == 0U) { return ODX_ERR_REJECTED; }
    odx_link_val_t val;
    odx_status_t st = odx_link_read_entry_val(e, &val);
    if (st != ODX_OK) { return st; }
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, out, *out_len);
    st = odx_cbor_enc_map(&enc, 2U);
    if (st == ODX_OK) { st = odx_enc_kv_u64(&enc, "id", schema_id); }
    if (st == ODX_OK) { st = odx_enc_kv_val(&enc, "val", &val); }
    if (st == ODX_OK) { *out_len = (uint16_t)odx_cbor_enc_size(&enc); }
    return st;
}

static odx_status_t odx_link_dispatch_schema_read(odx_link_t *link, uint16_t schema_id, uint8_t *out,
                                                  uint16_t *out_len) {
    if ((schema_id >= ODX_LINK_SYS_ENUM_BASE) &&
        (schema_id <= (uint16_t)(ODX_LINK_SYS_ENUM_BASE + ODX_LINK_MAX_ENUM_TYPES))) {
        return odx_link_encode_enum_schema(link, (uint16_t)(schema_id - ODX_LINK_SYS_ENUM_BASE), out, out_len);
    }
    if ((schema_id & ODX_LINK_SYS_BROWSE_MASK) != 0U) {
        uint16_t cursor = (uint16_t)(schema_id & ODX_LINK_MAX_USER_ID);
        if (cursor > ODX_LINK_MAX_BROWSE_CURSOR) { return ODX_ERR_SCHEMA_UNKNOWN; }
        return odx_link_encode_browse_page(link, cursor, out, out_len);
    }
    if ((schema_id >= ODX_LINK_MIN_USER_ID) && (schema_id <= ODX_LINK_MAX_USER_ID)) {
        return odx_link_encode_param_val(link, schema_id, out, out_len);
    }
    return ODX_ERR_SCHEMA_UNKNOWN;
}

odx_status_t odx_link_on_schema_read(void *ctx, uint16_t schema_id, uint8_t *out, uint16_t *out_len) {
    odx_link_t *link = (odx_link_t *)ctx;
    if ((link == NULL) || (out == NULL) || (out_len == NULL)) { return ODX_ERR_INVALID_ARG; }
    if (schema_id == ODX_LINK_SYS_HELLO) { return odx_link_encode_hello(link, out, out_len); }
    return odx_link_dispatch_schema_read(link, schema_id, out, out_len);
}

static odx_status_t odx_apply_entry_unit(odx_link_entry_t *e, uint16_t unit_code, int8_t si_prefix) {
    if (e == NULL) { return ODX_ERR_SCHEMA_UNKNOWN; }
    e->unit_code = unit_code;
    e->si_prefix = si_prefix;
    return ODX_OK;
}

odx_status_t odx_link_set_kind_unit(odx_link_t *link, uint16_t id, odx_link_kind_t kind, uint16_t unit_code,
                                    int8_t si_prefix) {
    if ((link == NULL) || !odx_si_prefix_valid(si_prefix) || ((unit_code == ODX_UNIT_NONE) && (si_prefix != 0))) {
        return ODX_ERR_INVALID_ARG;
    }
    return odx_apply_entry_unit(odx_link_find_entry_mut(link, id, (uint8_t)kind, false), unit_code, si_prefix);
}

odx_status_t odx_link_set_unit(odx_link_t *link, uint16_t id, uint16_t unit_code, int8_t si_prefix) {
    if ((link == NULL) || !odx_si_prefix_valid(si_prefix) || ((unit_code == ODX_UNIT_NONE) && (si_prefix != 0))) {
        return ODX_ERR_INVALID_ARG;
    }
    return odx_apply_entry_unit(odx_link_find_pub_entry_mut(link, id), unit_code, si_prefix);
}

static uint64_t odx_canon_float_u64(const odx_link_val_t *v) {
    if (v->type == (uint8_t)ODX_VAL_F32) {
        float f = (v->v.f32 == 0.0F) ? 0.0F : v->v.f32;
        uint32_t bits = 0U;
        memcpy(&bits, &f, 4U);
        return (uint64_t)bits;
    }
    double d = (v->v.f64 == 0.0) ? 0.0 : v->v.f64;
    uint64_t bits = 0ULL;
    memcpy(&bits, &d, 8U);
    return bits;
}

static uint64_t odx_canon_val_u64(const odx_link_val_t *v) {
    switch ((odx_val_type_t)v->type) {
    case ODX_VAL_BOOL:
        return v->v.b ? 1ULL : 0ULL;
    case ODX_VAL_I32:
        return (uint64_t)(int64_t)v->v.i32;
    case ODX_VAL_U32:
        return (uint64_t)v->v.u32;
    case ODX_VAL_I64:
        return (uint64_t)v->v.i64;
    case ODX_VAL_U64:
        return v->v.u64;
    case ODX_VAL_F32:
    case ODX_VAL_F64:
        return odx_canon_float_u64(v);
    default:
        return 0ULL;
    }
}

static uint64_t odx_link_hash_enum_desc(uint64_t h, const odx_enum_desc_t *d) {
    uint8_t tmp[9];
    uint8_t tname_len = (uint8_t)strlen(d->type_name);
    tmp[0] = tname_len;
    h = odx_link_fnv1a64(h, tmp, 1U);
    h = odx_link_fnv1a64(h, (const uint8_t *)d->type_name, (size_t)tname_len);
    tmp[0] = d->count;
    h = odx_link_fnv1a64(h, tmp, 1U);
    for (uint8_t k = 0U; k < d->count; ++k) {
        odx_le_write_u64(&tmp[0], (uint64_t)d->items[k].val);
        uint8_t ilen = (uint8_t)strlen(d->items[k].name);
        tmp[8] = ilen;
        h = odx_link_fnv1a64(h, tmp, 9U);
        h = odx_link_fnv1a64(h, (const uint8_t *)d->items[k].name, (size_t)ilen);
    }
    return h;
}

static uint64_t odx_link_hash_entry(uint64_t h, const odx_link_entry_t *e) {
    uint8_t tmp[24];
    bool is_stream = (e->kind == (uint8_t)ODX_LINK_KIND_STREAM);
    uint8_t nlen = (uint8_t)strlen(e->name);
    uint8_t has_lim = ((e->flags & ODX_LINK_LIMITS) != 0U) ? 1U : 0U;
    odx_le_write_u16(&tmp[0], e->id);
    tmp[2] = e->kind;
    tmp[3] = e->val_type;
    tmp[4] = (uint8_t)(e->flags & (uint8_t)((~(uint32_t)ODX_LINK_RX_BIND) & 0xFFU));
    odx_le_write_u32(&tmp[5], is_stream ? e->init_period_ms : 0U);
    odx_le_write_u32(&tmp[9], is_stream ? e->min_period_ms : 0U);
    tmp[13] = nlen;
    h = odx_link_fnv1a64(h, tmp, 14U);
    h = odx_link_fnv1a64(h, (const uint8_t *)e->name, (size_t)nlen);
    tmp[0] = has_lim;
    size_t tlen = 1U;
    if (has_lim != 0U) {
        odx_le_write_u64(&tmp[1], odx_canon_val_u64(&e->min_val));
        odx_le_write_u64(&tmp[9], odx_canon_val_u64(&e->max_val));
        tlen = 17U;
    }
    odx_le_write_u16(&tmp[tlen], e->unit_code);
    tmp[tlen + 2U] = (uint8_t)e->si_prefix;
    odx_le_write_u16(&tmp[tlen + 3U], (uint16_t)e->enum_id);
    tlen += 5U;
    h = odx_link_fnv1a64(h, tmp, tlen);
    if (e->enum_desc != NULL) { h = odx_link_hash_enum_desc(h, e->enum_desc); }
    return h;
}

uint64_t odx_link_catalog_hash(const odx_link_t *link) {
    if (link == NULL) { return 0ULL; }
    uint64_t h = 0xCBF29CE484222325ULL;
    uint8_t tmp[2];
    odx_le_write_u16(tmp, link->pub_count);
    h = odx_link_fnv1a64(h, tmp, 2U);
    for (uint16_t i = 0U; i < link->entry_count; ++i) {
        const odx_link_entry_t *e = &link->cfg.entries[i];
        if ((e->flags & ODX_LINK_RX_BIND) == 0U) { h = odx_link_hash_entry(h, e); }
    }
    return (h == 0ULL) ? 1ULL : h;
}

bool odx_link_hello_matches_hash(const odx_link_hello_info_t *info, uint16_t cached_node_id, uint16_t cached_count,
                                 uint64_t cached_hash) {
    return (info != NULL) && (info->catalog_hash != 0ULL) && (cached_hash != 0ULL) &&
           (info->node_id == cached_node_id) && (info->catalog_count == cached_count) &&
           (info->catalog_hash == cached_hash);
}
