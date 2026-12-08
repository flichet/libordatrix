/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_cpp_schema.hpp
 * @brief Compile-time telemetry schema generator (`SchemaDef`), runtime decoder (`SchemaView`), and
 * `BlobTx`.
 */
#ifndef ORDATRIX_DETAIL_CPP_SCHEMA_HPP
#define ORDATRIX_DETAIL_CPP_SCHEMA_HPP

#include <array>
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

/** @brief Compile-time validated C11 `odx_schema_desc_t` builder for `ReflectedStruct` type `T`. */
template <ReflectedStruct T> class SchemaDef {
public:
    static constexpr uint16_t schema_id = schema_id_v<T>;     /**< Compile-time computed schema hash ID. */
    static constexpr uint16_t rec_size = wire_size_v<T>;      /**< Compact Little-Endian wire record size (B). */
    static constexpr uint16_t field_count = field_count_v<T>; /**< Number of reflected telemetry fields. */

    /** @brief Populate field descriptors and compute canonical `schema_id` at compile time or init.
     */
    constexpr SchemaDef() noexcept {
        detail::assert_valid_telemetry_struct<T>();
        constexpr auto meta_fields = StructMeta<std::remove_cvref_t<T>>::fields();
        size_t i = 0U;
        uint16_t offset = 0U;
        std::apply(
            [&](const auto &...f) {
                (([&]() {
                     odx_field_desc_t fd{};
                     fd.field_id = f.field_id;
                     fd.type = static_cast<uint8_t>(f.type);
                     fd.reserved = 0U;
                     fd.offset = offset;
                     fd.size = f.wire_size;
                     for (size_t c = 0U; c < f.name.size(); ++c) {
                         fd.name[c] = f.name[c];
                     }
                     fields_[i++] = fd;
                     offset = static_cast<uint16_t>(offset + f.wire_size);
                 })(),
                 ...);
            },
            meta_fields);
        desc_.schema_id = schema_id;
        desc_.rec_size = rec_size;
        desc_.field_count = field_count;
        desc_.fields = fields_.data();
    }

    /** @brief Copy-construct schema definition and rebind internal `desc_.fields` pointer. */
    SchemaDef(const SchemaDef &other) noexcept : fields_(other.fields_), desc_(other.desc_) {
        desc_.fields = fields_.data();
    }
    /** @brief Copy-assign schema definition and rebind internal `desc_.fields` pointer. */
    SchemaDef &operator=(const SchemaDef &other) noexcept {
        if (this != &other) {
            fields_ = other.fields_;
            desc_ = other.desc_;
            desc_.fields = fields_.data();
        }
        return *this;
    }

    /** @brief Return the underlying C schema descriptor reference. */
    const odx_schema_desc_t &desc() const noexcept { return desc_; }

    /** @brief Encode this schema descriptor as a CBOR manifest payload into `out`. */
    Status encode_cbor(std::span<uint8_t> out, size_t &out_len) const noexcept {
        return to_status(odx_schema_encode_cbor(&desc_, out.data(), out.size(), &out_len));
    }

    /** @brief Encode this schema descriptor as a CBOR manifest payload, returning `uint16_t` byte
     * count. */
    Status encode_cbor(std::span<uint8_t> out, uint16_t &out_len) const noexcept {
        size_t written = 0U;
        odx_status_t st = odx_schema_encode_cbor(&desc_, out.data(), out.size(), &written);
        if (st == ODX_OK) { out_len = static_cast<uint16_t>(written); }
        return to_status(st);
    }

private:
    std::array<odx_field_desc_t, field_count_v<T>> fields_{};
    odx_schema_desc_t desc_{};
};

/** @brief Runtime CBOR schema decoder enabling dynamic field inspection and typed unpacking. */
class SchemaView {
public:
    /** @brief Decode and validate a received CBOR schema manifest payload into `fields_`. */
    Status decode(std::span<const uint8_t> cbor) noexcept {
        return to_status(odx_schema_decode_cbor(cbor.data(), cbor.size(), fields_.data(),
                                                static_cast<uint16_t>(fields_.size()), &desc_));
    }

    /** @brief Extract one named field from binary telemetry record `rec` into `out_val`. */
    Status read_field(std::string_view name, std::span<const uint8_t> rec, odx_field_val_t &out_val) const noexcept {
        std::array<char, ODX_SCHEMA_NAME_MAX> nbuf{};
        if ((name.size() >= nbuf.size()) || (name.find('\0') != std::string_view::npos)) { return Status::InvalidArg; }
        if (rec.size() > 0xFFFFU) { return Status::BadLength; }
        std::memcpy(nbuf.data(), name.data(), name.size());
        uint16_t idx = 0U;
        odx_status_t st = odx_schema_find_field(&desc_, nbuf.data(), &idx);
        if (st != ODX_OK) { return to_status(st); }
        return to_status(odx_schema_read_field(&desc_, idx, rec.data(), static_cast<uint16_t>(rec.size()), &out_val));
    }

    /** @brief Verify schema layout matches `T` and unpack Little-Endian wire record `rec` into
     * `out`. */
    template <ReflectedStruct T> Status unpack(std::span<const uint8_t> rec, T &out) const noexcept {
        detail::assert_valid_telemetry_struct<T>();
        if (odx_schema_validate(&desc_) != ODX_OK) { return Status::SchemaInvalid; }
        if ((desc_.schema_id != schema_id_v<T>) || (desc_.rec_size != wire_size_v<T>) ||
            (desc_.field_count != field_count_v<T>)) {
            return Status::SchemaInvalid;
        }
        constexpr auto fields = StructMeta<std::remove_cvref_t<T>>::fields();
        size_t idx = 0U;
        uint16_t expected_off = 0U;
        bool match = true;
        std::apply(
            [&](const auto &...f) {
                (([&]() {
                     const odx_field_desc_t &d = desc_.fields[idx++];
                     if ((d.field_id != f.field_id) || (d.type != static_cast<uint8_t>(f.type)) ||
                         (d.offset != expected_off) || (d.size != f.wire_size)) {
                         match = false;
                     }
                     expected_off = static_cast<uint16_t>(expected_off + f.wire_size);
                 })(),
                 ...);
            },
            fields);
        if (!match) { return Status::SchemaInvalid; }
        return unpack_record<T>(rec, out);
    }

    /** @brief Return the decoded `odx_schema_desc_t` metadata descriptor. */
    const odx_schema_desc_t &desc() const noexcept { return desc_; }

private:
    std::array<odx_field_desc_t, ODX_SCHEMA_MAX_FIELDS> fields_{};
    odx_schema_desc_t desc_{};
};

template <size_t RxCap, size_t TxCap> class Session;

/** @brief Zero-allocation chunked BLOB sender wrapping `odx_blob_tx_t`. */
class BlobTx {
public:
    /** @brief Bind `data` to `sess` for chunked transfer with optional `chunk_size` (`0` = max
     * frame payload). */
    template <size_t RxCap, size_t TxCap>
    Status init(Session<RxCap, TxCap> &sess, uint16_t blob_type, std::span<const uint8_t> data,
                uint16_t chunk_size = 0U) noexcept {
        if (data.size() > (std::numeric_limits<uint32_t>::max)()) { return Status::InvalidArg; }
        return to_status(odx_blob_tx_init(&raw_, sess.raw(), blob_type, data.data(), static_cast<uint32_t>(data.size()),
                                          chunk_size));
    }
    /** @brief Queue the initial `ODX_MSG_BLOB_START` control frame. */
    Status send_start(uint32_t *req_id = nullptr) noexcept { return to_status(odx_blob_tx_send_start(&raw_, req_id)); }
    /** @brief Queue the next chunk (`Status::BlobState` indicates all chunks are already queued).
     */
    Status send_next_chunk(uint32_t *req_id = nullptr) noexcept {
        return to_status(odx_blob_tx_send_next_chunk(&raw_, req_id));
    }
    /** @brief Queue `ODX_MSG_BLOB_FINISH` to finalize checksum validation on the peer. */
    Status send_finish(uint32_t *req_id = nullptr) noexcept {
        return to_status(odx_blob_tx_send_finish(&raw_, req_id));
    }
    /** @brief Queue `ODX_MSG_BLOB_ABORT` for `blob_type` with abort status `reason`. */
    Status send_abort(uint16_t blob_type, Status reason = Status::Rejected, uint32_t *req_id = nullptr) noexcept {
        return to_status(odx_session_send_blob_abort(raw_.sess, blob_type, static_cast<odx_status_t>(reason), req_id));
    }
    /** @brief Return true once all chunks up to `total_size` have been queued. */
    bool all_chunks_sent() const noexcept { return raw_.offset == raw_.total_size; }
    /** @brief Return mutable pointer to underlying `odx_blob_tx_t`. */
    odx_blob_tx_t *raw() noexcept { return &raw_; }
    /** @brief Return const pointer to underlying `odx_blob_tx_t`. */
    const odx_blob_tx_t *raw() const noexcept { return &raw_; }

private:
    odx_blob_tx_t raw_{};
};

} /* namespace odx */

#endif /* ORDATRIX_DETAIL_CPP_SCHEMA_HPP */
