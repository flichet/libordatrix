/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_enum.h
 * @brief Zero-RAM compile-time `ODX_ENUM` descriptor definitions for C11 and C++20.
 */
#ifndef ODX_ENUM_H
#define ODX_ENUM_H

#include <stdint.h>

#include "ordatrix/odx_types.h"

#ifndef ODX_ENUM_NAME_MAX
/// @brief Maximum byte length including NUL of an `ODX_ENUM` type descriptor name.
#define ODX_ENUM_NAME_MAX 32U
#endif
#ifndef ODX_ENUM_MAX_ITEMS
/// @brief Maximum enumerator items supported by a single `ODX_ENUM` dictionary.
#define ODX_ENUM_MAX_ITEMS 32U
#endif

ODX_STATIC_ASSERT((ODX_ENUM_NAME_MAX >= 8U) && (ODX_ENUM_NAME_MAX <= 128U), "ODX_ENUM_NAME_MAX must be in [8..128]");
ODX_STATIC_ASSERT((ODX_ENUM_MAX_ITEMS >= 1U) && (ODX_ENUM_MAX_ITEMS <= 64U), "ODX_ENUM_MAX_ITEMS must be in [1..64]");

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Single named enumerator entry inside an `odx_enum_desc_t` dictionary. */
typedef struct {
    int64_t val;      /**< Signed 64-bit integer enumerator value. */
    const char *name; /**< Null-terminated enumerator identifier string. */
} odx_enum_item_t;

/** @brief Zero-RAM constant metadata descriptor attached to enumerated parameters and streams. */
typedef struct {
    const char *type_name;        /**< Null-terminated enum type identifier string. */
    const odx_enum_item_t *items; /**< Pointer to constant array of `count` enumerator entries. */
    uint8_t count;                /**< Number of valid entries in `items` (`1 .. ODX_ENUM_MAX_ITEMS`). */
} odx_enum_desc_t;

#ifdef __cplusplus
}
#endif

/** @cond INTERNAL */
#define ODX_ENUM_CAT2_(a, b) a##b
#define ODX_ENUM_CAT_(a, b) ODX_ENUM_CAT2_(a, b)
#define ODX_ENUM_EVAL_(x) x

#define ODX_ENUM_ARG_N_(_1, _2, _3, _4, _5, _6, _7, _8, _9, _10, _11, _12, _13, _14, _15, _16, _17, _18, _19, _20,     \
                        _21, _22, _23, _24, _25, _26, _27, _28, _29, _30, _31, _32, _33, _34, _35, _36, _37, _38, _39, \
                        _40, _41, _42, _43, _44, _45, _46, _47, _48, _49, _50, _51, _52, _53, _54, _55, _56, _57, _58, \
                        _59, _60, _61, _62, _63, _64, N, ...)                                                          \
    N
#define ODX_ENUM_NARG_I_(...)                                                                                          \
    ODX_ENUM_EVAL_(ODX_ENUM_ARG_N_(__VA_ARGS__, 64, 63, 62, 61, 60, 59, 58, 57, 56, 55, 54, 53, 52, 51, 50, 49, 48,    \
                                   47, 46, 45, 44, 43, 42, 41, 40, 39, 38, 37, 36, 35, 34, 33, 32, 31, 30, 29, 28, 27, \
                                   26, 25, 24, 23, 22, 21, 20, 19, 18, 17, 16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5,  \
                                   4, 3, 2, 1, 0))

#define ODX_ENUM_FE_1(M, x) M(x)
#define ODX_ENUM_FE_2(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_1(M, __VA_ARGS__))
#define ODX_ENUM_FE_3(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_2(M, __VA_ARGS__))
#define ODX_ENUM_FE_4(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_3(M, __VA_ARGS__))
#define ODX_ENUM_FE_5(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_4(M, __VA_ARGS__))
#define ODX_ENUM_FE_6(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_5(M, __VA_ARGS__))
#define ODX_ENUM_FE_7(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_6(M, __VA_ARGS__))
#define ODX_ENUM_FE_8(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_7(M, __VA_ARGS__))
#define ODX_ENUM_FE_9(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_8(M, __VA_ARGS__))
#define ODX_ENUM_FE_10(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_9(M, __VA_ARGS__))
#define ODX_ENUM_FE_11(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_10(M, __VA_ARGS__))
#define ODX_ENUM_FE_12(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_11(M, __VA_ARGS__))
#define ODX_ENUM_FE_13(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_12(M, __VA_ARGS__))
#define ODX_ENUM_FE_14(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_13(M, __VA_ARGS__))
#define ODX_ENUM_FE_15(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_14(M, __VA_ARGS__))
#define ODX_ENUM_FE_16(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_15(M, __VA_ARGS__))
#define ODX_ENUM_FE_17(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_16(M, __VA_ARGS__))
#define ODX_ENUM_FE_18(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_17(M, __VA_ARGS__))
#define ODX_ENUM_FE_19(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_18(M, __VA_ARGS__))
#define ODX_ENUM_FE_20(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_19(M, __VA_ARGS__))
#define ODX_ENUM_FE_21(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_20(M, __VA_ARGS__))
#define ODX_ENUM_FE_22(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_21(M, __VA_ARGS__))
#define ODX_ENUM_FE_23(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_22(M, __VA_ARGS__))
#define ODX_ENUM_FE_24(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_23(M, __VA_ARGS__))
#define ODX_ENUM_FE_25(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_24(M, __VA_ARGS__))
#define ODX_ENUM_FE_26(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_25(M, __VA_ARGS__))
#define ODX_ENUM_FE_27(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_26(M, __VA_ARGS__))
#define ODX_ENUM_FE_28(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_27(M, __VA_ARGS__))
#define ODX_ENUM_FE_29(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_28(M, __VA_ARGS__))
#define ODX_ENUM_FE_30(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_29(M, __VA_ARGS__))
#define ODX_ENUM_FE_31(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_30(M, __VA_ARGS__))
#define ODX_ENUM_FE_32(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_31(M, __VA_ARGS__))
#define ODX_ENUM_FE_33(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_32(M, __VA_ARGS__))
#define ODX_ENUM_FE_34(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_33(M, __VA_ARGS__))
#define ODX_ENUM_FE_35(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_34(M, __VA_ARGS__))
#define ODX_ENUM_FE_36(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_35(M, __VA_ARGS__))
#define ODX_ENUM_FE_37(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_36(M, __VA_ARGS__))
#define ODX_ENUM_FE_38(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_37(M, __VA_ARGS__))
#define ODX_ENUM_FE_39(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_38(M, __VA_ARGS__))
#define ODX_ENUM_FE_40(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_39(M, __VA_ARGS__))
#define ODX_ENUM_FE_41(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_40(M, __VA_ARGS__))
#define ODX_ENUM_FE_42(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_41(M, __VA_ARGS__))
#define ODX_ENUM_FE_43(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_42(M, __VA_ARGS__))
#define ODX_ENUM_FE_44(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_43(M, __VA_ARGS__))
#define ODX_ENUM_FE_45(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_44(M, __VA_ARGS__))
#define ODX_ENUM_FE_46(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_45(M, __VA_ARGS__))
#define ODX_ENUM_FE_47(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_46(M, __VA_ARGS__))
#define ODX_ENUM_FE_48(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_47(M, __VA_ARGS__))
#define ODX_ENUM_FE_49(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_48(M, __VA_ARGS__))
#define ODX_ENUM_FE_50(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_49(M, __VA_ARGS__))
#define ODX_ENUM_FE_51(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_50(M, __VA_ARGS__))
#define ODX_ENUM_FE_52(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_51(M, __VA_ARGS__))
#define ODX_ENUM_FE_53(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_52(M, __VA_ARGS__))
#define ODX_ENUM_FE_54(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_53(M, __VA_ARGS__))
#define ODX_ENUM_FE_55(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_54(M, __VA_ARGS__))
#define ODX_ENUM_FE_56(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_55(M, __VA_ARGS__))
#define ODX_ENUM_FE_57(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_56(M, __VA_ARGS__))
#define ODX_ENUM_FE_58(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_57(M, __VA_ARGS__))
#define ODX_ENUM_FE_59(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_58(M, __VA_ARGS__))
#define ODX_ENUM_FE_60(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_59(M, __VA_ARGS__))
#define ODX_ENUM_FE_61(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_60(M, __VA_ARGS__))
#define ODX_ENUM_FE_62(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_61(M, __VA_ARGS__))
#define ODX_ENUM_FE_63(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_62(M, __VA_ARGS__))
#define ODX_ENUM_FE_64(M, x, ...) M(x), ODX_ENUM_EVAL_(ODX_ENUM_FE_63(M, __VA_ARGS__))

#define ODX_ENUM_APPLY_(N, M, ...) ODX_ENUM_EVAL_(ODX_ENUM_CAT_(ODX_ENUM_FE_, N)(M, __VA_ARGS__))
#define ODX_ENUM_MAP_(M, ...) ODX_ENUM_APPLY_(ODX_ENUM_NARG_I_(__VA_ARGS__), M, __VA_ARGS__)

/* clang-format off */
#define ODX_ENUM_ITEM_C_(C) {(int64_t)(C), #C}
#define ODX_ENUM_ITEM_CPP_(C) {static_cast<int64_t>(odx_enum_t_::C), #C}
/* clang-format on */
/** @endcond */

#ifdef __cplusplus
/**
 * @brief Declare a compile-time constant `odx_enum_desc_t` and ADL lookup helper for `Type`.
 * @param Type Existing enum / `enum class` identifier (`sizeof(#Type) <= ODX_ENUM_NAME_MAX`).
 * @param ... Comma-separated list of `1 .. 64` enumerator identifiers (bounded by
 * `ODX_ENUM_MAX_ITEMS`).
 * @note Cross-ABI integer width mismatches (`1`/`2`/`4`/`8 B`) are safely widened/narrowed during
 *       unboxing and binding (`bound_size`); encoded dictionary schemas exceeding the link MTU are
 *       rejected cleanly with `ODX_ERR_MTU_EXCEEDED`.
 */
#define ODX_ENUM(Type, ...)                                                                                            \
    struct odx_enum_meta_##Type {                                                                                      \
        using odx_enum_t_ = Type;                                                                                      \
        static constexpr odx_enum_item_t odx_items_[] = {ODX_ENUM_MAP_(ODX_ENUM_ITEM_CPP_, __VA_ARGS__)};              \
        static_assert(sizeof(#Type) <= ODX_ENUM_NAME_MAX, "ODX_ENUM type name exceeds ODX_ENUM_NAME_MAX");             \
        static_assert((sizeof(odx_items_) / sizeof(odx_items_[0])) <= ODX_ENUM_MAX_ITEMS,                              \
                      "ODX_ENUM exceeds ODX_ENUM_MAX_ITEMS");                                                          \
        static constexpr odx_enum_desc_t odx_desc_ = {                                                                 \
            #Type, odx_items_, static_cast<uint8_t>(sizeof(odx_items_) / sizeof(odx_items_[0]))};                      \
    };                                                                                                                 \
    [[maybe_unused]] constexpr const odx_enum_desc_t *odx_adl_enum_desc(Type *) noexcept {                             \
        return &odx_enum_meta_##Type::odx_desc_;                                                                       \
    }                                                                                                                  \
    [[maybe_unused]] inline constexpr const odx_enum_desc_t &odx_enum_desc_##Type = odx_enum_meta_##Type::odx_desc_
#else
/** @cond INTERNAL */
#if defined(__GNUC__) || defined(__clang__)
#define ODX_ENUM_UNUSED_ __attribute__((unused))
#else
#define ODX_ENUM_UNUSED_
#endif
/** @endcond */
/**
 * @brief Declare a compile-time constant `odx_enum_desc_##Type` descriptor for `Type`.
 * @param Type Existing C enum identifier (`sizeof(#Type) <= ODX_ENUM_NAME_MAX`).
 * @param ... Comma-separated list of `1 .. 64` enumerator identifiers (bounded by
 * `ODX_ENUM_MAX_ITEMS`).
 */
#define ODX_ENUM(Type, ...)                                                                                            \
    static const odx_enum_item_t odx_enum_items_##Type[] = {ODX_ENUM_MAP_(ODX_ENUM_ITEM_C_, __VA_ARGS__)};             \
    ODX_STATIC_ASSERT(sizeof(#Type) <= ODX_ENUM_NAME_MAX, "ODX_ENUM type name exceeds ODX_ENUM_NAME_MAX");             \
    ODX_STATIC_ASSERT((sizeof(odx_enum_items_##Type) / sizeof(odx_enum_items_##Type[0])) <= ODX_ENUM_MAX_ITEMS,        \
                      "ODX_ENUM exceeds ODX_ENUM_MAX_ITEMS");                                                          \
    ODX_ENUM_UNUSED_ static const odx_enum_desc_t odx_enum_desc_##Type = {                                             \
        #Type, odx_enum_items_##Type, (uint8_t)(sizeof(odx_enum_items_##Type) / sizeof(odx_enum_items_##Type[0]))};    \
    ODX_ENUM_UNUSED_ static inline const odx_enum_desc_t *odx_enum_desc_ptr_##Type(void) {                             \
        return &odx_enum_desc_##Type;                                                                                  \
    }                                                                                                                  \
    struct odx_enum_semicolon_guard_##Type {                                                                           \
        int unused_;                                                                                                   \
    }
#endif

#endif /* ODX_ENUM_H */
