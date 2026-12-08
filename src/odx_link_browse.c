/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_link_internal.h"
#include "ordatrix/odx_endian.h"

#include <float.h>
#include <limits.h>
#include <string.h>

static odx_status_t odx_dec_limit_any(odx_cbor_dec_t *dec, odx_link_val_t *out_val, double *out_f64) {
    odx_cbor_type_t ct = ODX_CBOR_TYPE_NULL;
    odx_status_t st = odx_cbor_dec_peek_type(dec, &ct);
    if (st != ODX_OK) { return st; }
    memset(out_val, 0, sizeof(*out_val));
    if (ct == ODX_CBOR_TYPE_UINT) {
        uint64_t u = 0ULL;
        st = odx_cbor_dec_get_uint(dec, &u);
        out_val->type = (uint8_t)ODX_VAL_U64;
        out_val->v.u64 = u;
        *out_f64 = (double)u;
        return st;
    }
    if (ct == ODX_CBOR_TYPE_NEGINT) {
        int64_t v = 0;
        st = odx_cbor_dec_get_int(dec, &v);
        out_val->type = (uint8_t)ODX_VAL_I64;
        out_val->v.i64 = v;
        *out_f64 = (double)v;
        return st;
    }
    double d = 0.0;
    st = odx_cbor_dec_get_f64(dec, &d);
    if (st != ODX_OK) { return st; }
    out_val->type = (uint8_t)ODX_VAL_F64;
    out_val->v.f64 = d;
    *out_f64 = d;
    return ODX_OK;
}

static odx_status_t odx_coerce_limit_signed(uint8_t target_type, odx_link_val_t *v) {
    int64_t iv = 0;
    if (v->type == (uint8_t)ODX_VAL_I64) {
        iv = v->v.i64;
    } else if ((v->type == (uint8_t)ODX_VAL_U64) && (v->v.u64 <= (uint64_t)INT64_MAX)) {
        iv = (int64_t)v->v.u64;
    } else {
        return ODX_ERR_CBOR_TYPE;
    }
    v->type = target_type;
    if (target_type == (uint8_t)ODX_VAL_I32) {
        if ((iv < (int64_t)INT32_MIN) || (iv > (int64_t)INT32_MAX)) { return ODX_ERR_REJECTED; }
        v->v.i32 = (int32_t)iv;
    } else {
        v->v.i64 = iv;
    }
    return ODX_OK;
}

static odx_status_t odx_coerce_limit_unsigned(uint8_t target_type, odx_link_val_t *v) {
    if (v->type != (uint8_t)ODX_VAL_U64) { return ODX_ERR_CBOR_TYPE; }
    v->type = target_type;
    if (target_type == (uint8_t)ODX_VAL_U32) {
        if (v->v.u64 > (uint64_t)UINT32_MAX) { return ODX_ERR_REJECTED; }
        v->v.u32 = (uint32_t)v->v.u64;
    }
    return ODX_OK;
}

static odx_status_t odx_coerce_limit_float(uint8_t target_type, odx_link_val_t *v) {
    double d = 0.0;
    if (v->type == (uint8_t)ODX_VAL_F64) {
        d = v->v.f64;
    } else if (v->type == (uint8_t)ODX_VAL_U64) {
        d = (double)v->v.u64;
    } else if (v->type == (uint8_t)ODX_VAL_I64) {
        d = (double)v->v.i64;
    } else {
        return ODX_ERR_CBOR_TYPE;
    }
    if (!odx_is_finite_f64(d)) { return ODX_ERR_NOT_FINITE; }
    v->type = target_type;
    if (target_type == (uint8_t)ODX_VAL_F32) {
        if ((d < -(double)FLT_MAX) || (d > (double)FLT_MAX)) { return ODX_ERR_NOT_FINITE; }
        v->v.f32 = (float)d;
    } else {
        v->v.f64 = d;
    }
    return ODX_OK;
}

static odx_status_t odx_coerce_limit_val(uint8_t target_type, odx_link_val_t *v) {
    if ((target_type == (uint8_t)ODX_VAL_I32) || (target_type == (uint8_t)ODX_VAL_I64)) {
        return odx_coerce_limit_signed(target_type, v);
    }
    if ((target_type == (uint8_t)ODX_VAL_U32) || (target_type == (uint8_t)ODX_VAL_U64)) {
        return odx_coerce_limit_unsigned(target_type, v);
    }
    if ((target_type == (uint8_t)ODX_VAL_F32) || (target_type == (uint8_t)ODX_VAL_F64)) {
        return odx_coerce_limit_float(target_type, v);
    }
    return ODX_ERR_INVALID_ARG;
}

typedef struct {
    odx_link_remote_item_t *out;
    const char *ns;
    size_t nlen;
    uint16_t dup_mask;
    uint16_t unit_code;
    uint16_t enum_id;
    int8_t si_prefix;
    uint8_t kind;
    uint8_t val_type;
    double min_f64;
    double max_f64;
    odx_link_val_t min_val;
    odx_link_val_t max_val;
    odx_link_val_t val;
} odx_browse_item_acc_t;

static odx_status_t odx_browse_dec_u64_bound(odx_cbor_dec_t *dec, uint64_t max_val, uint64_t *out) {
    odx_status_t st = odx_cbor_dec_get_uint(dec, out);
    return ((st == ODX_OK) && (*out > max_val)) ? ODX_ERR_REJECTED : st;
}

static odx_status_t odx_browse_kv_flags_period(odx_cbor_dec_t *dec, const char *k, size_t klen,
                                               odx_browse_item_acc_t *acc, bool *handled) {
    uint64_t u = 0ULL;
    if (odx_link_key_eq(k, klen, "flags")) {
        if ((acc->dup_mask & 0x008U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        acc->dup_mask |= 0x008U;
        odx_status_t st = odx_browse_dec_u64_bound(dec, 0xFFULL, &u);
        if (acc->out != NULL) { acc->out->flags = (uint8_t)u; }
        return st;
    }
    if (odx_link_key_eq(k, klen, "period")) {
        if ((acc->dup_mask & 0x010U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        acc->dup_mask |= 0x010U;
        odx_status_t st = odx_browse_dec_u64_bound(dec, (uint64_t)UINT32_MAX, &u);
        if (acc->out != NULL) { acc->out->period_ms = (uint32_t)u; }
        return st;
    }
    if (odx_link_key_eq(k, klen, "min_period")) {
        if ((acc->dup_mask & 0x200U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        acc->dup_mask |= 0x200U;
        odx_status_t st = odx_browse_dec_u64_bound(dec, (uint64_t)UINT32_MAX, &u);
        if (acc->out != NULL) { acc->out->min_period_ms = (uint32_t)u; }
        return st;
    }
    *handled = false;
    return ODX_OK;
}

static odx_status_t odx_browse_dec_id_kv(odx_cbor_dec_t *dec, odx_browse_item_acc_t *acc) {
    if ((acc->dup_mask & 0x001U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
    acc->dup_mask |= 0x001U;
    uint16_t id = 0U;
    odx_status_t st = odx_link_dec_u16_key(dec, &id);
    if (acc->out != NULL) { acc->out->id = id; }
    return ((st == ODX_OK) && ((id < ODX_LINK_MIN_USER_ID) || (id > ODX_LINK_MAX_USER_ID))) ? ODX_ERR_REJECTED : st;
}

static odx_status_t odx_browse_item_kv_scalar(odx_cbor_dec_t *dec, const char *k, size_t klen,
                                              odx_browse_item_acc_t *acc, bool *handled) {
    uint64_t u = 0ULL;
    *handled = true;
    if (odx_link_key_eq(k, klen, "id")) { return odx_browse_dec_id_kv(dec, acc); }
    if (odx_link_key_eq(k, klen, "kind")) {
        if ((acc->dup_mask & 0x002U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        acc->dup_mask |= 0x002U;
        odx_status_t st = odx_browse_dec_u64_bound(dec, (uint64_t)ODX_LINK_KIND_BLOB, &u);
        if ((st == ODX_OK) && (u < (uint64_t)ODX_LINK_KIND_PARAM)) { return ODX_ERR_REJECTED; }
        acc->kind = (uint8_t)u;
        return st;
    }
    if (odx_link_key_eq(k, klen, "type")) {
        if ((acc->dup_mask & 0x004U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        acc->dup_mask |= 0x004U;
        odx_status_t st = odx_browse_dec_u64_bound(dec, (uint64_t)ODX_VAL_F64, &u);
        acc->val_type = (uint8_t)u;
        return st;
    }
    return odx_browse_kv_flags_period(dec, k, klen, acc, handled);
}

static odx_status_t odx_browse_dec_name_kv(odx_cbor_dec_t *dec, odx_browse_item_acc_t *acc) {
    if ((acc->dup_mask & 0x020U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
    acc->dup_mask |= 0x020U;
    odx_status_t st = odx_cbor_dec_get_text(dec, &acc->ns, &acc->nlen);
    if ((st == ODX_OK) && (acc->nlen >= ODX_LINK_REMOTE_NAME_MAX)) { return ODX_ERR_BAD_LENGTH; }
    if ((st == ODX_OK) && (acc->nlen > 0U) && (memchr(acc->ns, '\0', acc->nlen) != NULL)) {
        return ODX_ERR_CBOR_SYNTAX;
    }
    return st;
}

static odx_status_t odx_browse_dec_enum_kv(odx_cbor_dec_t *dec, odx_browse_item_acc_t *acc) {
    uint64_t u = 0ULL;
    if ((acc->dup_mask & 0x1000U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
    acc->dup_mask |= 0x1000U;
    odx_status_t st = odx_browse_dec_u64_bound(dec, (uint64_t)ODX_LINK_MAX_ENUM_TYPES, &u);
    if ((st == ODX_OK) && (u == 0ULL)) { return ODX_ERR_REJECTED; }
    acc->enum_id = (uint16_t)u;
    return st;
}

static odx_status_t odx_browse_item_kv_meta(odx_cbor_dec_t *dec, const char *k, size_t klen, odx_browse_item_acc_t *acc,
                                            bool *handled) {
    uint64_t u = 0ULL;
    *handled = true;
    if (odx_link_key_eq(k, klen, "name")) { return odx_browse_dec_name_kv(dec, acc); }
    if (odx_link_key_eq(k, klen, "u")) {
        if ((acc->dup_mask & 0x400U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        acc->dup_mask |= 0x400U;
        odx_status_t st = odx_browse_dec_u64_bound(dec, 0xFFFFULL, &u);
        acc->unit_code = (uint16_t)u;
        return st;
    }
    if (odx_link_key_eq(k, klen, "p")) {
        if ((acc->dup_mask & 0x800U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        acc->dup_mask |= 0x800U;
        int64_t p = 0;
        odx_status_t st = odx_cbor_dec_get_int(dec, &p);
        if ((st == ODX_OK) && ((p < -24) || (p > 24))) { return ODX_ERR_CBOR_SYNTAX; }
        acc->si_prefix = (int8_t)p;
        return st;
    }
    if (odx_link_key_eq(k, klen, "e")) { return odx_browse_dec_enum_kv(dec, acc); }
    *handled = false;
    return ODX_OK;
}

static odx_status_t odx_browse_item_kv_val(odx_cbor_dec_t *dec, const char *k, size_t klen,
                                           odx_browse_item_acc_t *acc) {
    if (odx_link_key_eq(k, klen, "min")) {
        if ((acc->dup_mask & 0x040U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        acc->dup_mask |= 0x040U;
        return odx_dec_limit_any(dec, &acc->min_val, &acc->min_f64);
    }
    if (odx_link_key_eq(k, klen, "max")) {
        if ((acc->dup_mask & 0x080U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        acc->dup_mask |= 0x080U;
        return odx_dec_limit_any(dec, &acc->max_val, &acc->max_f64);
    }
    if (odx_link_key_eq(k, klen, "val")) {
        if ((acc->dup_mask & 0x100U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        acc->dup_mask |= 0x100U;
        return odx_link_dec_cbor_val(dec, ODX_VAL_NONE, &acc->val);
    }
    return odx_cbor_dec_skip(dec);
}

static odx_status_t odx_browse_item_kv(odx_cbor_dec_t *dec, const char *k, size_t klen, odx_browse_item_acc_t *acc) {
    bool handled = false;
    odx_status_t st = odx_browse_item_kv_scalar(dec, k, klen, acc, &handled);
    if (handled || (st != ODX_OK)) { return st; }
    st = odx_browse_item_kv_meta(dec, k, klen, acc, &handled);
    if (handled || (st != ODX_OK)) { return st; }
    return odx_browse_item_kv_val(dec, k, klen, acc);
}

static bool odx_browse_enum_val_type_ok(uint8_t val_type) {
    switch (val_type) {
    case (uint8_t)ODX_VAL_I32:
    case (uint8_t)ODX_VAL_U32:
    case (uint8_t)ODX_VAL_I64:
    case (uint8_t)ODX_VAL_U64:
        return true;
    default:
        return false;
    }
}

static bool odx_browse_kind_is_dataless(uint8_t kind) {
    return (kind == (uint8_t)ODX_LINK_KIND_CMD) || (kind == (uint8_t)ODX_LINK_KIND_BUF) ||
           (kind == (uint8_t)ODX_LINK_KIND_BLOB);
}

static bool odx_browse_enum_allowed(const odx_browse_item_acc_t *acc) {
    if (acc->enum_id == 0U) { return true; }
    if ((acc->kind != (uint8_t)ODX_LINK_KIND_PARAM) && (acc->kind != (uint8_t)ODX_LINK_KIND_STREAM)) { return false; }
    return odx_browse_enum_val_type_ok(acc->val_type);
}

static odx_status_t odx_browse_validate_types(const odx_browse_item_acc_t *acc, bool seen_val, bool seen_min,
                                              bool seen_max) {
    if (odx_browse_kind_is_dataless(acc->kind)) {
        if ((acc->val_type != (uint8_t)ODX_VAL_NONE) || seen_val || seen_min || seen_max) { return ODX_ERR_REJECTED; }
    } else if (!odx_link_val_type_valid(acc->val_type)) {
        return ODX_ERR_REJECTED;
    }
    if (seen_min != seen_max) { return ODX_ERR_CBOR_MISSING; }
    return odx_browse_enum_allowed(acc) ? ODX_OK : ODX_ERR_REJECTED;
}

static void odx_browse_copy_item(const odx_browse_item_acc_t *acc, bool seen_min, bool seen_val,
                                 odx_link_remote_item_t *out_item) {
    if (acc->nlen > 0U) { memcpy(out_item->name, acc->ns, acc->nlen); }
    out_item->kind = acc->kind;
    out_item->val_type = acc->val_type;
    out_item->unit_code = acc->unit_code;
    out_item->si_prefix = acc->si_prefix;
    out_item->enum_id = acc->enum_id;
    out_item->min_f64 = acc->min_f64;
    out_item->max_f64 = acc->max_f64;
    out_item->min_val = acc->min_val;
    out_item->max_val = acc->max_val;
    out_item->val = acc->val;
    out_item->has_limits = seen_min;
    out_item->has_val = seen_val;
}

static odx_status_t odx_browse_coerce_limits_and_val(odx_browse_item_acc_t *acc, bool seen_min, bool seen_val) {
    odx_status_t st = ODX_OK;
    if (seen_min) {
        st = odx_coerce_limit_val(acc->val_type, &acc->min_val);
        if (st == ODX_OK) { st = odx_coerce_limit_val(acc->val_type, &acc->max_val); }
        if (st != ODX_OK) { return st; }
    }
    if (seen_val) {
        odx_link_val_t coerced;
        st = odx_link_val_convert(&acc->val, acc->val_type, &coerced);
        if (st != ODX_OK) { return st; }
        acc->val = coerced;
    }
    return ODX_OK;
}

static odx_status_t odx_browse_finalize_item(odx_browse_item_acc_t *acc, odx_link_remote_item_t *out_item) {
    if ((acc->dup_mask & 0x00FU) != 0x00FU) { return ODX_ERR_CBOR_MISSING; }
    if ((acc->si_prefix != 0) && (acc->unit_code == ODX_UNIT_NONE)) { return ODX_ERR_CBOR_SYNTAX; }
    bool seen_val = (acc->dup_mask & 0x100U) != 0U;
    bool seen_min = (acc->dup_mask & 0x040U) != 0U;
    bool seen_max = (acc->dup_mask & 0x080U) != 0U;
    odx_status_t st = odx_browse_validate_types(acc, seen_val, seen_min, seen_max);
    if (st == ODX_OK) { st = odx_browse_coerce_limits_and_val(acc, seen_min, seen_val); }
    if (st != ODX_OK) { return st; }
    if (out_item != NULL) { odx_browse_copy_item(acc, seen_min, seen_val, out_item); }
    return ODX_OK;
}

static odx_status_t odx_link_decode_browse_item_opt(odx_cbor_dec_t *dec, odx_link_remote_item_t *out_item) {
    if (out_item != NULL) { memset(out_item, 0, sizeof(*out_item)); }
    odx_browse_item_acc_t acc;
    memset(&acc, 0, sizeof(acc));
    acc.out = out_item;
    size_t pairs = 0U;
    odx_status_t st = odx_cbor_dec_get_map(dec, &pairs);
    if (st != ODX_OK) { return st; }
    for (size_t i = 0U; i < pairs; ++i) {
        const char *k = NULL;
        size_t klen = 0U;
        st = odx_cbor_dec_get_text(dec, &k, &klen);
        if (st != ODX_OK) { return st; }
        st = odx_browse_item_kv(dec, k, klen, &acc);
        if (st != ODX_OK) { return st; }
    }
    return odx_browse_finalize_item(&acc, out_item);
}

odx_status_t odx_link_decode_browse_item(odx_cbor_dec_t *dec, odx_link_remote_item_t *item) {
    if ((dec == NULL) || (item == NULL)) { return ODX_ERR_INVALID_ARG; }
    return odx_link_decode_browse_item_opt(dec, item);
}

typedef struct {
    uint8_t mask;
    uint16_t *total;
    uint16_t *next;
    size_t *items_off;
    size_t *items_cnt;
} odx_browse_parse_ctx_t;

static odx_status_t odx_browse_parse_kv(odx_cbor_dec_t *dec, const char *k, size_t klen, odx_browse_parse_ctx_t *ctx) {
    if (odx_link_key_eq(k, klen, "total")) {
        if ((ctx->mask & 1U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        ctx->mask |= 1U;
        return odx_link_dec_u16_key(dec, ctx->total);
    }
    if (odx_link_key_eq(k, klen, "next")) {
        if ((ctx->mask & 2U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        ctx->mask |= 2U;
        return odx_link_dec_u16_key(dec, ctx->next);
    }
    if (odx_link_key_eq(k, klen, "items")) {
        if ((ctx->mask & 4U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        ctx->mask |= 4U;
        size_t cnt = 0U;
        odx_status_t st = odx_cbor_dec_get_array(dec, &cnt);
        if (st != ODX_OK) { return st; }
        *ctx->items_off = dec->offset;
        *ctx->items_cnt = cnt;
        for (size_t idx = 0U; idx < cnt; ++idx) {
            st = odx_link_decode_browse_item_opt(dec, NULL);
            if (st != ODX_OK) { return st; }
        }
        return ODX_OK;
    }
    return odx_cbor_dec_skip(dec);
}

static odx_status_t odx_browse_validate_resp_bounds(uint16_t req_cursor, uint16_t total, uint16_t next,
                                                    size_t items_cnt) {
    if ((total > ODX_LINK_MAX_USER_ID) || (next > total)) { return ODX_ERR_REJECTED; }
    if (req_cursor < total) {
        if ((items_cnt == 0U) || (next <= req_cursor) || (((uint32_t)req_cursor + (uint32_t)items_cnt) != next)) {
            return ODX_ERR_REJECTED;
        }
    } else if ((items_cnt != 0U) || (next != total)) {
        return ODX_ERR_REJECTED;
    }
    return ODX_OK;
}

odx_status_t odx_link_parse_browse_resp(const uint8_t *payload, uint16_t len, uint16_t req_cursor, uint16_t *out_total,
                                        uint16_t *out_next, size_t *out_items_off, size_t *out_items_cnt) {
    if ((payload == NULL) || (len == 0U)) { return ODX_ERR_BAD_LENGTH; }
    odx_cbor_dec_t dec;
    odx_cbor_dec_init(&dec, payload, len);
    size_t pairs = 0U;
    odx_status_t st = odx_cbor_dec_get_map(&dec, &pairs);
    if (st != ODX_OK) { return st; }
    odx_browse_parse_ctx_t ctx = {0U, out_total, out_next, out_items_off, out_items_cnt};
    *out_items_off = 0U;
    *out_items_cnt = 0U;
    for (size_t i = 0U; i < pairs; ++i) {
        const char *k = NULL;
        size_t klen = 0U;
        st = odx_cbor_dec_get_text(&dec, &k, &klen);
        if (st == ODX_OK) { st = odx_browse_parse_kv(&dec, k, klen, &ctx); }
        if (st != ODX_OK) { return st; }
    }
    if ((odx_cbor_dec_remaining(&dec) != 0U) || (ctx.mask != 7U)) {
        return (odx_cbor_dec_remaining(&dec) != 0U) ? ODX_ERR_CBOR_SYNTAX : ODX_ERR_CBOR_MISSING;
    }
    return odx_browse_validate_resp_bounds(req_cursor, *out_total, *out_next, *out_items_cnt);
}

void odx_link_emit_browse_items(const uint8_t *payload, uint16_t len, size_t items_off, size_t items_cnt,
                                odx_link_browse_item_fn_t br_item, void *cb_ctx) {
    if ((br_item == NULL) || (items_cnt == 0U)) { return; }
    odx_cbor_dec_t dec;
    odx_cbor_dec_init(&dec, payload, len);
    dec.offset = items_off;
    for (size_t idx = 0U; idx < items_cnt; ++idx) {
        odx_link_emit_one_browse_item(&dec, br_item, cb_ctx);
    }
}
