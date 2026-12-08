/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_schema.h
 * @brief Self-describing telemetry struct descriptors, compile-time guards, and CBOR manifest
 * codecs.
 */
#ifndef ODX_SCHEMA_H
#define ODX_SCHEMA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ordatrix/odx_types.h"

#ifdef __cplusplus
#include <type_traits>
extern "C" {
#endif

/// @brief Maximum number of fields permitted in one Ordatrix schema descriptor.
#define ODX_SCHEMA_MAX_FIELDS 64U
/// @brief Maximum field name buffer length including trailing NUL terminator.
#define ODX_SCHEMA_NAME_MAX 32U

/** @brief Primitive wire types supported inside fixed-stride telemetry schema descriptors. */
typedef enum {
    ODX_FIELD_U8 = 1,
    ODX_FIELD_I8 = 2,
    ODX_FIELD_U16 = 3,
    ODX_FIELD_I16 = 4,
    ODX_FIELD_U32 = 5,
    ODX_FIELD_I32 = 6,
    ODX_FIELD_U64 = 7,
    ODX_FIELD_I64 = 8,
    ODX_FIELD_F32 = 9,
    ODX_FIELD_F64 = 10,
    ODX_FIELD_BITMASK = 11,
    ODX_FIELD_BYTES = 12
} odx_field_type_t;

/** @brief Metadata entry describing a single wire field in a telemetry record. */
typedef struct {
    uint16_t field_id;              /**< Numeric field identifier inside schema. */
    uint8_t type;                   /**< Wire field encoding (`odx_field_type_t`). */
    uint8_t reserved;               /**< Reserved alignment byte (must be `0`). */
    uint16_t offset;                /**< Byte offset within fixed packed telemetry record. */
    uint16_t size;                  /**< Fixed field byte width (`1..65535`). */
    char name[ODX_SCHEMA_NAME_MAX]; /**< Null-terminated ASCII field name. */
} odx_field_desc_t;

/** @brief Telemetry record schema manifest with deterministic CRC-32C-derived `schema_id`. */
typedef struct {
    uint16_t schema_id;             /**< Deterministic non-zero CRC-32C hash ID (`>= 1`). */
    uint16_t rec_size;              /**< Exact packed Little-Endian record byte width. */
    uint16_t field_count;           /**< Number of valid descriptors in `fields`. */
    const odx_field_desc_t *fields; /**< Immutable ordered array of field descriptors. */
} odx_schema_desc_t;

/** @brief Tagged value returned by `odx_schema_read_field`. */
typedef struct {
    uint8_t type; /**< Decoded `odx_field_type_t` tag identifying active union member. */
    union {
        uint64_t u64; /**< Unsigned integer / bitmask scalar value (`U8`/`U16`/`U32`/`U64`/`BITMASK`). */
        int64_t i64;  /**< Signed integer scalar value (`I8`/`I16`/`I32`/`I64`). */
        float f32;    /**< Validated finite IEEE-754 binary32 value (`F32`). */
        double f64;   /**< Validated finite IEEE-754 binary64 value (`F64`). */
        struct {
            const uint8_t *ptr; /**< Borrowed pointer into unpacked byte array slice. */
            uint16_t len;       /**< Byte slice length. */
        } bytes;                /**< Fixed byte array member (`BYTES`). */
    } v;                        /**< Discriminated scalar/byte value payload. */
} odx_field_val_t;

/** @brief Return the fixed wire byte width for scalar field `type`, or 0 for variable-size types.
 */
uint16_t odx_field_type_default_size(odx_field_type_t type);
/** @brief Derive deterministic non-zero 16-bit `schema_id` from record size and ordered field list.
 */
uint16_t odx_schema_compute_id(uint16_t rec_size, const odx_field_desc_t *fields, uint16_t field_count);

/** @brief Validate fields, compute canonical `schema_id`, and populate `out`. */
odx_status_t odx_schema_init(odx_schema_desc_t *out, uint16_t rec_size, const odx_field_desc_t *fields,
                             uint16_t field_count);

#if !defined(__cplusplus) && (defined(__GNUC__) || defined(__clang__))
/// @brief Compile-time element count macro rejecting bare pointer decay in C11.
#define ODX_ARRAY_LEN(arr)                                                                                             \
    ((uint16_t)((sizeof(arr) / sizeof((arr)[0])) +                                                                     \
                0U * (__extension__ sizeof(                                                                            \
                         char[!__builtin_types_compatible_p(__typeof__(arr), __typeof__(&(arr)[0])) ? 1 : -1]))))
#else
/// @brief Compile-time element count macro for fixed-size arrays.
#define ODX_ARRAY_LEN(arr) ODX_CAST_(uint16_t, sizeof(arr) / sizeof((arr)[0]))
#endif

#ifdef __cplusplus
/// @brief Compute `sizeof` of `member` inside `struct_type`.
#define ODX_MEMBER_SIZE(struct_type, member) (sizeof(static_cast<const struct_type *>(nullptr)->member))
#else
/// @brief Compute `sizeof` of `member` inside `struct_type`.
#define ODX_MEMBER_SIZE(struct_type, member) (sizeof(((const struct_type *)0)->member))
#endif

#if !defined(__cplusplus) && defined(__STDC_VERSION__) && (__STDC_VERSION__ >= 201112L)
/// @brief Reject raw pointer members while allowing fixed-size `uint8_t[N]` / `char[N]` arrays.
#define ODX_FIELD_NOT_PTR(struct_type, member)                                                                         \
    _Generic(&(((const struct_type *)0)->member),                                                                      \
        const uint8_t *const *: 0U,                                                                                    \
        uint8_t *const *: 0U,                                                                                          \
        volatile uint8_t *const *: 0U,                                                                                 \
        const volatile uint8_t *const *: 0U,                                                                           \
        uint8_t *restrict const *: 0U,                                                                                 \
        const uint8_t *restrict const *: 0U,                                                                           \
        uint8_t *const volatile *: 0U,                                                                                 \
        const uint8_t *const volatile *: 0U,                                                                           \
        const char *const *: 0U,                                                                                       \
        char *const *: 0U,                                                                                             \
        volatile char *const *: 0U,                                                                                    \
        const volatile char *const *: 0U,                                                                              \
        char *restrict const *: 0U,                                                                                    \
        const char *restrict const *: 0U,                                                                              \
        char *const volatile *: 0U,                                                                                    \
        const char *const volatile *: 0U,                                                                              \
        const void *const *: 0U,                                                                                       \
        void *const *: 0U,                                                                                             \
        volatile void *const *: 0U,                                                                                    \
        const volatile void *const *: 0U,                                                                              \
        void *restrict const *: 0U,                                                                                    \
        const void *restrict const *: 0U,                                                                              \
        default: 1U)

/// @brief Bitmask of `odx_field_type_t` values compatible with `struct_type::member`.
#define ODX_FIELD_ALLOWED_MASK(struct_type, member)                                                                    \
    _Generic((((const struct_type *)0)->member),                                                                       \
        _Bool: 0U,                                                                                                     \
        uint8_t: (1U << (uint32_t)ODX_FIELD_U8) | (1U << (uint32_t)ODX_FIELD_BITMASK),                                 \
        int8_t: (1U << (uint32_t)ODX_FIELD_I8),                                                                        \
        uint16_t: (1U << (uint32_t)ODX_FIELD_U16) | (1U << (uint32_t)ODX_FIELD_BITMASK),                               \
        int16_t: (1U << (uint32_t)ODX_FIELD_I16),                                                                      \
        uint32_t: (1U << (uint32_t)ODX_FIELD_U32) | (1U << (uint32_t)ODX_FIELD_BITMASK),                               \
        int32_t: (1U << (uint32_t)ODX_FIELD_I32),                                                                      \
        uint64_t: (1U << (uint32_t)ODX_FIELD_U64) | (1U << (uint32_t)ODX_FIELD_BITMASK),                               \
        int64_t: (1U << (uint32_t)ODX_FIELD_I64),                                                                      \
        float: (1U << (uint32_t)ODX_FIELD_F32),                                                                        \
        double: (1U << (uint32_t)ODX_FIELD_F64),                                                                       \
        const uint8_t *: (1U << (uint32_t)ODX_FIELD_BYTES),                                                            \
        const char *: (1U << (uint32_t)ODX_FIELD_BYTES),                                                               \
        default: 0U)

/// @brief Validate C11 `_Generic` type compatibility between struct member and field type.
#define ODX_FIELD_TYPE_C_MATCH(struct_type, member, field_type)                                                        \
    ((((uint32_t)(field_type) >= 1U) && ((uint32_t)(field_type) <= 12U)) &&                                            \
     (ODX_FIELD_NOT_PTR(struct_type, member) != 0U) &&                                                                 \
     ((ODX_FIELD_ALLOWED_MASK(struct_type, member) & (1U << ((uint32_t)(field_type) & 15U))) != 0U))
#elif defined(__cplusplus)
/// @brief Reject raw pointer members in C++20 builds while validating fixed arrays/scalars.
#define ODX_FIELD_TYPE_C_MATCH(struct_type, member, field_type)                                                        \
    (!std::is_pointer_v<std::remove_reference_t<decltype(static_cast<const struct_type *>(nullptr)->member)>>)
#else
/// @brief Validate C11 type compatibility (always true in non-C11 builds).
#define ODX_FIELD_TYPE_C_MATCH(struct_type, member, field_type) (1)
#endif

/// @brief Check whether wire size `sz` is valid for `field_type`.
#define ODX_FIELD_TYPE_SIZE_MATCH(field_type, sz)                                                                      \
    ((((field_type) == ODX_FIELD_U8) && ((sz) == 1U)) || (((field_type) == ODX_FIELD_I8) && ((sz) == 1U)) ||           \
     (((field_type) == ODX_FIELD_U16) && ((sz) == 2U)) || (((field_type) == ODX_FIELD_I16) && ((sz) == 2U)) ||         \
     (((field_type) == ODX_FIELD_U32) && ((sz) == 4U)) || (((field_type) == ODX_FIELD_I32) && ((sz) == 4U)) ||         \
     (((field_type) == ODX_FIELD_F32) && ((sz) == 4U)) || (((field_type) == ODX_FIELD_U64) && ((sz) == 8U)) ||         \
     (((field_type) == ODX_FIELD_I64) && ((sz) == 8U)) || (((field_type) == ODX_FIELD_F64) && ((sz) == 8U)) ||         \
     (((field_type) == ODX_FIELD_BITMASK) && (((sz) == 1U) || ((sz) == 2U) || ((sz) == 4U) || ((sz) == 8U))) ||        \
     (((field_type) == ODX_FIELD_BYTES) && ((sz) >= 1U) && ((sz) <= 0xFFFFU)))

/// @brief Compile-time assertion verifying member type and size against `field_type`.
#define ODX_FIELD_ASSERT(struct_type, member, field_type)                                                              \
    ODX_STATIC_ASSERT(ODX_FIELD_TYPE_SIZE_MATCH((field_type), ODX_MEMBER_SIZE(struct_type, member)) &&                 \
                          ODX_FIELD_TYPE_C_MATCH(struct_type, member, (field_type)),                                   \
                      "Ordatrix field type/size mismatch")

/** @cond INTERNAL */
#define ODX_FIELD_VALID_(struct_type, member, field_type, field_name)                                                  \
    (ODX_FIELD_TYPE_SIZE_MATCH((field_type), ODX_MEMBER_SIZE(struct_type, member)) &&                                  \
     ODX_FIELD_TYPE_C_MATCH(struct_type, member, (field_type)) && (sizeof(field_name) >= 2U) &&                        \
     (sizeof(field_name) <= ODX_SCHEMA_NAME_MAX) && (offsetof(struct_type, member) <= 0xFFFFU) &&                      \
     (sizeof(struct_type) <= 0xFFFFU))

#define ODX_FIELD_CHECK_(struct_type, member, field_type, field_name)                                                  \
    (0U * sizeof(char[ODX_FIELD_VALID_(struct_type, member, field_type, field_name) ? 1 : -1]))
/** @endcond */

/// @brief Construct an `odx_field_desc_t` initializer with explicit wire name and compile-time
/// checks.
/* clang-format off */
#define ODX_FIELD_NAMED(struct_type, member, field_id, field_type, field_name)                                         \
    {ODX_CAST_(uint16_t, field_id),                                                                                    \
     ODX_CAST_(uint8_t, field_type),                                                                                   \
     0U,                                                                                                               \
     ODX_CAST_(uint16_t,                                                                                               \
               offsetof(struct_type, member) + ODX_FIELD_CHECK_(struct_type, member, field_type, field_name)),         \
     ODX_CAST_(uint16_t, ODX_MEMBER_SIZE(struct_type, member)),                                                        \
     field_name}
/* clang-format on */

/// @brief Construct an `odx_field_desc_t` initializer using `#member` as the field name.
#define ODX_FIELD(struct_type, member, field_id, field_type)                                                           \
    ODX_FIELD_NAMED(struct_type, member, field_id, field_type, #member)

/// @brief Initialize `schema_ptr` from C struct `struct_type` and fixed array `fields_arr`.
#define ODX_SCHEMA_INIT_FOR(schema_ptr, struct_type, fields_arr)                                                       \
    odx_schema_init((schema_ptr), ODX_CAST_(uint16_t, sizeof(struct_type)), (fields_arr), ODX_ARRAY_LEN(fields_arr))

/** @brief Validate structural bounds, unique field IDs/names, offsets, and canonical `schema_id`.
 */
odx_status_t odx_schema_validate(const odx_schema_desc_t *schema);

/** @brief Serialize `schema` into a self-describing CBOR manifest payload. */
odx_status_t odx_schema_encode_cbor(const odx_schema_desc_t *schema, uint8_t *out, size_t out_cap, size_t *out_len);

/** @brief Decode and validate a CBOR manifest into `fields_buf` and `out_schema`. */
odx_status_t odx_schema_decode_cbor(const uint8_t *buf, size_t len, odx_field_desc_t *fields_buf, uint16_t fields_cap,
                                    odx_schema_desc_t *out_schema);

/** @brief Look up a field index in `schema` by NUL-terminated `name`. */
odx_status_t odx_schema_find_field(const odx_schema_desc_t *schema, const char *name, uint16_t *out_idx);

/** @brief Extract and validate one typed field value from serialized record `rec`. */
odx_status_t odx_schema_read_field(const odx_schema_desc_t *schema, uint16_t field_idx, const uint8_t *rec,
                                   uint16_t rec_len, odx_field_val_t *out_val);

#ifdef __cplusplus
}
#endif

#endif /* ODX_SCHEMA_H */
