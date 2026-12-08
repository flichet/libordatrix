/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_cbor.h
 * @brief Zero-allocation RFC 8949 micro-CBOR encoder, decoder, and strict validator.
 */
#ifndef ODX_CBOR_H
#define ODX_CBOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ordatrix/odx_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/// @brief Maximum nested container depth enforced during validation and skipping.
#define ODX_CBOR_MAX_DEPTH 8U

/** @brief High-level CBOR item category returned by `odx_cbor_dec_peek_type`. */
typedef enum {
    ODX_CBOR_TYPE_UINT = 0,
    ODX_CBOR_TYPE_NEGINT = 1,
    ODX_CBOR_TYPE_BYTES = 2,
    ODX_CBOR_TYPE_TEXT = 3,
    ODX_CBOR_TYPE_ARRAY = 4,
    ODX_CBOR_TYPE_MAP = 5,
    ODX_CBOR_TYPE_BOOL = 6,
    ODX_CBOR_TYPE_NULL = 7,
    ODX_CBOR_TYPE_FLOAT = 8
} odx_cbor_type_t;

/** @brief Caller-backed CBOR encoding cursor. */
typedef struct {
    uint8_t *buf; /**< Caller-supplied output buffer. */
    size_t cap;   /**< Output buffer capacity in bytes. */
    size_t len;   /**< Number of encoded CBOR bytes written so far. */
} odx_cbor_enc_t;

/** @brief Zero-copy CBOR decoding cursor over an immutable byte slice. */
typedef struct {
    const uint8_t *buf; /**< Immutable CBOR input buffer. */
    size_t len;         /**< Total byte length of `buf`. */
    size_t offset;      /**< Current zero-copy read cursor position. */
} odx_cbor_dec_t;

/** @brief Initialize `enc` to write into caller buffer `buf` of capacity `cap`. */
void odx_cbor_enc_init(odx_cbor_enc_t *enc, uint8_t *buf, size_t cap);
/** @brief Return the number of encoded bytes currently buffered in `enc`. */
size_t odx_cbor_enc_size(const odx_cbor_enc_t *enc);

/** @brief Encode an unsigned 64-bit integer. */
odx_status_t odx_cbor_enc_uint(odx_cbor_enc_t *enc, uint64_t val);
/** @brief Encode a signed 64-bit integer. */
odx_status_t odx_cbor_enc_int(odx_cbor_enc_t *enc, int64_t val);
/** @brief Encode a definite-length byte string. */
odx_status_t odx_cbor_enc_bytes(odx_cbor_enc_t *enc, const uint8_t *data, size_t len);
/** @brief Encode a definite-length UTF-8 text string of length `len`. */
odx_status_t odx_cbor_enc_text(odx_cbor_enc_t *enc, const char *str, size_t len);
/** @brief Encode a NUL-terminated C string as a CBOR text item. */
odx_status_t odx_cbor_enc_cstr(odx_cbor_enc_t *enc, const char *cstr);
/** @brief Encode a definite-length array header with `count` elements. */
odx_status_t odx_cbor_enc_array(odx_cbor_enc_t *enc, size_t count);
/** @brief Encode a definite-length map header with `pairs` key/value pairs. */
odx_status_t odx_cbor_enc_map(odx_cbor_enc_t *enc, size_t pairs);
/** @brief Encode a CBOR boolean simple value. */
odx_status_t odx_cbor_enc_bool(odx_cbor_enc_t *enc, bool val);
/** @brief Encode a CBOR null simple value. */
odx_status_t odx_cbor_enc_null(odx_cbor_enc_t *enc);
/** @brief Encode a finite IEEE 754 binary32 float (rejects `NaN` / `+/-Inf`). */
odx_status_t odx_cbor_enc_f32(odx_cbor_enc_t *enc, float val);
/** @brief Encode a finite IEEE 754 binary64 float (rejects `NaN` / `+/-Inf`). */
odx_status_t odx_cbor_enc_f64(odx_cbor_enc_t *enc, double val);

/** @brief Initialize `dec` over an input buffer `buf` of length `len`. */
void odx_cbor_dec_init(odx_cbor_dec_t *dec, const uint8_t *buf, size_t len);
/** @brief Return unread byte count remaining in `dec`. */
size_t odx_cbor_dec_remaining(const odx_cbor_dec_t *dec);
/** @brief Inspect the type of the next CBOR item without advancing `dec`. */
odx_status_t odx_cbor_dec_peek_type(const odx_cbor_dec_t *dec, odx_cbor_type_t *out_type);

/** @brief Decode an unsigned 64-bit integer. */
odx_status_t odx_cbor_dec_get_uint(odx_cbor_dec_t *dec, uint64_t *out);
/** @brief Decode a signed 64-bit integer. */
odx_status_t odx_cbor_dec_get_int(odx_cbor_dec_t *dec, int64_t *out);
/** @brief Decode a zero-copy slice pointing to a CBOR byte string. */
odx_status_t odx_cbor_dec_get_bytes(odx_cbor_dec_t *dec, const uint8_t **out_ptr, size_t *out_len);
/** @brief Decode a zero-copy slice pointing to a CBOR text string. */
odx_status_t odx_cbor_dec_get_text(odx_cbor_dec_t *dec, const char **out_ptr, size_t *out_len);
/** @brief Decode a definite-length array header and return its element count. */
odx_status_t odx_cbor_dec_get_array(odx_cbor_dec_t *dec, size_t *out_count);
/** @brief Decode a definite-length map header and return its pair count. */
odx_status_t odx_cbor_dec_get_map(odx_cbor_dec_t *dec, size_t *out_pairs);
/** @brief Decode a CBOR boolean simple value. */
odx_status_t odx_cbor_dec_get_bool(odx_cbor_dec_t *dec, bool *out);
/** @brief Consume a CBOR null simple value. */
odx_status_t odx_cbor_dec_get_null(odx_cbor_dec_t *dec);
/** @brief Decode a finite binary32 or binary16 float into `float`. */
odx_status_t odx_cbor_dec_get_f32(odx_cbor_dec_t *dec, float *out);
/** @brief Decode a finite binary64, binary32, or binary16 float into `double`. */
odx_status_t odx_cbor_dec_get_f64(odx_cbor_dec_t *dec, double *out);
/** @brief Skip one complete CBOR item (including nested containers up to `ODX_CBOR_MAX_DEPTH`). */
odx_status_t odx_cbor_dec_skip(odx_cbor_dec_t *dec);

/** @brief Strictly validate a complete single CBOR item (`ODX_CBOR_MAX_DEPTH`, finite floats, no
 * trailing bytes). */
odx_status_t odx_cbor_validate(const uint8_t *buf, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* ODX_CBOR_H */
