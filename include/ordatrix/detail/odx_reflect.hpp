/* SPDX-License-Identifier: Apache-2.0 */
/** @file odx_reflect.hpp
 *  @brief Compile-time C++20 struct reflection, validation, and Little-Endian wire packing. */
#ifndef ORDATRIX_DETAIL_REFLECT_HPP
#define ORDATRIX_DETAIL_REFLECT_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>
#include <tuple>
#include <type_traits>

#include "ordatrix/detail/odx_cpp_core.hpp"
#include "ordatrix/ordatrix.h"

namespace odx {

/// @brief Primary reflection traits template specialized for user message structs.
template <typename T, typename Enable = void> struct StructMeta {
    static constexpr bool is_reflected = false; /**< True when `T` exposes reflected field metadata. */
};

/// @brief Automatic `StructMeta` specialization for types declaring `ODX_FIELDS(...)`.
template <typename T> struct StructMeta<T, std::void_t<decltype(std::remove_cvref_t<T>::odx_fields())>> {
    static constexpr bool is_reflected = true; /**< True when `T` declares `ODX_FIELDS(...)`. */
    /** @brief Return tuple of reflected `FieldBinding` descriptors for `T`. */
    static constexpr auto fields() noexcept { return std::remove_cvref_t<T>::odx_fields(); }
};

/// @brief Concept satisfied by reflected C++ structs annotated via `ODX_FIELDS` or
/// `ODX_DESCRIBE_STRUCT`.
template <typename T>
concept ReflectedStruct = StructMeta<std::remove_cvref_t<T>>::is_reflected;

/** @cond INTERNAL */
namespace detail {

template <typename T, typename Enable = void> struct FieldTypeTraits {
    static constexpr bool is_supported = false;
    static constexpr bool is_telemetry = false;
    static constexpr FieldType type = FieldType::U8;
    static constexpr uint16_t wire_size = 0U;
};

#define ODX_SCALAR_FIELD_TRAIT(CppT, OdxType, WireSz, IsTel)                                                           \
    template <> struct FieldTypeTraits<CppT> {                                                                         \
        static constexpr bool is_supported = true;                                                                     \
        static constexpr bool is_telemetry = (IsTel);                                                                  \
        static constexpr FieldType type = (OdxType);                                                                   \
        static constexpr uint16_t wire_size = (WireSz);                                                                \
    }

ODX_SCALAR_FIELD_TRAIT(uint8_t, FieldType::U8, 1U, true);
ODX_SCALAR_FIELD_TRAIT(int8_t, FieldType::I8, 1U, true);
ODX_SCALAR_FIELD_TRAIT(uint16_t, FieldType::U16, 2U, true);
ODX_SCALAR_FIELD_TRAIT(int16_t, FieldType::I16, 2U, true);
ODX_SCALAR_FIELD_TRAIT(uint32_t, FieldType::U32, 4U, true);
ODX_SCALAR_FIELD_TRAIT(int32_t, FieldType::I32, 4U, true);
ODX_SCALAR_FIELD_TRAIT(uint64_t, FieldType::U64, 8U, true);
ODX_SCALAR_FIELD_TRAIT(int64_t, FieldType::I64, 8U, true);
ODX_SCALAR_FIELD_TRAIT(float, FieldType::F32, 4U, true);
ODX_SCALAR_FIELD_TRAIT(double, FieldType::F64, 8U, true);
ODX_SCALAR_FIELD_TRAIT(bool, FieldType::U8, 1U, false);

#undef ODX_SCALAR_FIELD_TRAIT

template <size_t N> struct FieldTypeTraits<std::array<uint8_t, N>> {
    static_assert((N >= 1U) && (N <= 0xFFFFU), "Byte array field length must be 1..65535");
    static constexpr bool is_supported = true;
    static constexpr bool is_telemetry = true;
    static constexpr FieldType type = FieldType::Bytes;
    static constexpr uint16_t wire_size = static_cast<uint16_t>(N);
};

template <size_t N> struct FieldTypeTraits<std::array<char, N>> {
    static_assert((N >= 1U) && (N <= 0xFFFFU), "Char array field length must be 1..65535");
    static constexpr bool is_supported = true;
    static constexpr bool is_telemetry = true;
    static constexpr FieldType type = FieldType::Bytes;
    static constexpr uint16_t wire_size = static_cast<uint16_t>(N);
};

template <typename T> struct FieldTypeTraits<T, std::enable_if_t<StructMeta<std::remove_cvref_t<T>>::is_reflected>> {
    static constexpr bool is_supported = true;
    static constexpr bool is_telemetry = false;
    static constexpr FieldType type = FieldType::Bytes;
    static constexpr uint16_t wire_size = 0U;
};

template <typename T>
constexpr bool valid_bitmask_member_v =
    std::is_unsigned_v<T> && !std::is_same_v<T, bool> &&
    ((sizeof(T) == 1U) || (sizeof(T) == 2U) || (sizeof(T) == 4U) || (sizeof(T) == 8U));

constexpr uint32_t crc32c_step(uint32_t crc, uint8_t byte) noexcept {
    crc ^= byte;
    for (int bit = 0; bit < 8; ++bit) {
        crc = ((crc & 1U) != 0U) ? ((crc >> 1U) ^ 0x82F63B78U) : (crc >> 1U);
    }
    return crc;
}

constexpr uint32_t crc32c_u16(uint32_t crc, uint16_t v) noexcept {
    crc = crc32c_step(crc, static_cast<uint8_t>(v & 0xFFU));
    return crc32c_step(crc, static_cast<uint8_t>((v >> 8U) & 0xFFU));
}

} /* namespace detail */
/** @endcond */

/// @brief Compile-time descriptor binding one reflected struct member to its wire field ID and
/// type.
template <typename Struct, typename T> struct FieldBinding {
    /** @brief Owning reflected C++ struct type. */
    using struct_type = Struct;
    /** @brief Reflected member field type. */
    using value_type = T;
    uint16_t field_id{0U};         /**< Protocol numeric field identifier. */
    std::string_view name{};       /**< Field symbolic name for CBOR/schema catalog. */
    T Struct::*member{nullptr};    /**< Pointer-to-member within `Struct`. */
    FieldType type{FieldType::U8}; /**< Wire field encoding type tag. */
    uint16_t wire_size{0U};        /**< Serialized wire byte width. */
    bool is_telemetry{false};      /**< True if eligible for packed binary telemetry. */
};

/// @brief Declare a reflected field binding using inferred `FieldType` from member pointer
/// `member`.
template <uint16_t Id, typename Struct, typename T>
constexpr auto field(std::string_view name, T Struct::*member) noexcept {
    using Traits = detail::FieldTypeTraits<T>;
    static_assert(Traits::is_supported, "Unsupported member type for odx::field");
    return FieldBinding<Struct, T>{Id, name, member, Traits::type, Traits::wire_size, Traits::is_telemetry};
}

/// @brief Declare a reflected field binding with an explicit `FieldType` override (e.g.
/// `FieldType::Bitmask`).
template <uint16_t Id, typename Struct, typename T>
constexpr auto field(std::string_view name, T Struct::*member, FieldType override_type) noexcept {
    using Traits = detail::FieldTypeTraits<T>;
    static_assert(Traits::is_supported, "Unsupported member type for odx::field");
    return FieldBinding<Struct, T>{Id, name, member, override_type, Traits::wire_size, Traits::is_telemetry};
}

/** @cond INTERNAL */
namespace detail {

struct TelemetryMetaSummary {
    bool valid_count;
    bool valid_telemetry;
    bool valid_names;
    bool valid_types;
    bool unique_ids;
    bool unique_names;
    bool valid_size;
    uint16_t field_count;
    uint16_t rec_size;
    uint16_t schema_id;
};

template <typename Field>
constexpr void validate_telemetry_field(const Field &f, TelemetryMetaSummary &s, uint16_t &id_out, FieldType &type_out,
                                        uint16_t &size_out, std::string_view &name_out, size_t &total_sz) noexcept {
    using MemberT = typename std::remove_cvref_t<Field>::value_type;
    if (!f.is_telemetry) { s.valid_telemetry = false; }
    if (f.name.empty() || (f.name.size() >= ODX_SCHEMA_NAME_MAX) || (f.name.find('\0') != std::string_view::npos)) {
        s.valid_names = false;
    }
    if (f.type == FieldType::Bitmask) {
        if (!valid_bitmask_member_v<MemberT>) { s.valid_types = false; }
    } else if (f.type != FieldTypeTraits<MemberT>::type) {
        s.valid_types = false;
    }
    id_out = f.field_id;
    type_out = f.type;
    size_out = f.wire_size;
    name_out = f.name;
    total_sz += f.wire_size;
}

template <size_t N>
constexpr void check_unique_telemetry_fields(const std::array<uint16_t, N> &ids,
                                             const std::array<std::string_view, N> &names, size_t count,
                                             TelemetryMetaSummary &s) noexcept {
    for (size_t i = 0U; i < count; ++i) {
        for (size_t j = 0U; j < i; ++j) {
            if (ids[j] == ids[i]) { s.unique_ids = false; }
            if (names[j] == names[i]) { s.unique_names = false; }
        }
    }
}

template <typename T> constexpr TelemetryMetaSummary analyze_telemetry_meta() noexcept {
    using CleanT = std::remove_cvref_t<T>;
    constexpr auto fields = StructMeta<CleanT>::fields();
    constexpr size_t n = std::tuple_size_v<decltype(fields)>;

    TelemetryMetaSummary s{(n >= 1U) && (n <= ODX_SCHEMA_MAX_FIELDS),
                           true,
                           true,
                           true,
                           true,
                           true,
                           false,
                           static_cast<uint16_t>(n),
                           0U,
                           0U};

    constexpr size_t arr_n = (n > 0U) ? n : 1U;
    std::array<uint16_t, arr_n> ids{};
    std::array<FieldType, arr_n> types{};
    std::array<uint16_t, arr_n> offsets{};
    std::array<uint16_t, arr_n> sizes{};
    std::array<std::string_view, arr_n> names{};

    size_t idx = 0U;
    size_t total_sz = 0U;
    std::apply(
        [&](const auto &...f) {
            (([&]() {
                 offsets[idx] = static_cast<uint16_t>(total_sz);
                 validate_telemetry_field(f, s, ids[idx], types[idx], sizes[idx], names[idx], total_sz);
                 idx++;
             })(),
             ...);
        },
        fields);

    s.valid_size = (total_sz >= 1U) && (total_sz <= 0xFFFFU);
    s.rec_size = s.valid_size ? static_cast<uint16_t>(total_sz) : 0U;
    check_unique_telemetry_fields(ids, names, n, s);

    uint32_t crc = 0xFFFFFFFFU;
    crc = crc32c_u16(crc, s.rec_size);
    crc = crc32c_u16(crc, s.field_count);
    for (size_t i = 0U; i < n; ++i) {
        crc = crc32c_u16(crc, ids[i]);
        crc = crc32c_step(crc, static_cast<uint8_t>(types[i]));
        crc = crc32c_step(crc, 0U);
        crc = crc32c_u16(crc, offsets[i]);
        crc = crc32c_u16(crc, sizes[i]);
        for (char ch : names[i]) {
            crc = crc32c_step(crc, static_cast<uint8_t>(ch));
        }
    }
    crc ^= 0xFFFFFFFFU;
    uint16_t folded = static_cast<uint16_t>((crc ^ (crc >> 16U)) & 0xFFFFU);
    s.schema_id = (folded == 0U) ? 1U : folded;
    return s;
}

template <typename T> inline constexpr TelemetryMetaSummary telemetry_meta_v = analyze_telemetry_meta<T>();

template <typename T> consteval void assert_valid_telemetry_struct() noexcept {
    constexpr auto s = telemetry_meta_v<T>;
    static_assert(s.valid_count, "Struct must declare 1..ODX_SCHEMA_MAX_FIELDS fields");
    static_assert(s.valid_telemetry, "Telemetry struct cannot contain bool or nested struct fields");
    static_assert(s.valid_names, "Field name length must be 1..ODX_SCHEMA_NAME_MAX-1 without NUL");
    static_assert(s.valid_types, "Field type override is incompatible with member type");
    static_assert(s.unique_ids, "Duplicate field_id in reflected struct");
    static_assert(s.unique_names, "Duplicate field name in reflected struct");
    static_assert(s.valid_size, "Total wire record size must be 1..65535 bytes");
}

template <typename V> odx_status_t pack_wire_tail(uint8_t *dst, const V &v) noexcept {
    if constexpr (std::is_same_v<V, float>) {
        return odx_f32_le_write(dst, v);
    } else if constexpr (std::is_same_v<V, double>) {
        return odx_f64_le_write(dst, v);
    } else {
        std::memcpy(dst, v.data(), v.size());
        return ODX_OK;
    }
}

template <typename V> odx_status_t pack_wire_value(uint8_t *dst, const V &v) noexcept {
    if constexpr (std::is_same_v<V, uint8_t>) {
        dst[0] = v;
        return ODX_OK;
    } else if constexpr (std::is_same_v<V, int8_t>) {
        std::memcpy(dst, &v, 1U);
        return ODX_OK;
    } else if constexpr (std::is_same_v<V, uint16_t>) {
        odx_le_write_u16(dst, v);
        return ODX_OK;
    } else if constexpr (std::is_same_v<V, int16_t>) {
        odx_le_write_i16(dst, v);
        return ODX_OK;
    } else if constexpr (std::is_same_v<V, uint32_t>) {
        odx_le_write_u32(dst, v);
        return ODX_OK;
    } else if constexpr (std::is_same_v<V, int32_t>) {
        odx_le_write_i32(dst, v);
        return ODX_OK;
    } else if constexpr (std::is_same_v<V, uint64_t>) {
        odx_le_write_u64(dst, v);
        return ODX_OK;
    } else if constexpr (std::is_same_v<V, int64_t>) {
        odx_le_write_i64(dst, v);
        return ODX_OK;
    } else {
        return pack_wire_tail(dst, v);
    }
}

#if defined(__clang__) || defined(__GNUC__)
#define ODX_NO_ALIGN_SANITIZE __attribute__((no_sanitize("alignment")))
#else
#define ODX_NO_ALIGN_SANITIZE
#endif

#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Waddress-of-packed-member"
#endif

template <typename Struct, typename MemberT>
ODX_NO_ALIGN_SANITIZE inline size_t member_byte_offset(MemberT Struct::*member) noexcept {
    Struct dummy{};
    const auto base = reinterpret_cast<std::uintptr_t>(&dummy);
    const auto fld = reinterpret_cast<std::uintptr_t>(&(dummy.*member));
    return static_cast<size_t>(fld - base);
}

#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

template <typename Struct, typename MemberT>
inline MemberT read_member_unaligned(const Struct &obj, MemberT Struct::*member) noexcept {
    static_assert(std::is_trivially_copyable_v<std::remove_cvref_t<MemberT>>,
                  "Reflected member must be trivially copyable");
    MemberT local{};
    const size_t off = member_byte_offset(member);
    std::memcpy(static_cast<void *>(&local), static_cast<const void *>(reinterpret_cast<const char *>(&obj) + off),
                sizeof(MemberT));
    return local;
}

template <typename Struct, typename MemberT>
inline void write_member_unaligned(Struct &obj, MemberT Struct::*member, const MemberT &val) noexcept {
    static_assert(std::is_trivially_copyable_v<std::remove_cvref_t<MemberT>>,
                  "Reflected member must be trivially copyable");
    const size_t off = member_byte_offset(member);
    std::memcpy(static_cast<void *>(reinterpret_cast<char *>(&obj) + off), static_cast<const void *>(&val),
                sizeof(MemberT));
}

template <typename V> odx_status_t unpack_wire_tail(const uint8_t *src, V &v) noexcept {
    if constexpr (std::is_same_v<V, float>) {
        return odx_f32_le_read(src, &v);
    } else if constexpr (std::is_same_v<V, double>) {
        return odx_f64_le_read(src, &v);
    } else {
        std::memcpy(v.data(), src, v.size());
        return ODX_OK;
    }
}

template <typename V> odx_status_t unpack_wire_value(const uint8_t *src, V &v) noexcept {
    if constexpr (std::is_same_v<V, uint8_t>) {
        v = src[0];
        return ODX_OK;
    } else if constexpr (std::is_same_v<V, int8_t>) {
        std::memcpy(&v, src, 1U);
        return ODX_OK;
    } else if constexpr (std::is_same_v<V, uint16_t>) {
        v = odx_le_read_u16(src);
        return ODX_OK;
    } else if constexpr (std::is_same_v<V, int16_t>) {
        v = odx_le_read_i16(src);
        return ODX_OK;
    } else if constexpr (std::is_same_v<V, uint32_t>) {
        v = odx_le_read_u32(src);
        return ODX_OK;
    } else if constexpr (std::is_same_v<V, int32_t>) {
        v = odx_le_read_i32(src);
        return ODX_OK;
    } else if constexpr (std::is_same_v<V, uint64_t>) {
        v = odx_le_read_u64(src);
        return ODX_OK;
    } else if constexpr (std::is_same_v<V, int64_t>) {
        v = odx_le_read_i64(src);
        return ODX_OK;
    } else {
        return unpack_wire_tail(src, v);
    }
}

template <typename T> consteval uint16_t checked_wire_size() noexcept {
    assert_valid_telemetry_struct<T>();
    return telemetry_meta_v<T>.rec_size;
}

template <typename T> consteval uint16_t checked_schema_id() noexcept {
    assert_valid_telemetry_struct<T>();
    return telemetry_meta_v<T>.schema_id;
}

} /* namespace detail */
/** @endcond */

/// @brief Reflected field count for `ReflectedStruct` `T`.
template <ReflectedStruct T>
inline constexpr uint16_t field_count_v =
    static_cast<uint16_t>(std::tuple_size_v<decltype(StructMeta<std::remove_cvref_t<T>>::fields())>);

/// @brief Exact packed Little-Endian telemetry wire size in bytes for `T`.
template <ReflectedStruct T> inline constexpr uint16_t wire_size_v = detail::checked_wire_size<T>();

/// @brief Deterministic compile-time 16-bit `schema_id` derived from `T` fields and offsets.
template <ReflectedStruct T> inline constexpr uint16_t schema_id_v = detail::checked_schema_id<T>();

/// @brief Pack `sample` fields into canonical Little-Endian wire bytes while rejecting non-finite
/// floats.
template <ReflectedStruct T> Status pack_record(const T &sample, std::span<uint8_t> out) noexcept {
    detail::assert_valid_telemetry_struct<T>();
    if (out.size() < wire_size_v<T>) { return Status::BufferTooSmall; }
    constexpr auto fields = StructMeta<std::remove_cvref_t<T>>::fields();
    size_t offset = 0U;
    odx_status_t st = ODX_OK;
    std::apply(
        [&](const auto &...f) {
            (([&]() {
                 if (st == ODX_OK) {
                     const auto val = detail::read_member_unaligned(sample, f.member);
                     st = detail::pack_wire_value(out.data() + offset, val);
                     offset += f.wire_size;
                 }
             })(),
             ...);
        },
        fields);
    return to_status(st);
}

/// @brief Unpack canonical Little-Endian wire bytes `rec` into reflected struct `out`.
template <ReflectedStruct T> Status unpack_record(std::span<const uint8_t> rec, T &out) noexcept {
    detail::assert_valid_telemetry_struct<T>();
    if (rec.size() != wire_size_v<T>) { return Status::BadLength; }
    constexpr auto fields = StructMeta<std::remove_cvref_t<T>>::fields();
    T tmp{};
    size_t offset = 0U;
    odx_status_t st = ODX_OK;
    std::apply(
        [&](const auto &...f) {
            (([&]() {
                 if (st == ODX_OK) {
                     using MemberT = typename std::remove_cvref_t<decltype(f)>::value_type;
                     MemberT val{};
                     st = detail::unpack_wire_value(rec.data() + offset, val);
                     if (st == ODX_OK) { detail::write_member_unaligned(tmp, f.member, val); }
                     offset += f.wire_size;
                 }
             })(),
             ...);
        },
        fields);
    if (st == ODX_OK) { out = tmp; }
    return to_status(st);
}

} /* namespace odx */

/// @brief Intrusive macro declaring reflected fields (`odx::field<Id>(...)`) inside a struct body.
#define ODX_FIELDS(Type, ...)                                                                                          \
    using odx_reflected_type_ = Type;                                                                                  \
    static constexpr auto odx_fields() noexcept { return std::make_tuple(__VA_ARGS__); }

/// @brief Non-intrusive macro specializing `odx::StructMeta<Type>` for existing POD/packed structs.
#define ODX_DESCRIBE_STRUCT(Type, ...)                                                                                 \
    namespace odx {                                                                                                    \
    template <> struct StructMeta<Type> {                                                                              \
        static constexpr bool is_reflected = true;                                                                     \
        static constexpr auto fields() noexcept { return std::make_tuple(__VA_ARGS__); }                               \
    };                                                                                                                 \
    }                                                                                                                  \
    static_assert(true)

#endif /* ORDATRIX_DETAIL_REFLECT_HPP */
