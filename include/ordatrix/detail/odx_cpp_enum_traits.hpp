/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_cpp_enum_traits.hpp
 * @brief Strongly-typed C++20 link enums, `LinkValueTraits`, `ODX_ENUM` ADL traits, and `LinkRemoteEntry`.
 */
#ifndef ORDATRIX_DETAIL_CPP_ENUM_TRAITS_HPP
#define ORDATRIX_DETAIL_CPP_ENUM_TRAITS_HPP

#include <concepts>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "ordatrix/detail/odx_cpp_core.hpp"
#include "ordatrix/odx_link.h"

namespace odx {

/** @brief Access control mode bitmask for bound link parameters and commands. */
enum class Access : uint8_t {
    ReadOnly = ODX_ACCESS_RO,                             /**< Read-only catalog entry. */
    ReadWrite = ODX_ACCESS_RW,                            /**< Read-write without SBO lock. */
    ReadWriteSbo = ODX_ACCESS_RW_SBO,                     /**< Read-write requiring Select-Before-Operate. */
    ReadOnlyCritical = ODX_ACCESS_RO | ODX_LINK_CRITICAL, /**< Safety-critical read-only entry. */
    ReadWriteCritical = ODX_ACCESS_RW | ODX_LINK_CRITICAL /**< Safety-critical read-write entry. */
};

/** @brief Diagnostic log severity levels for `LinkBase::log`. */
enum class LogLevel : uint8_t {
    Trace = ODX_LOG_TRACE, /**< Fine-grained trace diagnostics. */
    Debug = ODX_LOG_DEBUG, /**< Developer debug event. */
    Info = ODX_LOG_INFO,   /**< Normal operational milestone. */
    Warn = ODX_LOG_WARN,   /**< Recoverable anomaly or degraded link condition. */
    Error = ODX_LOG_ERROR  /**< Fault requiring operator or supervisor attention. */
};

/** @brief Entry category within a link object catalog. */
enum class LinkKind : uint8_t {
    Param = ODX_LINK_KIND_PARAM,   /**< Scalar parameter entry. */
    Stream = ODX_LINK_KIND_STREAM, /**< Periodic telemetry stream channel. */
    Cmd = ODX_LINK_KIND_CMD,       /**< Remote command handler. */
    Buf = ODX_LINK_KIND_BUF,       /**< Static memory buffer target. */
    Blob = ODX_LINK_KIND_BLOB      /**< Streaming zero-RAM BLOB sink target. */
};

/** @brief Scalar type tags supported by link parameters and telemetry streams. */
enum class ValueType : uint8_t {
    None = ODX_VAL_NONE, /**< Unset / typeless entry (used by commands/buffers). */
    Bool = ODX_VAL_BOOL, /**< Boolean scalar. */
    I32 = ODX_VAL_I32,   /**< Signed 32-bit integer. */
    U32 = ODX_VAL_U32,   /**< Unsigned 32-bit integer. */
    I64 = ODX_VAL_I64,   /**< Signed 64-bit integer. */
    U64 = ODX_VAL_U64,   /**< Unsigned 64-bit integer. */
    F32 = ODX_VAL_F32,   /**< IEEE-754 32-bit float. */
    F64 = ODX_VAL_F64    /**< IEEE-754 64-bit double. */
};

/** @brief Bitmask policy flags for flat C++20 registration, streaming, and RPC calls. */
enum ModeFlags : uint16_t {
    Fast = ODX_MODE_FAST,                    /**< Best-effort / default fast policy (`ODX_MODE_FAST`). */
    Reliable = ODX_MODE_RELIABLE,            /**< Route stream over reliable channel (`ODX_MODE_RELIABLE`). */
    ReadWrite = ODX_MODE_READ_WRITE,         /**< Publish parameter/entry as writable (`ODX_MODE_READ_WRITE`). */
    ReadOnly = ODX_MODE_READ_ONLY,           /**< Publish parameter/rate as read-only (`ODX_MODE_READ_ONLY`). */
    DoubleConfirm = ODX_MODE_DOUBLE_CONFIRM, /**< Require two-phase confirmation (`ODX_MODE_DOUBLE_CONFIRM`). */
    Sbo = ODX_MODE_SBO,                      /**< Alias for `DoubleConfirm` (`ODX_MODE_SBO`). */
    WritableRate = ODX_MODE_WRITABLE_RATE,   /**< Allow remote stream rate updates (`ODX_MODE_WRITABLE_RATE`). */
    Critical = ODX_MODE_CRITICAL             /**< Exempt stream from adaptive throttling (`ODX_MODE_CRITICAL`). */
};

/** @brief Combine two `ModeFlags` bitmasks. */
constexpr ModeFlags operator|(ModeFlags a, ModeFlags b) noexcept {
    return static_cast<ModeFlags>(static_cast<uint16_t>(a) | static_cast<uint16_t>(b));
}

/** @brief Intersect two `ModeFlags` bitmasks. */
constexpr ModeFlags operator&(ModeFlags a, ModeFlags b) noexcept {
    const uint16_t inter = static_cast<uint16_t>(a) & static_cast<uint16_t>(b);
    return ((inter & static_cast<uint16_t>((~0x8000U) & 0xFFFFU)) == 0U) ? ModeFlags::Fast
                                                                         : static_cast<ModeFlags>(inter);
}

/** @brief Combine `b` into `a`. */
constexpr ModeFlags &operator|=(ModeFlags &a, ModeFlags b) noexcept {
    a = a | b;
    return a;
}

/** @brief Intersect `a` with `b` in place. */
constexpr ModeFlags &operator&=(ModeFlags &a, ModeFlags b) noexcept {
    a = a & b;
    return a;
}

/** @brief Remote peer identity, catalog size, and negotiated MTU/CRC retrieved by handshake. */
struct LinkHelloInfo {
    uint16_t node_id{0U};                       /**< Remote peer node identifier. */
    uint16_t dgram_ep{0U};                      /**< Remote datagram endpoint advertised in HELLO. */
    uint16_t catalog_count{0U};                 /**< Number of published remote catalog entries. */
    uint16_t peer_dgram_max_frame{0U};          /**< Peer datagram max frame length (`0` = default). */
    uint16_t peer_pipe_max_frame{0U};           /**< Peer pipe max frame length (`0` = default). */
    CrcProfile crc_profile{CrcProfile::Crc32c}; /**< Negotiated CRC profile for session frames. */
    bool strict_hd6{false};                     /**< True if strict HD=6 mode is negotiated. */
    uint64_t catalog_hash{0ULL};                /**< Deterministic 64-bit FNV-1a catalog fingerprint. */
};

/** @brief Cached latest received sample for a stream channel. */
struct LinkRxSample {
    uint16_t id{0U};        /**< Stream channel ID. */
    uint8_t val_type{0U};   /**< Wire scalar type tag (`ValueType`). */
    uint32_t tick_ms{0U};   /**< Sender timestamp in milliseconds. */
    odx_link_val_t value{}; /**< Boxed scalar value. */
};

/** @brief Single named enumerator entry discovered from `SCHEMA_REQ(0xFE00 | enum_id)`. */
struct EnumItem {
    int64_t value{0};   /**< Signed 64-bit integer enumerator value. */
    std::string name{}; /**< Null-terminated enumerator identifier copy. */
};

/** @cond INTERNAL */
namespace detail {

template <typename T>
concept HasAdlEnumDesc = requires {
    { odx_adl_enum_desc(static_cast<std::remove_cv_t<T> *>(nullptr)) } -> std::convertible_to<const odx_enum_desc_t *>;
};

} /* namespace detail */
/** @endcond */

/** @brief Type trait boxing/unboxing supported C++ scalar and `ODX_ENUM` types into `odx_link_val_t`. */
template <typename T> struct LinkValueTraits {
    static constexpr bool supported = false;  /**< True when `T` maps cleanly to `odx_link_val_t`. */
    static constexpr uint8_t bound_size = 0U; /**< Native bound storage width (`0` = default). */
    /** @brief Optional `ODX_ENUM` descriptor discovered via ADL (`nullptr` for plain scalars). */
    static constexpr const odx_enum_desc_t *enum_desc() noexcept { return nullptr; }
};

/** @brief `LinkValueTraits<bool>` specialization for boolean link scalars. */
template <> struct LinkValueTraits<bool> {
    static constexpr bool supported = true;            /**< Supported link scalar flag. */
    static constexpr ValueType type = ValueType::Bool; /**< Protocol scalar value tag. */
    static constexpr uint8_t bound_size = 0U;          /**< Default boolean width. */
    /** @brief No enum descriptor applies to `bool`. */
    static constexpr const odx_enum_desc_t *enum_desc() noexcept { return nullptr; }
    /** @brief Box C++ `bool` into tagged `odx_link_val_t`. */
    static odx_link_val_t box(bool val) noexcept {
        odx_link_val_t out{};
        out.type = ODX_VAL_BOOL;
        out.v.b = val;
        return out;
    }
    /** @brief Unbox tagged `odx_link_val_t` into `bool`, rejecting mismatched tags. */
    static Status unbox(const odx_link_val_t &lv, bool &out) noexcept {
        if (lv.type != ODX_VAL_BOOL) { return Status::CborType; }
        out = lv.v.b;
        return Status::Ok;
    }
};

/** @brief Define a `LinkValueTraits<CTYPE>` specialization for a scalar link value type. */
#define ODX_CPP_DEF_SCALAR_TRAIT(CTYPE, ENUM_VAL, UNION_FIELD)                                                         \
    /** @brief `LinkValueTraits` specialization for `CTYPE` link scalars. */                                           \
    template <> struct LinkValueTraits<CTYPE> {                                                                        \
        /** @brief C++ scalar value type. */                                                                           \
        using value_type = CTYPE;                                                                                      \
        static constexpr bool supported = true;                /**< Supported link scalar flag. */                     \
        static constexpr ValueType type = ValueType::ENUM_VAL; /**< Protocol scalar value tag. */                      \
        static constexpr uint8_t bound_size = 0U;              /**< Default scalar width. */                           \
        /** @brief No enum descriptor applies to plain scalar `CTYPE`. */                                              \
        static constexpr const odx_enum_desc_t *enum_desc() noexcept { return nullptr; }                               \
        /** @brief Box C++ `CTYPE` into tagged `odx_link_val_t`. */                                                    \
        static odx_link_val_t box(value_type val) noexcept {                                                           \
            odx_link_val_t out{};                                                                                      \
            out.type = static_cast<uint8_t>(ValueType::ENUM_VAL);                                                      \
            out.v.UNION_FIELD = val;                                                                                   \
            return out;                                                                                                \
        }                                                                                                              \
        /** @brief Unbox tagged `odx_link_val_t` into `CTYPE`, rejecting mismatched tags. */                           \
        static Status unbox(const odx_link_val_t &lv, value_type &out) noexcept {                                      \
            if (lv.type != static_cast<uint8_t>(ValueType::ENUM_VAL)) { return Status::CborType; }                     \
            out = lv.v.UNION_FIELD;                                                                                    \
            return Status::Ok;                                                                                         \
        }                                                                                                              \
    }

ODX_CPP_DEF_SCALAR_TRAIT(int32_t, I32, i32);
ODX_CPP_DEF_SCALAR_TRAIT(uint32_t, U32, u32);
ODX_CPP_DEF_SCALAR_TRAIT(int64_t, I64, i64);
ODX_CPP_DEF_SCALAR_TRAIT(uint64_t, U64, u64);
ODX_CPP_DEF_SCALAR_TRAIT(float, F32, f32);
ODX_CPP_DEF_SCALAR_TRAIT(double, F64, f64);

#undef ODX_CPP_DEF_SCALAR_TRAIT

/** @cond INTERNAL */
namespace detail {
template <typename T>
inline constexpr bool is_framework_enum_v =
    std::is_same_v<T, Status> || std::is_same_v<T, CrcProfile> || std::is_same_v<T, Qos> ||
    std::is_same_v<T, MsgType> || std::is_same_v<T, NackReason> || std::is_same_v<T, FieldType> ||
    std::is_same_v<T, Unit> || std::is_same_v<T, SiPrefix> || std::is_same_v<T, Access> ||
    std::is_same_v<T, LogLevel> || std::is_same_v<T, LinkKind> || std::is_same_v<T, ValueType> ||
    std::is_same_v<T, ModeFlags>;
} /* namespace detail */
/** @endcond */

/** @brief `LinkValueTraits` partial specialization for C++ unscoped/scoped enums (`1`/`2`/`4`/`8` B). */
template <typename T>
    requires(std::is_enum_v<T> && !detail::is_framework_enum_v<T> &&
             ((sizeof(T) == 1U) || (sizeof(T) == 2U) || (sizeof(T) == 4U) || (sizeof(T) == 8U)))
struct LinkValueTraits<T> {
    /** @brief Enum type itself. */
    using value_type = T;
    /** @brief Underlying C++ integer type. */
    using under_t = std::underlying_type_t<T>;
    static constexpr bool supported = true; /**< Enums of width 1/2/4/8 B are supported. */
    static constexpr uint8_t bound_size = static_cast<uint8_t>(sizeof(T)); /**< Exact byte width in RAM. */
    /** @brief Protocol wire scalar tag (`I32`/`U32`/`I64`/`U64`). */
    static constexpr ValueType type = std::is_signed_v<under_t> ? ((sizeof(T) <= 4U) ? ValueType::I32 : ValueType::I64)
                                                                : ((sizeof(T) <= 4U) ? ValueType::U32 : ValueType::U64);

    /** @brief Discover associated `ODX_ENUM` descriptor via C++20 ADL (`nullptr` if none). */
    static constexpr const odx_enum_desc_t *enum_desc() noexcept {
        if constexpr (detail::HasAdlEnumDesc<T>) {
            return odx_adl_enum_desc(static_cast<T *>(nullptr));
        } else {
            return nullptr;
        }
    }

    /** @brief Box enum value `val` into widened wire `odx_link_val_t`. */
    static odx_link_val_t box(T val) noexcept {
        odx_link_val_t out{};
        out.type = static_cast<uint8_t>(type);
        const under_t raw = static_cast<under_t>(val);
        if constexpr (type == ValueType::I32) {
            out.v.i32 = static_cast<int32_t>(raw);
        } else if constexpr (type == ValueType::U32) {
            out.v.u32 = static_cast<uint32_t>(raw);
        } else if constexpr (type == ValueType::I64) {
            out.v.i64 = static_cast<int64_t>(raw);
        } else {
            out.v.u64 = static_cast<uint64_t>(raw);
        }
        return out;
    }

    /** @cond INTERNAL */
    static bool is_int_type(uint8_t vt) noexcept {
        return (vt == ODX_VAL_I32) || (vt == ODX_VAL_U32) || (vt == ODX_VAL_I64) || (vt == ODX_VAL_U64);
    }

    static Status convert_wire(const odx_link_val_t &lv, odx_link_val_t &src) noexcept {
        if (lv.type == static_cast<uint8_t>(type)) {
            src = lv;
            return Status::Ok;
        }
        if (!is_int_type(lv.type) || !is_int_type(static_cast<uint8_t>(type))) { return Status::CborType; }
        if (odx_link_val_convert(&lv, static_cast<uint8_t>(type), &src) != ODX_OK) { return Status::OutOfRange; }
        return Status::Ok;
    }

    static bool check_enum_list(int64_t iv, bool require_nonneg) noexcept {
        const odx_enum_desc_t *desc = enum_desc();
        if (desc == nullptr) { return true; }
        for (uint8_t i = 0U; i < desc->count; ++i) {
            const int64_t ev = desc->items[i].val;
            if ((!require_nonneg || (ev >= 0)) && (ev == iv)) { return true; }
        }
        return false;
    }

    static Status unbox_signed_val(int64_t iv, T &out) noexcept {
        if ((iv < static_cast<int64_t>((std::numeric_limits<under_t>::min)())) ||
            (iv > static_cast<int64_t>((std::numeric_limits<under_t>::max)())) || !check_enum_list(iv, false)) {
            return Status::OutOfRange;
        }
        out = static_cast<T>(static_cast<under_t>(iv));
        return Status::Ok;
    }

    static Status unbox_unsigned_val(uint64_t uv, T &out) noexcept {
        if (uv > static_cast<uint64_t>((std::numeric_limits<under_t>::max)())) { return Status::OutOfRange; }
        if ((enum_desc() != nullptr) && ((uv > static_cast<uint64_t>((std::numeric_limits<int64_t>::max)())) ||
                                         !check_enum_list(static_cast<int64_t>(uv), true))) {
            return Status::OutOfRange;
        }
        out = static_cast<T>(static_cast<under_t>(uv));
        return Status::Ok;
    }
    /** @endcond */

    /** @brief Unbox widened wire `odx_link_val_t` back into exact `T` width, checking range. */
    static Status unbox(const odx_link_val_t &lv, T &out) noexcept {
        odx_link_val_t src{};
        Status cst = convert_wire(lv, src);
        if (cst != Status::Ok) { return cst; }
        if constexpr (type == ValueType::I32) {
            return unbox_signed_val(static_cast<int64_t>(src.v.i32), out);
        } else if constexpr (type == ValueType::I64) {
            return unbox_signed_val(src.v.i64, out);
        } else if constexpr (type == ValueType::U32) {
            return unbox_unsigned_val(static_cast<uint64_t>(src.v.u32), out);
        } else {
            return unbox_unsigned_val(src.v.u64, out);
        }
    }
};

/** @cond INTERNAL */
namespace detail {
template <typename NarrowT, typename WideT>
inline Status unbox_narrow_int(const odx_link_val_t &lv, NarrowT &out) noexcept {
    auto is_int = [](uint8_t vt) noexcept {
        return (vt == ODX_VAL_I32) || (vt == ODX_VAL_U32) || (vt == ODX_VAL_I64) || (vt == ODX_VAL_U64);
    };
    if (!is_int(lv.type)) { return Status::CborType; }
    odx_link_val_t conv{};
    if (odx_link_val_convert(&lv, static_cast<uint8_t>(LinkValueTraits<WideT>::type), &conv) != ODX_OK) {
        return Status::OutOfRange;
    }
    WideT wide{};
    const Status st = LinkValueTraits<WideT>::unbox(conv, wide);
    if (st != Status::Ok) { return st; }
    if ((wide < static_cast<WideT>((std::numeric_limits<NarrowT>::min)())) ||
        (wide > static_cast<WideT>((std::numeric_limits<NarrowT>::max)()))) {
        return Status::OutOfRange;
    }
    out = static_cast<NarrowT>(wide);
    return Status::Ok;
}
} /* namespace detail */
/** @endcond */

/// @brief Instantiate `LinkValueTraits<NarrowT>` for 8-bit and 16-bit integer types with range checks.
#define ODX_CPP_DEF_NARROW_TRAIT(NarrowT, WideT, ValEnum, Bsz)                                                         \
    /** @brief Scalar traits specialization for `NarrowT`. */                                                          \
    template <> struct LinkValueTraits<NarrowT> {                                                                      \
        static constexpr bool supported = true;      /**< Supported narrow integer type. */                            \
        static constexpr uint8_t bound_size = (Bsz); /**< Exact target RAM width in bytes. */                          \
        static constexpr ValueType type = ValEnum;   /**< Widened wire scalar type. */                                 \
        /** @brief Associated enum descriptor (`nullptr` for built-in integers). */                                    \
        static constexpr const odx_enum_desc_t *enum_desc() noexcept { return nullptr; }                               \
        /** @brief Box native value `v` into widened wire representation. */                                           \
        static odx_link_val_t box(NarrowT v) noexcept { return LinkValueTraits<WideT>::box(static_cast<WideT>(v)); }   \
        /** @brief Unbox widened wire scalar back into exact `NarrowT` range. */                                       \
        static Status unbox(const odx_link_val_t &lv, NarrowT &out) noexcept {                                         \
            return detail::unbox_narrow_int<NarrowT, WideT>(lv, out);                                                  \
        }                                                                                                              \
    }

ODX_CPP_DEF_NARROW_TRAIT(int8_t, int32_t, ValueType::I32, 1U);
ODX_CPP_DEF_NARROW_TRAIT(uint8_t, uint32_t, ValueType::U32, 1U);
ODX_CPP_DEF_NARROW_TRAIT(int16_t, int32_t, ValueType::I32, 2U);
ODX_CPP_DEF_NARROW_TRAIT(uint16_t, uint32_t, ValueType::U32, 2U);
#undef ODX_CPP_DEF_NARROW_TRAIT

/** @brief Concept satisfied by scalar and enum types boxed into `odx_link_val_t`. */
template <typename T>
concept LinkScalar = LinkValueTraits<std::remove_cv_t<T>>::supported;

/** @brief Owned C++ representation of a discovered remote catalog entry (`odx_link_remote_item_t`). */
struct LinkRemoteEntry {
    uint16_t id{0U};                     /**< Remote catalog entry numeric ID. */
    LinkKind kind{LinkKind::Param};      /**< Entry category tag. */
    ValueType val_type{ValueType::None}; /**< Scalar value type tag. */
    uint8_t flags{0U};                   /**< Access/criticality/direction flag bitmask. */
    uint32_t period_ms{0U};              /**< Nominal telemetry period in milliseconds. */
    uint32_t min_period_ms{0U};          /**< Minimum allowed telemetry period in milliseconds. */
    std::string name{};                  /**< Null-terminated symbolic entry name copy. */
    bool has_limits{false};              /**< True when inclusive `[min_val, max_val]` limits apply. */
    odx_link_val_t min_val{};            /**< Minimum typed bound when `has_limits` is true. */
    odx_link_val_t max_val{};            /**< Maximum typed bound when `has_limits` is true. */
    double min_f64{0.0};                 /**< Floating-point minimum limit view (`val_f64` helper). */
    double max_f64{0.0};                 /**< Floating-point maximum limit view (`val_f64` helper). */
    bool has_val{false};                 /**< True when initial/current parameter value is included. */
    odx_link_val_t val{};                /**< Initial/current typed value when `has_val` is true. */
    uint16_t unit_code{0U};              /**< Physical unit enum code (`ODX_UNIT_*` / `Unit`). */
    int8_t si_prefix{0};                 /**< Base-10 SI exponent prefix (`odx_si_prefix_t`). */
    uint16_t enum_id{0U};                /**< Remote enum schema ID (`0` = non-enum, `1..255` -> `0xFE00|id`). */
    std::string enum_name{};             /**< Remote enum type name populated during discovery. */
    std::vector<EnumItem> enum_items{};  /**< Remote enumerator value/name dictionary. */

    /** @brief Return true if entry grants read access. */
    bool is_readable() const noexcept { return (flags & ODX_LINK_READ) != 0U; }
    /** @brief Return true if entry grants write/exec access. */
    bool is_writable() const noexcept { return (flags & ODX_LINK_WRITE) != 0U; }
    /** @brief Return true if writes/commands require two-phase SBO confirmation. */
    bool is_sbo() const noexcept { return (flags & ODX_LINK_SBO) != 0U; }
    /** @brief Return true if writes/commands require two-phase confirmation (`is_sbo()` alias). */
    bool is_double_confirm() const noexcept { return is_sbo(); }
    /** @brief Return true if entry carries `ODX_LINK_RELIABLE` delivery policy. */
    bool is_reliable() const noexcept { return (flags & ODX_LINK_RELIABLE) != 0U; }
    /** @brief Return entry delivery policy (`Qos::Reliable` or `Qos::BestEffort`). */
    Qos qos() const noexcept { return is_reliable() ? Qos::Reliable : Qos::BestEffort; }
    /** @brief Return ASCII physical unit symbol (`""` if none/custom). */
    std::string_view unit_symbol() const noexcept { return ::odx::unit_symbol(unit_code); }
    /** @brief Return ASCII SI prefix symbol (`""` if none). */
    std::string_view si_prefix_symbol() const noexcept { return ::odx::si_prefix_symbol(si_prefix); }
    /** @brief Return true when this entry carries an `ODX_ENUM` dictionary or ID. */
    bool is_enum() const noexcept { return (enum_id != 0U) || !enum_items.empty(); }
    /** @brief Resolve integer value `v` to its remote enum label, returning non-null `""` on miss. */
    std::string_view enum_label(int64_t v) const noexcept {
        for (const auto &it : enum_items) {
            if (it.value == v) { return it.name; }
        }
        return std::string_view{""};
    }
    /** @brief Resolve current/initial scalar value `val` to its enum label (`""` on miss or unset). */
    std::string_view current_enum_label() const noexcept {
        if (!has_val || !is_enum()) { return std::string_view{""}; }
        int64_t v = 0;
        switch (val.type) {
        case ODX_VAL_I32:
            v = static_cast<int64_t>(val.v.i32);
            break;
        case ODX_VAL_U32:
            v = static_cast<int64_t>(val.v.u32);
            break;
        case ODX_VAL_I64:
            v = val.v.i64;
            break;
        case ODX_VAL_U64:
            if (val.v.u64 > static_cast<uint64_t>(INT64_MAX)) { return std::string_view{""}; }
            v = static_cast<int64_t>(val.v.u64);
            break;
        default:
            return std::string_view{""};
        }
        return enum_label(v);
    }
    /** @brief Convert discovered `val` to `double` (`fallback` when absent or non-floating). */
    double val_f64(double fallback = 0.0) const noexcept {
        if (!has_val) { return fallback; }
        odx_link_val_t conv{};
        return (odx_link_val_convert(&val, ODX_VAL_F64, &conv) == ODX_OK) ? conv.v.f64 : fallback;
    }
    /** @brief Extract discovered `val` into typed `out` via `odx_link_val_convert`. */
    template <typename T>
        requires LinkScalar<T>
    Status val_as(T &out) const noexcept {
        if (!has_val) { return Status::CborMissing; }
        odx_link_val_t conv{};
        const odx_status_t cst = odx_link_val_convert(&val, static_cast<uint8_t>(LinkValueTraits<T>::type), &conv);
        return (cst == ODX_OK) ? LinkValueTraits<T>::unbox(conv, out) : to_status(cst);
    }

    /** @brief Convert a C `odx_link_remote_item_t` struct into an owned `LinkRemoteEntry`. */
    static LinkRemoteEntry from_c(const odx_link_remote_item_t &it) {
        return LinkRemoteEntry{it.id,
                               static_cast<LinkKind>(it.kind),
                               static_cast<ValueType>(it.val_type),
                               it.flags,
                               it.period_ms,
                               it.min_period_ms,
                               it.name,
                               it.has_limits,
                               it.min_val,
                               it.max_val,
                               it.min_f64,
                               it.max_f64,
                               it.has_val,
                               it.val,
                               it.unit_code,
                               it.si_prefix,
                               it.enum_id,
                               {},
                               {}};
    }
};

} /* namespace odx */

#endif /* ORDATRIX_DETAIL_CPP_ENUM_TRAITS_HPP */
