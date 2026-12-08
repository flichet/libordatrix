/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_cbor.h"

#include <string.h>

#include "ordatrix/odx_endian.h"

static size_t odx_cbor_head_size(uint64_t arg) {
    if (arg <= 23ULL) { return 1U; }
    if (arg <= 0xFFULL) { return 2U; }
    if (arg <= 0xFFFFULL) { return 3U; }
    if (arg <= 0xFFFFFFFFULL) { return 5U; }
    return 9U;
}

static void odx_cbor_write_head(uint8_t *dst, uint8_t prefix, uint64_t arg, size_t needed) {
    if (needed == 1U) {
        dst[0] = (uint8_t)(prefix | (uint8_t)arg);
    } else if (needed == 2U) {
        dst[0] = (uint8_t)(prefix | 24U);
        dst[1] = (uint8_t)arg;
    } else if (needed == 3U) {
        dst[0] = (uint8_t)(prefix | 25U);
        odx_be_write_u16(&dst[1], (uint16_t)arg);
    } else if (needed == 5U) {
        dst[0] = (uint8_t)(prefix | 26U);
        odx_be_write_u32(&dst[1], (uint32_t)arg);
    } else {
        dst[0] = (uint8_t)(prefix | 27U);
        odx_be_write_u64(&dst[1], arg);
    }
}

static odx_status_t odx_cbor_enc_head(odx_cbor_enc_t *enc, uint8_t major, uint64_t arg) {
    if ((enc == NULL) || (enc->buf == NULL)) { return ODX_ERR_INVALID_ARG; }
    const uint8_t prefix = (uint8_t)((major & 0x07U) << 5U);
    const size_t needed = odx_cbor_head_size(arg);
    if ((enc->len > enc->cap) || ((enc->cap - enc->len) < needed)) { return ODX_ERR_BUFFER_TOO_SMALL; }
    odx_cbor_write_head(enc->buf + enc->len, prefix, arg, needed);
    enc->len += needed;
    return ODX_OK;
}

void odx_cbor_enc_init(odx_cbor_enc_t *enc, uint8_t *buf, size_t cap) {
    if (enc == NULL) { return; }
    enc->buf = buf;
    enc->cap = cap;
    enc->len = 0U;
}

size_t odx_cbor_enc_size(const odx_cbor_enc_t *enc) { return (enc != NULL) ? enc->len : 0U; }

odx_status_t odx_cbor_enc_uint(odx_cbor_enc_t *enc, uint64_t val) { return odx_cbor_enc_head(enc, 0U, val); }

odx_status_t odx_cbor_enc_int(odx_cbor_enc_t *enc, int64_t val) {
    if (val >= 0) { return odx_cbor_enc_head(enc, 0U, (uint64_t)val); }
    uint64_t mag = (uint64_t)(-(val + 1));
    return odx_cbor_enc_head(enc, 1U, mag);
}

static odx_status_t odx_cbor_enc_str_major(odx_cbor_enc_t *enc, uint8_t major, const uint8_t *data, size_t len) {
    if ((enc == NULL) || (enc->buf == NULL) || ((len > 0U) && (data == NULL))) { return ODX_ERR_INVALID_ARG; }
    size_t saved_len = enc->len;
    odx_status_t st = odx_cbor_enc_head(enc, major, (uint64_t)len);
    if (st != ODX_OK) { return st; }
    if ((enc->cap - enc->len) < len) {
        enc->len = saved_len;
        return ODX_ERR_BUFFER_TOO_SMALL;
    }
    if (len > 0U) {
        memcpy(enc->buf + enc->len, data, len);
        enc->len += len;
    }
    return ODX_OK;
}

odx_status_t odx_cbor_enc_bytes(odx_cbor_enc_t *enc, const uint8_t *data, size_t len) {
    return odx_cbor_enc_str_major(enc, 2U, data, len);
}

odx_status_t odx_cbor_enc_text(odx_cbor_enc_t *enc, const char *str, size_t len) {
    return odx_cbor_enc_str_major(enc, 3U, (const uint8_t *)str, len);
}

odx_status_t odx_cbor_enc_cstr(odx_cbor_enc_t *enc, const char *cstr) {
    if (cstr == NULL) { return ODX_ERR_INVALID_ARG; }
    return odx_cbor_enc_text(enc, cstr, strlen(cstr));
}

odx_status_t odx_cbor_enc_array(odx_cbor_enc_t *enc, size_t count) {
    return odx_cbor_enc_head(enc, 4U, (uint64_t)count);
}

odx_status_t odx_cbor_enc_map(odx_cbor_enc_t *enc, size_t pairs) { return odx_cbor_enc_head(enc, 5U, (uint64_t)pairs); }

odx_status_t odx_cbor_enc_bool(odx_cbor_enc_t *enc, bool val) {
    if ((enc == NULL) || (enc->buf == NULL)) { return ODX_ERR_INVALID_ARG; }
    if ((enc->len > enc->cap) || ((enc->cap - enc->len) < 1U)) { return ODX_ERR_BUFFER_TOO_SMALL; }
    enc->buf[enc->len++] = val ? 0xF5U : 0xF4U;
    return ODX_OK;
}

odx_status_t odx_cbor_enc_null(odx_cbor_enc_t *enc) {
    if ((enc == NULL) || (enc->buf == NULL)) { return ODX_ERR_INVALID_ARG; }
    if ((enc->len > enc->cap) || ((enc->cap - enc->len) < 1U)) { return ODX_ERR_BUFFER_TOO_SMALL; }
    enc->buf[enc->len++] = 0xF6U;
    return ODX_OK;
}

odx_status_t odx_cbor_enc_f32(odx_cbor_enc_t *enc, float val) {
    if ((enc == NULL) || (enc->buf == NULL)) { return ODX_ERR_INVALID_ARG; }
    if (!odx_is_finite_f32(val)) { return ODX_ERR_NOT_FINITE; }
    if ((enc->len > enc->cap) || ((enc->cap - enc->len) < 5U)) { return ODX_ERR_BUFFER_TOO_SMALL; }
    enc->buf[enc->len] = 0xFAU;
    odx_f32_be_write(&enc->buf[enc->len + 1U], val);
    enc->len += 5U;
    return ODX_OK;
}

odx_status_t odx_cbor_enc_f64(odx_cbor_enc_t *enc, double val) {
    if ((enc == NULL) || (enc->buf == NULL)) { return ODX_ERR_INVALID_ARG; }
    if (!odx_is_finite_f64(val)) { return ODX_ERR_NOT_FINITE; }
    if ((enc->len > enc->cap) || ((enc->cap - enc->len) < 9U)) { return ODX_ERR_BUFFER_TOO_SMALL; }
    enc->buf[enc->len] = 0xFBU;
    odx_f64_be_write(&enc->buf[enc->len + 1U], val);
    enc->len += 9U;
    return ODX_OK;
}
