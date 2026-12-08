/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_link_internal.h"

#include <float.h>
#include <limits.h>
#include <string.h>

#include "ordatrix/odx_endian.h"

bool odx_link_val_type_valid(uint8_t val_type) {
    return (val_type >= (uint8_t)ODX_VAL_BOOL) && (val_type <= (uint8_t)ODX_VAL_F64);
}

bool odx_link_val_is_finite(const odx_link_val_t *val) {
    if (val->type == (uint8_t)ODX_VAL_F32) { return odx_is_finite_f32(val->v.f32); }
    if (val->type == (uint8_t)ODX_VAL_F64) { return odx_is_finite_f64(val->v.f64); }
    return odx_link_val_type_valid(val->type);
}

bool odx_link_bound_size_valid(uint8_t val_type, uint8_t bound_size) {
    if (bound_size == 0U) { return true; }
    if ((val_type != (uint8_t)ODX_VAL_I32) && (val_type != (uint8_t)ODX_VAL_U32) &&
        (val_type != (uint8_t)ODX_VAL_I64) && (val_type != (uint8_t)ODX_VAL_U64)) {
        return false;
    }
    return (bound_size == 1U) || (bound_size == 2U) || (bound_size == 4U) || (bound_size == 8U);
}

static bool odx_link_is_int_val(uint8_t val_type) {
    return (val_type == (uint8_t)ODX_VAL_I32) || (val_type == (uint8_t)ODX_VAL_U32) ||
           (val_type == (uint8_t)ODX_VAL_I64) || (val_type == (uint8_t)ODX_VAL_U64);
}

static size_t odx_link_scalar_size(uint8_t val_type) {
    if ((val_type == (uint8_t)ODX_VAL_I32) || (val_type == (uint8_t)ODX_VAL_U32) ||
        (val_type == (uint8_t)ODX_VAL_F32)) {
        return 4U;
    }
    if ((val_type == (uint8_t)ODX_VAL_I64) || (val_type == (uint8_t)ODX_VAL_U64) ||
        (val_type == (uint8_t)ODX_VAL_F64)) {
        return 8U;
    }
    return 0U;
}

static odx_status_t odx_link_check_signed_range(int64_t v, uint8_t bound_size) {
    static const uint8_t k_sizes[4] = {1U, 2U, 4U, 8U};
    static const int64_t k_mins[4] = {INT8_MIN, INT16_MIN, INT32_MIN, INT64_MIN};
    static const int64_t k_maxs[4] = {INT8_MAX, INT16_MAX, INT32_MAX, INT64_MAX};
    for (uint8_t i = 0U; i < 4U; ++i) {
        if (bound_size == k_sizes[i]) { return ((v >= k_mins[i]) && (v <= k_maxs[i])) ? ODX_OK : ODX_ERR_OUT_OF_RANGE; }
    }
    return ODX_ERR_INVALID_ARG;
}

static odx_status_t odx_link_check_unsigned_range(uint64_t v, uint8_t bound_size) {
    static const uint8_t k_sizes[4] = {1U, 2U, 4U, 8U};
    static const uint64_t k_maxs[4] = {UINT8_MAX, UINT16_MAX, UINT32_MAX, UINT64_MAX};
    for (uint8_t i = 0U; i < 4U; ++i) {
        if (bound_size == k_sizes[i]) { return (v <= k_maxs[i]) ? ODX_OK : ODX_ERR_OUT_OF_RANGE; }
    }
    return ODX_ERR_INVALID_ARG;
}

odx_status_t odx_link_check_bound_size_range(uint8_t val_type, uint8_t bound_size, const odx_link_val_t *val) {
    if (bound_size == 0U) { return ODX_OK; }
    if ((val_type == (uint8_t)ODX_VAL_I32) || (val_type == (uint8_t)ODX_VAL_I64)) {
        int64_t v = (val_type == (uint8_t)ODX_VAL_I32) ? (int64_t)val->v.i32 : val->v.i64;
        return odx_link_check_signed_range(v, bound_size);
    }
    if ((val_type == (uint8_t)ODX_VAL_U32) || (val_type == (uint8_t)ODX_VAL_U64)) {
        uint64_t v = (val_type == (uint8_t)ODX_VAL_U32) ? (uint64_t)val->v.u32 : val->v.u64;
        return odx_link_check_unsigned_range(v, bound_size);
    }
    return ODX_ERR_INVALID_ARG;
}

static odx_status_t odx_link_read_signed_raw(const void *ptr, uint8_t bound_size, int64_t *out) {
    if (bound_size == 1U) {
        int8_t raw = 0;
        memcpy(&raw, ptr, 1U);
        *out = (int64_t)raw;
    } else if (bound_size == 2U) {
        int16_t raw = 0;
        memcpy(&raw, ptr, 2U);
        *out = (int64_t)raw;
    } else if (bound_size == 4U) {
        int32_t raw = 0;
        memcpy(&raw, ptr, 4U);
        *out = (int64_t)raw;
    } else if (bound_size == 8U) {
        memcpy(out, ptr, 8U);
    } else {
        return ODX_ERR_INVALID_ARG;
    }
    return ODX_OK;
}

static odx_status_t odx_link_read_unsigned_raw(const void *ptr, uint8_t bound_size, uint64_t *out) {
    if (bound_size == 1U) {
        uint8_t raw = 0U;
        memcpy(&raw, ptr, 1U);
        *out = (uint64_t)raw;
    } else if (bound_size == 2U) {
        uint16_t raw = 0U;
        memcpy(&raw, ptr, 2U);
        *out = (uint64_t)raw;
    } else if (bound_size == 4U) {
        uint32_t raw = 0U;
        memcpy(&raw, ptr, 4U);
        *out = (uint64_t)raw;
    } else if (bound_size == 8U) {
        memcpy(out, ptr, 8U);
    } else {
        return ODX_ERR_INVALID_ARG;
    }
    return ODX_OK;
}

static odx_status_t odx_link_read_int_bound(const odx_link_entry_t *e, odx_link_val_t *out) {
    if ((e->val_type == (uint8_t)ODX_VAL_I32) || (e->val_type == (uint8_t)ODX_VAL_I64)) {
        int64_t sv = 0;
        odx_status_t st = odx_link_read_signed_raw(e->bound_ptr, e->bound_size, &sv);
        if (st != ODX_OK) { return st; }
        if (e->val_type == (uint8_t)ODX_VAL_I32) {
            if ((sv < INT32_MIN) || (sv > INT32_MAX)) { return ODX_ERR_OUT_OF_RANGE; }
            out->v.i32 = (int32_t)sv;
        } else {
            out->v.i64 = sv;
        }
        return ODX_OK;
    }
    uint64_t uv = 0ULL;
    odx_status_t st = odx_link_read_unsigned_raw(e->bound_ptr, e->bound_size, &uv);
    if (st != ODX_OK) { return st; }
    if (e->val_type == (uint8_t)ODX_VAL_U32) {
        if (uv > UINT32_MAX) { return ODX_ERR_OUT_OF_RANGE; }
        out->v.u32 = (uint32_t)uv;
    } else {
        out->v.u64 = uv;
    }
    return ODX_OK;
}

static odx_status_t odx_link_write_signed_raw(void *ptr, uint8_t bound_size, int64_t sv) {
    if (bound_size == 1U) {
        int8_t raw = (int8_t)sv;
        memcpy(ptr, &raw, 1U);
    } else if (bound_size == 2U) {
        int16_t raw = (int16_t)sv;
        memcpy(ptr, &raw, 2U);
    } else if (bound_size == 4U) {
        int32_t raw = (int32_t)sv;
        memcpy(ptr, &raw, 4U);
    } else if (bound_size == 8U) {
        memcpy(ptr, &sv, 8U);
    } else {
        return ODX_ERR_INVALID_ARG;
    }
    return ODX_OK;
}

static odx_status_t odx_link_write_unsigned_raw(void *ptr, uint8_t bound_size, uint64_t uv) {
    if (bound_size == 1U) {
        uint8_t raw = (uint8_t)uv;
        memcpy(ptr, &raw, 1U);
    } else if (bound_size == 2U) {
        uint16_t raw = (uint16_t)uv;
        memcpy(ptr, &raw, 2U);
    } else if (bound_size == 4U) {
        uint32_t raw = (uint32_t)uv;
        memcpy(ptr, &raw, 4U);
    } else if (bound_size == 8U) {
        memcpy(ptr, &uv, 8U);
    } else {
        return ODX_ERR_INVALID_ARG;
    }
    return ODX_OK;
}

static odx_status_t odx_link_write_int_bound(odx_link_entry_t *e, const odx_link_val_t *val) {
    if ((e->val_type == (uint8_t)ODX_VAL_I32) || (e->val_type == (uint8_t)ODX_VAL_I64)) {
        int64_t sv = (e->val_type == (uint8_t)ODX_VAL_I32) ? (int64_t)val->v.i32 : val->v.i64;
        return odx_link_write_signed_raw(e->bound_ptr, e->bound_size, sv);
    }
    uint64_t uv = (e->val_type == (uint8_t)ODX_VAL_U32) ? (uint64_t)val->v.u32 : val->v.u64;
    return odx_link_write_unsigned_raw(e->bound_ptr, e->bound_size, uv);
}

static odx_status_t odx_link_read_direct_val(const odx_link_entry_t *e, odx_link_val_t *out) {
    if ((e->bound_size != 0U) && odx_link_is_int_val(e->val_type)) { return odx_link_read_int_bound(e, out); }
    if (e->val_type == (uint8_t)ODX_VAL_BOOL) {
        uint8_t raw = 0U;
        memcpy(&raw, e->bound_ptr, 1U);
        out->v.b = (raw != 0U);
        return ODX_OK;
    }
    size_t sz = odx_link_scalar_size(e->val_type);
    if (sz == 0U) { return ODX_ERR_INVALID_ARG; }
    memcpy(&out->v, e->bound_ptr, sz);
    return odx_link_val_is_finite(out) ? ODX_OK : ODX_ERR_NOT_FINITE;
}

odx_status_t odx_link_read_entry_val(const odx_link_entry_t *e, odx_link_val_t *out) {
    if ((e == NULL) || (out == NULL)) { return ODX_ERR_INVALID_ARG; }
    memset(out, 0, sizeof(*out));
    out->type = e->val_type;
    if (e->bound_ptr == NULL) {
        *out = e->storage;
        out->type = e->val_type;
        return odx_link_val_is_finite(out) ? ODX_OK : ODX_ERR_NOT_FINITE;
    }
    if (e->atomic_rw != NULL) {
        if (!e->atomic_rw(e->bound_ptr, false, out)) { return ODX_ERR_INVALID_ARG; }
        out->type = e->val_type;
        return odx_link_val_is_finite(out) ? ODX_OK : ODX_ERR_NOT_FINITE;
    }
    return odx_link_read_direct_val(e, out);
}

static odx_status_t odx_link_write_direct_val(odx_link_entry_t *e, const odx_link_val_t *val) {
    if ((e->bound_size != 0U) && odx_link_is_int_val(e->val_type)) { return odx_link_write_int_bound(e, val); }
    if (e->val_type == (uint8_t)ODX_VAL_BOOL) {
        uint8_t raw = val->v.b ? 1U : 0U;
        memcpy(e->bound_ptr, &raw, 1U);
        return ODX_OK;
    }
    size_t sz = odx_link_scalar_size(e->val_type);
    if (sz == 0U) { return ODX_ERR_INVALID_ARG; }
    memcpy(e->bound_ptr, &val->v, sz);
    return ODX_OK;
}

odx_status_t odx_link_write_entry_val(odx_link_entry_t *e, const odx_link_val_t *val) {
    if ((e == NULL) || (val == NULL) || (e->val_type != val->type)) { return ODX_ERR_INVALID_ARG; }
    if (e->bound_size != 0U) {
        odx_status_t bst = odx_link_check_bound_size_range(e->val_type, e->bound_size, val);
        if (bst != ODX_OK) { return bst; }
    }
    if (e->bound_ptr == NULL) {
        e->storage = *val;
        return ODX_OK;
    }
    if (e->atomic_rw != NULL) {
        odx_link_val_t tmp = *val;
        if (!e->atomic_rw(e->bound_ptr, true, &tmp)) { return ODX_ERR_INVALID_ARG; }
        e->storage = *val;
        return ODX_OK;
    }
    odx_status_t wst = odx_link_write_direct_val(e, val);
    if (wst == ODX_OK) { e->storage = *val; }
    return wst;
}

static odx_status_t odx_link_val_to_enum_i64(const odx_link_val_t *val, int64_t *out_iv, bool *out_nonneg) {
    *out_nonneg = false;
    if (val->type == (uint8_t)ODX_VAL_I32) {
        *out_iv = (int64_t)val->v.i32;
    } else if (val->type == (uint8_t)ODX_VAL_U32) {
        *out_iv = (int64_t)val->v.u32;
    } else if (val->type == (uint8_t)ODX_VAL_I64) {
        *out_iv = val->v.i64;
    } else if (val->type == (uint8_t)ODX_VAL_U64) {
        if (val->v.u64 > (uint64_t)INT64_MAX) { return ODX_ERR_OUT_OF_RANGE; }
        *out_iv = (int64_t)val->v.u64;
        *out_nonneg = true;
    } else {
        return ODX_ERR_OUT_OF_RANGE;
    }
    return ODX_OK;
}

static odx_status_t odx_link_check_enum_limit(const odx_link_entry_t *e, const odx_link_val_t *val) {
    int64_t iv = 0;
    bool require_nonneg = false;
    odx_status_t st = odx_link_val_to_enum_i64(val, &iv, &require_nonneg);
    if (st != ODX_OK) { return st; }
    for (uint8_t i = 0U; i < e->enum_desc->count; ++i) {
        int64_t ev = e->enum_desc->items[i].val;
        if ((!require_nonneg || (ev >= 0)) && (ev == iv)) { return ODX_OK; }
    }
    return ODX_ERR_OUT_OF_RANGE;
}

static int64_t odx_link_read_signed_val(uint8_t val_type, const odx_link_val_t *v) {
    if (val_type == (uint8_t)ODX_VAL_BOOL) { return (int64_t)v->v.b; }
    if (val_type == (uint8_t)ODX_VAL_I32) { return (int64_t)v->v.i32; }
    return v->v.i64;
}

static odx_status_t odx_link_check_int_minmax(const odx_link_entry_t *e, const odx_link_val_t *val) {
    if ((e->val_type == (uint8_t)ODX_VAL_U32) || (e->val_type == (uint8_t)ODX_VAL_U64)) {
        uint64_t v = (e->val_type == (uint8_t)ODX_VAL_U32) ? (uint64_t)val->v.u32 : val->v.u64;
        uint64_t lo = (e->val_type == (uint8_t)ODX_VAL_U32) ? (uint64_t)e->min_val.v.u32 : e->min_val.v.u64;
        uint64_t hi = (e->val_type == (uint8_t)ODX_VAL_U32) ? (uint64_t)e->max_val.v.u32 : e->max_val.v.u64;
        return ((v >= lo) && (v <= hi)) ? ODX_OK : ODX_ERR_OUT_OF_RANGE;
    }
    int64_t v = odx_link_read_signed_val(e->val_type, val);
    int64_t lo = odx_link_read_signed_val(e->val_type, &e->min_val);
    int64_t hi = odx_link_read_signed_val(e->val_type, &e->max_val);
    return ((v >= lo) && (v <= hi)) ? ODX_OK : ODX_ERR_OUT_OF_RANGE;
}

static odx_status_t odx_link_check_float_minmax(const odx_link_entry_t *e, const odx_link_val_t *val) {
    if (e->val_type == (uint8_t)ODX_VAL_F32) {
        return ((val->v.f32 >= e->min_val.v.f32) && (val->v.f32 <= e->max_val.v.f32)) ? ODX_OK : ODX_ERR_OUT_OF_RANGE;
    }
    return ((val->v.f64 >= e->min_val.v.f64) && (val->v.f64 <= e->max_val.v.f64)) ? ODX_OK : ODX_ERR_OUT_OF_RANGE;
}

static odx_status_t odx_link_check_minmax(const odx_link_entry_t *e, const odx_link_val_t *val) {
    if ((e->val_type == (uint8_t)ODX_VAL_F32) || (e->val_type == (uint8_t)ODX_VAL_F64)) {
        return odx_link_check_float_minmax(e, val);
    }
    if ((e->val_type == (uint8_t)ODX_VAL_BOOL) || odx_link_is_int_val(e->val_type)) {
        return odx_link_check_int_minmax(e, val);
    }
    return ODX_ERR_INVALID_ARG;
}

odx_status_t odx_link_check_limits(const odx_link_entry_t *e, const odx_link_val_t *val) {
    if ((e == NULL) || (val == NULL) || (e->val_type != val->type)) { return ODX_ERR_INVALID_ARG; }
    odx_status_t bst = odx_link_check_bound_size_range(e->val_type, e->bound_size, val);
    if (bst != ODX_OK) { return bst; }
    if (e->enum_desc != NULL) {
        odx_status_t est = odx_link_check_enum_limit(e, val);
        if (est != ODX_OK) { return est; }
    }
    if ((e->flags & ODX_LINK_LIMITS) == 0U) { return ODX_OK; }
    return odx_link_check_minmax(e, val);
}

odx_status_t odx_link_entry_read_val(const odx_link_entry_t *e, odx_link_val_t *out) {
    return odx_link_read_entry_val(e, out);
}

odx_status_t odx_link_entry_write_val(odx_link_entry_t *e, const odx_link_val_t *val) {
    return odx_link_write_entry_val(e, val);
}

odx_status_t odx_link_entry_check_limits(const odx_link_entry_t *e, const odx_link_val_t *val) {
    return odx_link_check_limits(e, val);
}

static odx_status_t odx_link_conv_signed(const odx_link_val_t *src, uint8_t target_type, odx_link_val_t *dst) {
    int64_t v = 0;
    if (src->type == (uint8_t)ODX_VAL_I32) {
        v = (int64_t)src->v.i32;
    } else if (src->type == (uint8_t)ODX_VAL_I64) {
        v = src->v.i64;
    } else if (src->type == (uint8_t)ODX_VAL_U32) {
        v = (int64_t)src->v.u32;
    } else if (src->type == (uint8_t)ODX_VAL_U64) {
        if (src->v.u64 > (uint64_t)INT64_MAX) { return ODX_ERR_REJECTED; }
        v = (int64_t)src->v.u64;
    } else {
        return ODX_ERR_CBOR_TYPE;
    }
    if (target_type == (uint8_t)ODX_VAL_I32) {
        if ((v < (int64_t)INT32_MIN) || (v > (int64_t)INT32_MAX)) { return ODX_ERR_REJECTED; }
        dst->v.i32 = (int32_t)v;
    } else {
        dst->v.i64 = v;
    }
    return ODX_OK;
}

static odx_status_t odx_link_conv_unsigned(const odx_link_val_t *src, uint8_t target_type, odx_link_val_t *dst) {
    uint64_t u = 0ULL;
    if (src->type == (uint8_t)ODX_VAL_U32) {
        u = (uint64_t)src->v.u32;
    } else if (src->type == (uint8_t)ODX_VAL_U64) {
        u = src->v.u64;
    } else if ((src->type == (uint8_t)ODX_VAL_I32) && (src->v.i32 >= 0)) {
        u = (uint64_t)src->v.i32;
    } else if ((src->type == (uint8_t)ODX_VAL_I64) && (src->v.i64 >= 0)) {
        u = (uint64_t)src->v.i64;
    } else {
        return ODX_ERR_CBOR_TYPE;
    }
    if (target_type == (uint8_t)ODX_VAL_U32) {
        if (u > (uint64_t)UINT32_MAX) { return ODX_ERR_REJECTED; }
        dst->v.u32 = (uint32_t)u;
    } else {
        dst->v.u64 = u;
    }
    return ODX_OK;
}

static odx_status_t odx_link_conv_float(const odx_link_val_t *src, uint8_t target_type, odx_link_val_t *dst) {
    double d = 0.0;
    if (src->type == (uint8_t)ODX_VAL_F32) {
        d = (double)src->v.f32;
    } else if (src->type == (uint8_t)ODX_VAL_F64) {
        d = src->v.f64;
    } else {
        return ODX_ERR_CBOR_TYPE;
    }
    if (target_type == (uint8_t)ODX_VAL_F32) {
        if (!odx_is_finite_f64(d) || (d < -(double)FLT_MAX) || (d > (double)FLT_MAX)) { return ODX_ERR_NOT_FINITE; }
        dst->v.f32 = (float)d;
    } else {
        dst->v.f64 = d;
    }
    return ODX_OK;
}

static bool odx_link_val_convert_args_ok(const odx_link_val_t *src, uint8_t target_type, const odx_link_val_t *dst) {
    return (src != NULL) && (dst != NULL) && odx_link_val_type_valid(src->type) && odx_link_val_type_valid(target_type);
}

odx_status_t odx_link_val_convert(const odx_link_val_t *src, uint8_t target_type, odx_link_val_t *dst) {
    if (!odx_link_val_convert_args_ok(src, target_type, dst)) { return ODX_ERR_INVALID_ARG; }
    if (!odx_link_val_is_finite(src)) { return ODX_ERR_NOT_FINITE; }
    memset(dst, 0, sizeof(*dst));
    dst->type = target_type;
    if (src->type == target_type) {
        *dst = *src;
        return ODX_OK;
    }
    if (target_type == (uint8_t)ODX_VAL_BOOL) { return ODX_ERR_CBOR_TYPE; }
    if ((target_type == (uint8_t)ODX_VAL_I32) || (target_type == (uint8_t)ODX_VAL_I64)) {
        return odx_link_conv_signed(src, target_type, dst);
    }
    if ((target_type == (uint8_t)ODX_VAL_U32) || (target_type == (uint8_t)ODX_VAL_U64)) {
        return odx_link_conv_unsigned(src, target_type, dst);
    }
    return odx_link_conv_float(src, target_type, dst);
}
