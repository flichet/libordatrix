/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_endian.h
 * @brief Alignment-safe Little-Endian, Big-Endian, and IEEE 754 finite-float helpers.
 */
#ifndef ODX_ENDIAN_H
#define ODX_ENDIAN_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "ordatrix/odx_types.h"

#ifdef __cplusplus
extern "C" {
#endif

ODX_STATIC_ASSERT(sizeof(float) == 4U, "IEEE 754 binary32 float must be 4 bytes");
ODX_STATIC_ASSERT(sizeof(double) == 8U, "IEEE 754 binary64 double must be 8 bytes");

/** @brief Decode an unaligned 16-bit Little-Endian unsigned integer. */
static inline uint16_t odx_le_read_u16(const uint8_t *src) {
    uint8_t b[2];
    memcpy(b, src, sizeof(b));
    return ODX_CAST_(uint16_t, ODX_CAST_(uint16_t, b[0]) | ODX_CAST_(uint16_t, ODX_CAST_(uint16_t, b[1]) << 8U));
}

/** @brief Encode a 16-bit unsigned integer into unaligned Little-Endian bytes. */
static inline void odx_le_write_u16(uint8_t *dst, uint16_t val) {
    uint8_t b[2];
    b[0] = ODX_CAST_(uint8_t, val & 0xFFU);
    b[1] = ODX_CAST_(uint8_t, (val >> 8U) & 0xFFU);
    memcpy(dst, b, sizeof(b));
}

/** @brief Decode an unaligned 32-bit Little-Endian unsigned integer. */
static inline uint32_t odx_le_read_u32(const uint8_t *src) {
    uint8_t b[4];
    memcpy(b, src, sizeof(b));
    return ODX_CAST_(uint32_t, b[0]) | (ODX_CAST_(uint32_t, b[1]) << 8U) | (ODX_CAST_(uint32_t, b[2]) << 16U) |
           (ODX_CAST_(uint32_t, b[3]) << 24U);
}

/** @brief Encode a 32-bit unsigned integer into unaligned Little-Endian bytes. */
static inline void odx_le_write_u32(uint8_t *dst, uint32_t val) {
    uint8_t b[4];
    b[0] = ODX_CAST_(uint8_t, val & 0xFFU);
    b[1] = ODX_CAST_(uint8_t, (val >> 8U) & 0xFFU);
    b[2] = ODX_CAST_(uint8_t, (val >> 16U) & 0xFFU);
    b[3] = ODX_CAST_(uint8_t, (val >> 24U) & 0xFFU);
    memcpy(dst, b, sizeof(b));
}

/** @brief Decode an unaligned 64-bit Little-Endian unsigned integer. */
static inline uint64_t odx_le_read_u64(const uint8_t *src) {
    uint8_t b[8];
    memcpy(b, src, sizeof(b));
    return ODX_CAST_(uint64_t, b[0]) | (ODX_CAST_(uint64_t, b[1]) << 8U) | (ODX_CAST_(uint64_t, b[2]) << 16U) |
           (ODX_CAST_(uint64_t, b[3]) << 24U) | (ODX_CAST_(uint64_t, b[4]) << 32U) |
           (ODX_CAST_(uint64_t, b[5]) << 40U) | (ODX_CAST_(uint64_t, b[6]) << 48U) | (ODX_CAST_(uint64_t, b[7]) << 56U);
}

/** @brief Encode a 64-bit unsigned integer into unaligned Little-Endian bytes. */
static inline void odx_le_write_u64(uint8_t *dst, uint64_t val) {
    uint8_t b[8];
    b[0] = ODX_CAST_(uint8_t, val & 0xFFU);
    b[1] = ODX_CAST_(uint8_t, (val >> 8U) & 0xFFU);
    b[2] = ODX_CAST_(uint8_t, (val >> 16U) & 0xFFU);
    b[3] = ODX_CAST_(uint8_t, (val >> 24U) & 0xFFU);
    b[4] = ODX_CAST_(uint8_t, (val >> 32U) & 0xFFU);
    b[5] = ODX_CAST_(uint8_t, (val >> 40U) & 0xFFU);
    b[6] = ODX_CAST_(uint8_t, (val >> 48U) & 0xFFU);
    b[7] = ODX_CAST_(uint8_t, (val >> 56U) & 0xFFU);
    memcpy(dst, b, sizeof(b));
}

/** @brief Decode an unaligned 16-bit Little-Endian signed integer. */
static inline int16_t odx_le_read_i16(const uint8_t *src) {
    uint16_t u = odx_le_read_u16(src);
    int16_t s = 0;
    memcpy(&s, &u, sizeof(s));
    return s;
}

/** @brief Encode a 16-bit signed integer into unaligned Little-Endian bytes. */
static inline void odx_le_write_i16(uint8_t *dst, int16_t val) {
    uint16_t u = 0U;
    memcpy(&u, &val, sizeof(u));
    odx_le_write_u16(dst, u);
}

/** @brief Decode an unaligned 32-bit Little-Endian signed integer. */
static inline int32_t odx_le_read_i32(const uint8_t *src) {
    uint32_t u = odx_le_read_u32(src);
    int32_t s = 0;
    memcpy(&s, &u, sizeof(s));
    return s;
}

/** @brief Encode a 32-bit signed integer into unaligned Little-Endian bytes. */
static inline void odx_le_write_i32(uint8_t *dst, int32_t val) {
    uint32_t u = 0U;
    memcpy(&u, &val, sizeof(u));
    odx_le_write_u32(dst, u);
}

/** @brief Decode an unaligned 64-bit Little-Endian signed integer. */
static inline int64_t odx_le_read_i64(const uint8_t *src) {
    uint64_t u = odx_le_read_u64(src);
    int64_t s = 0;
    memcpy(&s, &u, sizeof(s));
    return s;
}

/** @brief Encode a 64-bit signed integer into unaligned Little-Endian bytes. */
static inline void odx_le_write_i64(uint8_t *dst, int64_t val) {
    uint64_t u = 0U;
    memcpy(&u, &val, sizeof(u));
    odx_le_write_u64(dst, u);
}

/** @brief Decode an unaligned 16-bit Big-Endian unsigned integer. */
static inline uint16_t odx_be_read_u16(const uint8_t *src) {
    uint8_t b[2];
    memcpy(b, src, sizeof(b));
    return ODX_CAST_(uint16_t, ODX_CAST_(uint16_t, ODX_CAST_(uint16_t, b[0]) << 8U) | ODX_CAST_(uint16_t, b[1]));
}

/** @brief Encode a 16-bit unsigned integer into unaligned Big-Endian bytes. */
static inline void odx_be_write_u16(uint8_t *dst, uint16_t val) {
    uint8_t b[2];
    b[0] = ODX_CAST_(uint8_t, (val >> 8U) & 0xFFU);
    b[1] = ODX_CAST_(uint8_t, val & 0xFFU);
    memcpy(dst, b, sizeof(b));
}

/** @brief Decode an unaligned 32-bit Big-Endian unsigned integer. */
static inline uint32_t odx_be_read_u32(const uint8_t *src) {
    uint8_t b[4];
    memcpy(b, src, sizeof(b));
    return (ODX_CAST_(uint32_t, b[0]) << 24U) | (ODX_CAST_(uint32_t, b[1]) << 16U) | (ODX_CAST_(uint32_t, b[2]) << 8U) |
           ODX_CAST_(uint32_t, b[3]);
}

/** @brief Encode a 32-bit unsigned integer into unaligned Big-Endian bytes. */
static inline void odx_be_write_u32(uint8_t *dst, uint32_t val) {
    uint8_t b[4];
    b[0] = ODX_CAST_(uint8_t, (val >> 24U) & 0xFFU);
    b[1] = ODX_CAST_(uint8_t, (val >> 16U) & 0xFFU);
    b[2] = ODX_CAST_(uint8_t, (val >> 8U) & 0xFFU);
    b[3] = ODX_CAST_(uint8_t, val & 0xFFU);
    memcpy(dst, b, sizeof(b));
}

/** @brief Decode an unaligned 64-bit Big-Endian unsigned integer. */
static inline uint64_t odx_be_read_u64(const uint8_t *src) {
    uint8_t b[8];
    memcpy(b, src, sizeof(b));
    return (ODX_CAST_(uint64_t, b[0]) << 56U) | (ODX_CAST_(uint64_t, b[1]) << 48U) |
           (ODX_CAST_(uint64_t, b[2]) << 40U) | (ODX_CAST_(uint64_t, b[3]) << 32U) |
           (ODX_CAST_(uint64_t, b[4]) << 24U) | (ODX_CAST_(uint64_t, b[5]) << 16U) | (ODX_CAST_(uint64_t, b[6]) << 8U) |
           ODX_CAST_(uint64_t, b[7]);
}

/** @brief Encode a 64-bit unsigned integer into unaligned Big-Endian bytes. */
static inline void odx_be_write_u64(uint8_t *dst, uint64_t val) {
    uint8_t b[8];
    b[0] = ODX_CAST_(uint8_t, (val >> 56U) & 0xFFU);
    b[1] = ODX_CAST_(uint8_t, (val >> 48U) & 0xFFU);
    b[2] = ODX_CAST_(uint8_t, (val >> 40U) & 0xFFU);
    b[3] = ODX_CAST_(uint8_t, (val >> 32U) & 0xFFU);
    b[4] = ODX_CAST_(uint8_t, (val >> 24U) & 0xFFU);
    b[5] = ODX_CAST_(uint8_t, (val >> 16U) & 0xFFU);
    b[6] = ODX_CAST_(uint8_t, (val >> 8U) & 0xFFU);
    b[7] = ODX_CAST_(uint8_t, val & 0xFFU);
    memcpy(dst, b, sizeof(b));
}

/** @brief Decode an unaligned 16-bit Big-Endian signed integer. */
static inline int16_t odx_be_read_i16(const uint8_t *src) {
    uint16_t u = odx_be_read_u16(src);
    int16_t s = 0;
    memcpy(&s, &u, sizeof(s));
    return s;
}

/** @brief Encode a 16-bit signed integer into unaligned Big-Endian bytes. */
static inline void odx_be_write_i16(uint8_t *dst, int16_t val) {
    uint16_t u = 0U;
    memcpy(&u, &val, sizeof(u));
    odx_be_write_u16(dst, u);
}

/** @brief Decode an unaligned 32-bit Big-Endian signed integer. */
static inline int32_t odx_be_read_i32(const uint8_t *src) {
    uint32_t u = odx_be_read_u32(src);
    int32_t s = 0;
    memcpy(&s, &u, sizeof(s));
    return s;
}

/** @brief Encode a 32-bit signed integer into unaligned Big-Endian bytes. */
static inline void odx_be_write_i32(uint8_t *dst, int32_t val) {
    uint32_t u = 0U;
    memcpy(&u, &val, sizeof(u));
    odx_be_write_u32(dst, u);
}

/** @brief Decode an unaligned 64-bit Big-Endian signed integer. */
static inline int64_t odx_be_read_i64(const uint8_t *src) {
    uint64_t u = odx_be_read_u64(src);
    int64_t s = 0;
    memcpy(&s, &u, sizeof(s));
    return s;
}

/** @brief Encode a 64-bit signed integer into unaligned Big-Endian bytes. */
static inline void odx_be_write_i64(uint8_t *dst, int64_t val) {
    uint64_t u = 0U;
    memcpy(&u, &val, sizeof(u));
    odx_be_write_u64(dst, u);
}

/** @brief Return true when raw IEEE 754 binary32 bit pattern represents a finite float. */
static inline bool odx_is_finite_f32_bits(uint32_t bits) { return (bits & 0x7F800000U) != 0x7F800000U; }

/** @brief Return true when raw IEEE 754 binary64 bit pattern represents a finite double. */
static inline bool odx_is_finite_f64_bits(uint64_t bits) {
    return (bits & 0x7FF0000000000000ULL) != 0x7FF0000000000000ULL;
}

/** @brief Return true when `val` is neither NaN nor Infinity. */
static inline bool odx_is_finite_f32(float val) {
    uint32_t bits = 0U;
    memcpy(&bits, &val, sizeof(bits));
    return odx_is_finite_f32_bits(bits);
}

/** @brief Return true when `val` is neither NaN nor Infinity. */
static inline bool odx_is_finite_f64(double val) {
    uint64_t bits = 0U;
    memcpy(&bits, &val, sizeof(bits));
    return odx_is_finite_f64_bits(bits);
}

/** @brief Decode a finite Little-Endian IEEE 754 float (returns `ODX_ERR_NOT_FINITE` on NaN/Inf).
 */
static inline odx_status_t odx_f32_le_read(const uint8_t *src, float *out) {
    if ((src == NULL) || (out == NULL)) { return ODX_ERR_INVALID_ARG; }
    uint32_t bits = odx_le_read_u32(src);
    if (!odx_is_finite_f32_bits(bits)) { return ODX_ERR_NOT_FINITE; }
    memcpy(out, &bits, sizeof(*out));
    return ODX_OK;
}

/** @brief Encode a finite Little-Endian IEEE 754 float (`ODX_ERR_NOT_FINITE` on NaN/Inf). */
static inline odx_status_t odx_f32_le_write(uint8_t *dst, float val) {
    if (dst == NULL) { return ODX_ERR_INVALID_ARG; }
    uint32_t bits = 0U;
    memcpy(&bits, &val, sizeof(bits));
    if (!odx_is_finite_f32_bits(bits)) { return ODX_ERR_NOT_FINITE; }
    odx_le_write_u32(dst, bits);
    return ODX_OK;
}

/** @brief Decode a finite Little-Endian IEEE 754 double (`ODX_ERR_NOT_FINITE` on NaN/Inf). */
static inline odx_status_t odx_f64_le_read(const uint8_t *src, double *out) {
    if ((src == NULL) || (out == NULL)) { return ODX_ERR_INVALID_ARG; }
    uint64_t bits = odx_le_read_u64(src);
    if (!odx_is_finite_f64_bits(bits)) { return ODX_ERR_NOT_FINITE; }
    memcpy(out, &bits, sizeof(*out));
    return ODX_OK;
}

/** @brief Encode a finite Little-Endian IEEE 754 double (`ODX_ERR_NOT_FINITE` on NaN/Inf). */
static inline odx_status_t odx_f64_le_write(uint8_t *dst, double val) {
    if (dst == NULL) { return ODX_ERR_INVALID_ARG; }
    uint64_t bits = 0U;
    memcpy(&bits, &val, sizeof(bits));
    if (!odx_is_finite_f64_bits(bits)) { return ODX_ERR_NOT_FINITE; }
    odx_le_write_u64(dst, bits);
    return ODX_OK;
}

/** @brief Decode a finite Big-Endian IEEE 754 float (`ODX_ERR_NOT_FINITE` on NaN/Inf). */
static inline odx_status_t odx_f32_be_read(const uint8_t *src, float *out) {
    if ((src == NULL) || (out == NULL)) { return ODX_ERR_INVALID_ARG; }
    uint32_t bits = odx_be_read_u32(src);
    if (!odx_is_finite_f32_bits(bits)) { return ODX_ERR_NOT_FINITE; }
    memcpy(out, &bits, sizeof(*out));
    return ODX_OK;
}

/** @brief Encode a finite Big-Endian IEEE 754 float (`ODX_ERR_NOT_FINITE` on NaN/Inf). */
static inline odx_status_t odx_f32_be_write(uint8_t *dst, float val) {
    if (dst == NULL) { return ODX_ERR_INVALID_ARG; }
    uint32_t bits = 0U;
    memcpy(&bits, &val, sizeof(bits));
    if (!odx_is_finite_f32_bits(bits)) { return ODX_ERR_NOT_FINITE; }
    odx_be_write_u32(dst, bits);
    return ODX_OK;
}

/** @brief Decode a finite Big-Endian IEEE 754 double (`ODX_ERR_NOT_FINITE` on NaN/Inf). */
static inline odx_status_t odx_f64_be_read(const uint8_t *src, double *out) {
    if ((src == NULL) || (out == NULL)) { return ODX_ERR_INVALID_ARG; }
    uint64_t bits = odx_be_read_u64(src);
    if (!odx_is_finite_f64_bits(bits)) { return ODX_ERR_NOT_FINITE; }
    memcpy(out, &bits, sizeof(*out));
    return ODX_OK;
}

/** @brief Encode a finite Big-Endian IEEE 754 double (`ODX_ERR_NOT_FINITE` on NaN/Inf). */
static inline odx_status_t odx_f64_be_write(uint8_t *dst, double val) {
    if (dst == NULL) { return ODX_ERR_INVALID_ARG; }
    uint64_t bits = 0U;
    memcpy(&bits, &val, sizeof(bits));
    if (!odx_is_finite_f64_bits(bits)) { return ODX_ERR_NOT_FINITE; }
    odx_be_write_u64(dst, bits);
    return ODX_OK;
}

#ifdef __cplusplus
}
#endif

#endif /* ODX_ENDIAN_H */
