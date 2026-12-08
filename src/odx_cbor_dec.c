/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_cbor.h"

#include <limits.h>
#include <string.h>

#include "ordatrix/odx_endian.h"

static size_t odx_cbor_head_extra_len(uint8_t ai) {
    if (ai < 24U) { return 1U; }
    if (ai == 24U) { return 2U; }
    if (ai == 25U) { return 3U; }
    if (ai == 26U) { return 5U; }
    if (ai == 27U) { return 9U; }
    return 0U;
}

static uint64_t odx_cbor_read_arg(const uint8_t *p, uint8_t ai) {
    if (ai < 24U) { return ai; }
    if (ai == 24U) { return p[1]; }
    if (ai == 25U) { return odx_be_read_u16(&p[1]); }
    if (ai == 26U) { return odx_be_read_u32(&p[1]); }
    return odx_be_read_u64(&p[1]);
}

static odx_status_t odx_cbor_dec_read_head(odx_cbor_dec_t *dec, uint8_t *out_major, uint8_t *out_ai,
                                           uint64_t *out_arg) {
    if ((dec == NULL) || (dec->buf == NULL)) { return ODX_ERR_INVALID_ARG; }
    if (dec->offset >= dec->len) { return ODX_ERR_CBOR_SYNTAX; }
    uint8_t ib = dec->buf[dec->offset];
    uint8_t major = (uint8_t)(ib >> 5U);
    uint8_t ai = (uint8_t)(ib & 0x1FU);
    size_t head_len = odx_cbor_head_extra_len(ai);
    if ((head_len == 0U) || ((dec->len - dec->offset) < head_len)) { return ODX_ERR_CBOR_SYNTAX; }

    *out_major = major;
    *out_ai = ai;
    *out_arg = odx_cbor_read_arg(&dec->buf[dec->offset], ai);
    dec->offset += head_len;
    return ODX_OK;
}

static odx_status_t odx_cbor_dec_expect_major(odx_cbor_dec_t *dec, uint8_t expect_major, uint64_t *out_arg,
                                              size_t *out_saved) {
    size_t saved = dec->offset;
    uint8_t major = 0U;
    uint8_t ai = 0U;
    uint64_t arg = 0ULL;
    odx_status_t st = odx_cbor_dec_read_head(dec, &major, &ai, &arg);
    if (st != ODX_OK) {
        dec->offset = saved;
        return st;
    }
    if (major != expect_major) {
        dec->offset = saved;
        return ODX_ERR_CBOR_TYPE;
    }
    *out_arg = arg;
    if (out_saved != NULL) { *out_saved = saved; }
    return ODX_OK;
}

static odx_status_t odx_cbor_decode_f16(uint16_t raw, float *out) {
    uint32_t sign = ((uint32_t)raw >> 15U) & 1U;
    uint32_t exp = ((uint32_t)raw >> 10U) & 0x1FU;
    uint32_t frac = (uint32_t)raw & 0x3FFU;

    if (exp == 0x1FU) { return ODX_ERR_NOT_FINITE; }
    if (exp == 0U) {
        if (frac == 0U) {
            uint32_t bits = sign << 31U;
            memcpy(out, &bits, sizeof(*out));
            return ODX_OK;
        }
        float val = (float)frac * (1.0F / 16777216.0F);
        *out = (sign != 0U) ? -val : val;
        return ODX_OK;
    }
    uint32_t f32_bits = (sign << 31U) | ((exp + 112U) << 23U) | (frac << 13U);
    memcpy(out, &f32_bits, sizeof(*out));
    return ODX_OK;
}

void odx_cbor_dec_init(odx_cbor_dec_t *dec, const uint8_t *buf, size_t len) {
    if (dec == NULL) { return; }
    dec->buf = buf;
    dec->len = len;
    dec->offset = 0U;
}

size_t odx_cbor_dec_remaining(const odx_cbor_dec_t *dec) {
    if ((dec == NULL) || (dec->offset > dec->len)) { return 0U; }
    return dec->len - dec->offset;
}

static odx_status_t odx_cbor_peek_simple(uint8_t ai, odx_cbor_type_t *out_type) {
    if ((ai == 20U) || (ai == 21U)) {
        *out_type = ODX_CBOR_TYPE_BOOL;
        return ODX_OK;
    }
    if (ai == 22U) {
        *out_type = ODX_CBOR_TYPE_NULL;
        return ODX_OK;
    }
    if ((ai == 25U) || (ai == 26U) || (ai == 27U)) {
        *out_type = ODX_CBOR_TYPE_FLOAT;
        return ODX_OK;
    }
    return ODX_ERR_CBOR_SYNTAX;
}

odx_status_t odx_cbor_dec_peek_type(const odx_cbor_dec_t *dec, odx_cbor_type_t *out_type) {
    if ((dec == NULL) || (dec->buf == NULL) || (out_type == NULL)) { return ODX_ERR_INVALID_ARG; }
    if (dec->offset >= dec->len) { return ODX_ERR_CBOR_SYNTAX; }
    uint8_t ib = dec->buf[dec->offset];
    uint8_t major = (uint8_t)(ib >> 5U);
    static const odx_cbor_type_t k_major_types[6] = {ODX_CBOR_TYPE_UINT, ODX_CBOR_TYPE_NEGINT, ODX_CBOR_TYPE_BYTES,
                                                     ODX_CBOR_TYPE_TEXT, ODX_CBOR_TYPE_ARRAY,  ODX_CBOR_TYPE_MAP};
    if (major < 6U) {
        *out_type = k_major_types[major];
        return ODX_OK;
    }
    if (major == 7U) { return odx_cbor_peek_simple((uint8_t)(ib & 0x1FU), out_type); }
    return ODX_ERR_CBOR_SYNTAX;
}

odx_status_t odx_cbor_dec_get_uint(odx_cbor_dec_t *dec, uint64_t *out) {
    if ((dec == NULL) || (out == NULL)) { return ODX_ERR_INVALID_ARG; }
    uint64_t arg = 0ULL;
    odx_status_t st = odx_cbor_dec_expect_major(dec, 0U, &arg, NULL);
    if (st == ODX_OK) { *out = arg; }
    return st;
}

odx_status_t odx_cbor_dec_get_int(odx_cbor_dec_t *dec, int64_t *out) {
    if ((dec == NULL) || (out == NULL)) { return ODX_ERR_INVALID_ARG; }
    size_t saved = dec->offset;
    uint8_t major = 0U;
    uint8_t ai = 0U;
    uint64_t arg = 0ULL;
    odx_status_t st = odx_cbor_dec_read_head(dec, &major, &ai, &arg);
    if (st != ODX_OK) {
        dec->offset = saved;
        return st;
    }
    if ((major == 0U) && (arg <= (uint64_t)INT64_MAX)) {
        *out = (int64_t)arg;
        return ODX_OK;
    }
    if ((major == 1U) && (arg <= (uint64_t)INT64_MAX)) {
        *out = -(int64_t)arg - 1;
        return ODX_OK;
    }
    dec->offset = saved;
    return ODX_ERR_CBOR_TYPE;
}

static odx_status_t odx_cbor_dec_get_str_major(odx_cbor_dec_t *dec, uint8_t expect_major, const uint8_t **out_ptr,
                                               size_t *out_len) {
    if ((dec == NULL) || (out_ptr == NULL) || (out_len == NULL)) { return ODX_ERR_INVALID_ARG; }
    size_t saved = 0U;
    uint64_t arg = 0ULL;
    odx_status_t st = odx_cbor_dec_expect_major(dec, expect_major, &arg, &saved);
    if (st != ODX_OK) { return st; }
    size_t rem = dec->len - dec->offset;
    if (arg > (uint64_t)rem) {
        dec->offset = saved;
        return ODX_ERR_CBOR_SYNTAX;
    }
    *out_len = (size_t)arg;
    *out_ptr = (arg > 0ULL) ? (dec->buf + dec->offset) : NULL;
    dec->offset += (size_t)arg;
    return ODX_OK;
}

odx_status_t odx_cbor_dec_get_bytes(odx_cbor_dec_t *dec, const uint8_t **out_ptr, size_t *out_len) {
    return odx_cbor_dec_get_str_major(dec, 2U, out_ptr, out_len);
}

odx_status_t odx_cbor_dec_get_text(odx_cbor_dec_t *dec, const char **out_ptr, size_t *out_len) {
    if (out_ptr == NULL) { return ODX_ERR_INVALID_ARG; }
    const uint8_t *raw = NULL;
    odx_status_t st = odx_cbor_dec_get_str_major(dec, 3U, &raw, out_len);
    if (st == ODX_OK) { *out_ptr = (const char *)raw; }
    return st;
}

odx_status_t odx_cbor_dec_get_array(odx_cbor_dec_t *dec, size_t *out_count) {
    if ((dec == NULL) || (out_count == NULL)) { return ODX_ERR_INVALID_ARG; }
    size_t saved = 0U;
    uint64_t arg = 0ULL;
    odx_status_t st = odx_cbor_dec_expect_major(dec, 4U, &arg, &saved);
    if (st != ODX_OK) { return st; }
    if (arg > (uint64_t)(dec->len - dec->offset)) {
        dec->offset = saved;
        return ODX_ERR_CBOR_SYNTAX;
    }
    *out_count = (size_t)arg;
    return ODX_OK;
}

odx_status_t odx_cbor_dec_get_map(odx_cbor_dec_t *dec, size_t *out_pairs) {
    if ((dec == NULL) || (out_pairs == NULL)) { return ODX_ERR_INVALID_ARG; }
    size_t saved = 0U;
    uint64_t arg = 0ULL;
    odx_status_t st = odx_cbor_dec_expect_major(dec, 5U, &arg, &saved);
    if (st != ODX_OK) { return st; }
    if (arg > (uint64_t)((dec->len - dec->offset) / 2U)) {
        dec->offset = saved;
        return ODX_ERR_CBOR_SYNTAX;
    }
    *out_pairs = (size_t)arg;
    return ODX_OK;
}

odx_status_t odx_cbor_dec_get_bool(odx_cbor_dec_t *dec, bool *out) {
    if ((dec == NULL) || (dec->buf == NULL) || (out == NULL)) { return ODX_ERR_INVALID_ARG; }
    if (dec->offset >= dec->len) { return ODX_ERR_CBOR_SYNTAX; }
    uint8_t ib = dec->buf[dec->offset];
    if ((ib == 0xF4U) || (ib == 0xF5U)) {
        *out = (ib == 0xF5U);
        dec->offset++;
        return ODX_OK;
    }
    return ODX_ERR_CBOR_TYPE;
}

odx_status_t odx_cbor_dec_get_null(odx_cbor_dec_t *dec) {
    if ((dec == NULL) || (dec->buf == NULL)) { return ODX_ERR_INVALID_ARG; }
    if (dec->offset >= dec->len) { return ODX_ERR_CBOR_SYNTAX; }
    if (dec->buf[dec->offset] == 0xF6U) {
        dec->offset++;
        return ODX_OK;
    }
    return ODX_ERR_CBOR_TYPE;
}

odx_status_t odx_cbor_dec_get_f32(odx_cbor_dec_t *dec, float *out) {
    if ((dec == NULL) || (out == NULL)) { return ODX_ERR_INVALID_ARG; }
    size_t saved = dec->offset;
    uint8_t major = 0U;
    uint8_t ai = 0U;
    uint64_t arg = 0ULL;
    odx_status_t st = odx_cbor_dec_read_head(dec, &major, &ai, &arg);
    if (st != ODX_OK) {
        dec->offset = saved;
        return st;
    }
    if (major == 7U) {
        if (ai == 25U) {
            st = odx_cbor_decode_f16((uint16_t)arg, out);
            if (st != ODX_OK) { dec->offset = saved; }
            return st;
        }
        if (ai == 26U) {
            uint32_t bits = (uint32_t)arg;
            if (!odx_is_finite_f32_bits(bits)) {
                dec->offset = saved;
                return ODX_ERR_NOT_FINITE;
            }
            memcpy(out, &bits, sizeof(*out));
            return ODX_OK;
        }
    }
    dec->offset = saved;
    return ODX_ERR_CBOR_TYPE;
}

static odx_status_t odx_cbor_dec_get_f64_via_f32(odx_cbor_dec_t *dec, size_t saved, double *out) {
    dec->offset = saved;
    float f32 = 0.0F;
    odx_status_t st = odx_cbor_dec_get_f32(dec, &f32);
    if (st == ODX_OK) { *out = (double)f32; }
    return st;
}

static odx_status_t odx_cbor_dec_get_f64_body(odx_cbor_dec_t *dec, size_t saved, uint8_t ai, uint64_t arg,
                                              double *out) {
    if ((ai == 25U) || (ai == 26U)) { return odx_cbor_dec_get_f64_via_f32(dec, saved, out); }
    if ((ai != 27U) || !odx_is_finite_f64_bits(arg)) {
        dec->offset = saved;
        return (ai != 27U) ? ODX_ERR_CBOR_TYPE : ODX_ERR_NOT_FINITE;
    }
    memcpy(out, &arg, sizeof(*out));
    return ODX_OK;
}

odx_status_t odx_cbor_dec_get_f64(odx_cbor_dec_t *dec, double *out) {
    if ((dec == NULL) || (out == NULL)) { return ODX_ERR_INVALID_ARG; }
    size_t saved = dec->offset;
    uint8_t major = 0U;
    uint8_t ai = 0U;
    uint64_t arg = 0ULL;
    odx_status_t st = odx_cbor_dec_read_head(dec, &major, &ai, &arg);
    if ((st != ODX_OK) || (major != 7U)) {
        dec->offset = saved;
        return (st != ODX_OK) ? st : ODX_ERR_CBOR_TYPE;
    }
    return odx_cbor_dec_get_f64_body(dec, saved, ai, arg, out);
}

static odx_status_t odx_cbor_skip_simple(uint8_t ai, uint64_t arg) {
    if ((ai == 20U) || (ai == 21U) || (ai == 22U)) { return ODX_OK; }
    float f = 0.0F;
    if (ai == 25U) { return (odx_cbor_decode_f16((uint16_t)arg, &f) == ODX_OK) ? ODX_OK : ODX_ERR_NOT_FINITE; }
    if (ai == 26U) { return odx_is_finite_f32_bits((uint32_t)arg) ? ODX_OK : ODX_ERR_NOT_FINITE; }
    if (ai == 27U) { return odx_is_finite_f64_bits(arg) ? ODX_OK : ODX_ERR_NOT_FINITE; }
    return ODX_ERR_CBOR_SYNTAX;
}

static odx_status_t odx_cbor_skip_container(uint8_t major, uint64_t arg, size_t rem, size_t *stack, size_t *depth) {
    size_t limit = (major == 5U) ? (rem / 2U) : rem;
    if (arg > (uint64_t)limit) { return ODX_ERR_CBOR_SYNTAX; }
    if (arg > 0ULL) {
        if (*depth > ODX_CBOR_MAX_DEPTH) { return ODX_ERR_CBOR_DEPTH; }
        stack[(*depth)++] = (major == 5U) ? (size_t)(arg * 2ULL) : (size_t)arg;
    }
    return ODX_OK;
}

static odx_status_t odx_cbor_skip_step(odx_cbor_dec_t *dec, size_t *stack, size_t *depth) {
    uint8_t major = 0U;
    uint8_t ai = 0U;
    uint64_t arg = 0ULL;
    odx_status_t st = odx_cbor_dec_read_head(dec, &major, &ai, &arg);
    if (st != ODX_OK) { return st; }
    size_t rem = dec->len - dec->offset;
    if ((major == 2U) || (major == 3U)) {
        if (arg > (uint64_t)rem) { return ODX_ERR_CBOR_SYNTAX; }
        dec->offset += (size_t)arg;
        return ODX_OK;
    }
    if ((major == 4U) || (major == 5U)) { return odx_cbor_skip_container(major, arg, rem, stack, depth); }
    if (major == 7U) { return odx_cbor_skip_simple(ai, arg); }
    return (major < 2U) ? ODX_OK : ODX_ERR_CBOR_SYNTAX;
}

odx_status_t odx_cbor_dec_skip(odx_cbor_dec_t *dec) {
    if ((dec == NULL) || (dec->buf == NULL)) { return ODX_ERR_INVALID_ARG; }
    size_t saved = dec->offset;
    size_t stack[ODX_CBOR_MAX_DEPTH + 1U];
    size_t depth = 1U;
    stack[0] = 1U;
    while (depth > 0U) {
        if (stack[depth - 1U] == 0U) {
            depth--;
            continue;
        }
        stack[depth - 1U]--;
        odx_status_t st = odx_cbor_skip_step(dec, stack, &depth);
        if (st != ODX_OK) {
            dec->offset = saved;
            return st;
        }
    }
    return ODX_OK;
}

odx_status_t odx_cbor_validate(const uint8_t *buf, size_t len) {
    if (buf == NULL) { return ODX_ERR_INVALID_ARG; }
    if (len == 0U) { return ODX_ERR_CBOR_SYNTAX; }
    odx_cbor_dec_t dec;
    odx_cbor_dec_init(&dec, buf, len);
    odx_status_t st = odx_cbor_dec_skip(&dec);
    if (st != ODX_OK) { return st; }
    return (dec.offset == len) ? ODX_OK : ODX_ERR_CBOR_SYNTAX;
}
