/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_cbor_bind.hpp
 * @brief Compile-time reflected struct serialization and deserialization over micro-CBOR.
 */
#ifndef ORDATRIX_DETAIL_CBOR_BIND_HPP
#define ORDATRIX_DETAIL_CBOR_BIND_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <string_view>
#include <tuple>
#include <type_traits>

#include "ordatrix/detail/odx_cpp_core.hpp"
#include "ordatrix/detail/odx_reflect.hpp"
#include "ordatrix/ordatrix.h"

namespace odx {

/** @cond INTERNAL */
namespace detail {

template <typename T> struct IsU8Array : std::false_type {};
template <size_t N> struct IsU8Array<std::array<uint8_t, N>> : std::true_type {};

template <typename T> struct IsCharArray : std::false_type {};
template <size_t N> struct IsCharArray<std::array<char, N>> : std::true_type {};

template <typename T> consteval bool valid_cbor_struct_meta() noexcept {
    using CleanT = std::remove_cvref_t<T>;
    constexpr auto fields = StructMeta<CleanT>::fields();
    constexpr size_t n = std::tuple_size_v<decltype(fields)>;
    if ((n == 0U) || (n > ODX_SCHEMA_MAX_FIELDS)) { return false; }
    std::array<std::string_view, (n > 0U ? n : 1U)> names{};
    size_t idx = 0U;
    bool valid = true;
    std::apply(
        [&](const auto &...f) {
            (([&]() {
                 if (f.name.empty() || (f.name.find('\0') != std::string_view::npos)) { valid = false; }
                 names[idx++] = f.name;
             })(),
             ...);
        },
        fields);
    if (!valid) { return false; }
    for (size_t i = 0U; i < n; ++i) {
        for (size_t j = 0U; j < i; ++j) {
            if (names[j] == names[i]) { return false; }
        }
    }
    return true;
}

template <ReflectedStruct T> odx_status_t encode_cbor_struct(odx_cbor_enc_t &enc, const T &obj) noexcept;

template <ReflectedStruct T> odx_status_t decode_cbor_struct(odx_cbor_dec_t &dec, T &out) noexcept;

template <typename V> odx_status_t encode_cbor_aggregate(odx_cbor_enc_t &enc, const V &v) noexcept {
    using CleanV = std::remove_cvref_t<V>;
    if constexpr (IsU8Array<CleanV>::value) {
        return odx_cbor_enc_bytes(&enc, v.data(), v.size());
    } else if constexpr (IsCharArray<CleanV>::value) {
        size_t len = 0U;
        while ((len < v.size()) && (v[len] != '\0')) {
            len++;
        }
        return odx_cbor_enc_text(&enc, v.data(), len);
    } else if constexpr (ReflectedStruct<CleanV>) {
        return encode_cbor_struct(enc, v);
    } else {
        static_assert(!sizeof(CleanV), "Unsupported type for CBOR serialization");
        return ODX_ERR_NOT_SUPPORTED;
    }
}

template <typename V> odx_status_t encode_cbor_value(odx_cbor_enc_t &enc, const V &v) noexcept {
    using CleanV = std::remove_cvref_t<V>;
    if constexpr (std::is_same_v<CleanV, bool>) {
        return odx_cbor_enc_bool(&enc, v);
    } else if constexpr (std::is_unsigned_v<CleanV>) {
        return odx_cbor_enc_uint(&enc, static_cast<uint64_t>(v));
    } else if constexpr (std::is_signed_v<CleanV> && std::is_integral_v<CleanV>) {
        return odx_cbor_enc_int(&enc, static_cast<int64_t>(v));
    } else if constexpr (std::is_same_v<CleanV, float>) {
        return odx_cbor_enc_f32(&enc, v);
    } else if constexpr (std::is_same_v<CleanV, double>) {
        return odx_cbor_enc_f64(&enc, v);
    } else {
        return encode_cbor_aggregate(enc, v);
    }
}

template <typename V> odx_status_t decode_cbor_value(odx_cbor_dec_t &dec, V &v) noexcept {
    using CleanV = std::remove_cvref_t<V>;
    if constexpr (std::is_same_v<CleanV, bool>) {
        return odx_cbor_dec_get_bool(&dec, &v);
    } else if constexpr (std::is_unsigned_v<CleanV>) {
        uint64_t u = 0ULL;
        odx_status_t st = odx_cbor_dec_get_uint(&dec, &u);
        if (st != ODX_OK) { return st; }
        if (u > static_cast<uint64_t>((std::numeric_limits<CleanV>::max)())) { return ODX_ERR_CBOR_TYPE; }
        v = static_cast<CleanV>(u);
        return ODX_OK;
    } else if constexpr (std::is_signed_v<CleanV> && std::is_integral_v<CleanV>) {
        int64_t iv = 0;
        odx_status_t st = odx_cbor_dec_get_int(&dec, &iv);
        if (st != ODX_OK) { return st; }
        if ((iv < static_cast<int64_t>((std::numeric_limits<CleanV>::min)())) ||
            (iv > static_cast<int64_t>((std::numeric_limits<CleanV>::max)()))) {
            return ODX_ERR_CBOR_TYPE;
        }
        v = static_cast<CleanV>(iv);
        return ODX_OK;
    } else if constexpr (std::is_same_v<CleanV, float>) {
        return odx_cbor_dec_get_f32(&dec, &v);
    } else if constexpr (std::is_same_v<CleanV, double>) {
        return odx_cbor_dec_get_f64(&dec, &v);
    } else if constexpr (IsU8Array<CleanV>::value) {
        const uint8_t *p = nullptr;
        size_t n = 0U;
        odx_status_t st = odx_cbor_dec_get_bytes(&dec, &p, &n);
        if (st != ODX_OK) { return st; }
        if (n != v.size()) { return ODX_ERR_BAD_LENGTH; }
        if constexpr (std::tuple_size_v<CleanV> > 0U) { std::memcpy(v.data(), p, n); }
        return ODX_OK;
    } else if constexpr (IsCharArray<CleanV>::value) {
        const char *p = nullptr;
        size_t n = 0U;
        odx_status_t st = odx_cbor_dec_get_text(&dec, &p, &n);
        if (st != ODX_OK) { return st; }
        if (n >= v.size()) { return ODX_ERR_BUFFER_TOO_SMALL; }
        for (size_t idx = 0U; idx < n; ++idx) {
            if (p[idx] == '\0') { return ODX_ERR_CBOR_SYNTAX; }
        }
        v.fill('\0');
        if (n > 0U) { std::memcpy(v.data(), p, n); }
        return ODX_OK;
    } else if constexpr (ReflectedStruct<CleanV>) {
        return decode_cbor_struct(dec, v);
    } else {
        static_assert(!sizeof(CleanV), "Unsupported type for CBOR deserialization");
        return ODX_ERR_NOT_SUPPORTED;
    }
}

template <ReflectedStruct T> odx_status_t encode_cbor_struct(odx_cbor_enc_t &enc, const T &obj) noexcept {
    static_assert(valid_cbor_struct_meta<T>(), "Struct must declare 1..64 unique non-empty field names");
    constexpr auto fields = StructMeta<std::remove_cvref_t<T>>::fields();
    odx_status_t st = odx_cbor_enc_map(&enc, std::tuple_size_v<decltype(fields)>);
    if (st != ODX_OK) { return st; }
    std::apply(
        [&](const auto &...f) {
            (([&]() {
                 if (st == ODX_OK) { st = odx_cbor_enc_text(&enc, f.name.data(), f.name.size()); }
                 if (st == ODX_OK) {
                     const auto val = detail::read_member_unaligned(obj, f.member);
                     st = encode_cbor_value(enc, val);
                 }
             })(),
             ...);
        },
        fields);
    return st;
}

template <typename Field, typename T>
odx_status_t decode_cbor_struct_field(odx_cbor_dec_t &dec, T &out, const Field &f, uint64_t bit,
                                      uint64_t &seen_mask) noexcept {
    if ((seen_mask & bit) != 0ULL) { return ODX_ERR_CBOR_SYNTAX; }
    seen_mask |= bit;
    using MemberT = typename Field::value_type;
    MemberT local{};
    odx_status_t st = decode_cbor_value(dec, local);
    if (st == ODX_OK) { detail::write_member_unaligned(out, f.member, local); }
    return st;
}

template <ReflectedStruct T>
odx_status_t decode_cbor_struct_entry(odx_cbor_dec_t &dec, T &out, std::string_view key, uint64_t &seen_mask,
                                      bool &matched) noexcept {
    constexpr auto fields = StructMeta<std::remove_cvref_t<T>>::fields();
    odx_status_t st = ODX_OK;
    size_t fidx = 0U;
    std::apply(
        [&](const auto &...f) {
            (([&]() {
                 if (!matched && (st == ODX_OK) && (key == f.name)) {
                     matched = true;
                     st = decode_cbor_struct_field(dec, out, f, 1ULL << fidx, seen_mask);
                 }
                 fidx++;
             })(),
             ...);
        },
        fields);
    return st;
}

template <ReflectedStruct T> odx_status_t decode_cbor_struct(odx_cbor_dec_t &dec, T &out) noexcept {
    static_assert(valid_cbor_struct_meta<T>(), "Struct must declare 1..64 unique non-empty field names");
    size_t pairs = 0U;
    odx_status_t st = odx_cbor_dec_get_map(&dec, &pairs);
    if (st != ODX_OK) { return st; }
    constexpr size_t field_count = std::tuple_size_v<decltype(StructMeta<std::remove_cvref_t<T>>::fields())>;
    constexpr uint64_t expected_mask = (field_count == 64U) ? ~0ULL : ((1ULL << field_count) - 1ULL);
    uint64_t seen_mask = 0ULL;

    for (size_t i = 0U; i < pairs; ++i) {
        const char *k = nullptr;
        size_t klen = 0U;
        st = odx_cbor_dec_get_text(&dec, &k, &klen);
        if (st != ODX_OK) { return st; }
        std::string_view key = (k != nullptr) ? std::string_view(k, klen) : std::string_view{};
        bool matched = false;
        st = decode_cbor_struct_entry(dec, out, key, seen_mask, matched);
        if (st != ODX_OK) { return st; }
        if (!matched) { (void)odx_cbor_dec_skip(&dec); }
    }
    return (seen_mask == expected_mask) ? ODX_OK : ODX_ERR_CBOR_MISSING;
}

} /* namespace detail */
/** @endcond */

/** @brief Serialize a `ReflectedStruct` value as a deterministic CBOR string-keyed map into `out`.
 */
template <ReflectedStruct T> Status encode_cbor(const T &obj, std::span<uint8_t> out, size_t &out_len) noexcept {
    out_len = 0U;
    if (out.data() == nullptr) { return Status::InvalidArg; }
    odx_cbor_enc_t enc{};
    odx_cbor_enc_init(&enc, out.data(), out.size());
    odx_status_t st = detail::encode_cbor_struct(enc, obj);
    if (st == ODX_OK) { out_len = odx_cbor_enc_size(&enc); }
    return to_status(st);
}

/** @brief Validate and decode a CBOR map payload into reflected struct `out`. */
template <ReflectedStruct T> Status decode_cbor(std::span<const uint8_t> payload, T &out) noexcept {
    if (payload.empty()) { return Status::CborSyntax; }
    odx_status_t vst = odx_cbor_validate(payload.data(), payload.size());
    if (vst != ODX_OK) { return to_status(vst); }
    odx_cbor_dec_t dec{};
    odx_cbor_dec_init(&dec, payload.data(), payload.size());
    T tmp{};
    odx_status_t st = detail::decode_cbor_struct(dec, tmp);
    if (st != ODX_OK) { return to_status(st); }
    out = tmp;
    return Status::Ok;
}

} /* namespace odx */

#endif /* ORDATRIX_DETAIL_CBOR_BIND_HPP */
