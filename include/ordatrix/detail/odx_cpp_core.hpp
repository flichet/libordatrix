/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_cpp_core.hpp
 * @brief Strongly-typed C++20 status enums, CRC/float/CBOR helpers, and handler adaptation.
 */
#ifndef ORDATRIX_DETAIL_CPP_CORE_HPP
#define ORDATRIX_DETAIL_CPP_CORE_HPP

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "ordatrix/ordatrix.h"
#include "ordatrix/odx_units.h"

namespace odx {

inline constexpr uint32_t kVersionMajor = ODX_VERSION_MAJOR;  /**< Compiled major version. */
inline constexpr uint32_t kVersionMinor = ODX_VERSION_MINOR;  /**< Compiled minor version. */
inline constexpr uint32_t kVersionPatch = ODX_VERSION_PATCH;  /**< Compiled patch version. */
inline constexpr uint32_t kProtoVersion = ODX_PROTO_VERSION;  /**< On-wire protocol version. */
inline constexpr uint16_t kMaxFrameSize = ODX_MAX_FRAME_SIZE; /**< Maximum wire frame ceiling (B). */
inline constexpr uint32_t kMaxBlobSize = ODX_MAX_BLOB_SIZE;   /**< Maximum single BLOB size (B). */

/// @brief Return library version string (`"1.0.0"`).
inline const char *version_string() noexcept { return odx_version_string(); }
/// @brief Return packed `(major << 16) | (minor << 8) | patch` library version.
inline uint32_t version_packed() noexcept { return odx_version_packed(); }

/** @brief C++20 scoped status enum mirroring `odx_status_t`. */
enum class Status : int32_t {
    Ok = ODX_OK,
    InvalidArg = ODX_ERR_INVALID_ARG,
    BufferTooSmall = ODX_ERR_BUFFER_TOO_SMALL,
    MtuExceeded = ODX_ERR_MTU_EXCEEDED,
    BadMagic = ODX_ERR_BAD_MAGIC,
    BadVersion = ODX_ERR_BAD_VERSION,
    BadMsgType = ODX_ERR_BAD_MSG_TYPE,
    BadLength = ODX_ERR_BAD_LENGTH,
    BadCrc = ODX_ERR_BAD_CRC,
    BadNodeId = ODX_ERR_BAD_NODE_ID,
    BadBootId = ODX_ERR_BAD_BOOT_ID,
    NotFinite = ODX_ERR_NOT_FINITE,
    Stale = ODX_ERR_STALE,
    Io = ODX_ERR_IO,
    TxBusy = ODX_ERR_TX_BUSY,
    Timeout = ODX_ERR_TIMEOUT,
    SboNotArmed = ODX_ERR_SBO_NOT_ARMED,
    SboBadToken = ODX_ERR_SBO_BAD_TOKEN,
    SboCmdMismatch = ODX_ERR_SBO_CMD_MISMATCH,
    SboExpired = ODX_ERR_SBO_EXPIRED,
    CborSyntax = ODX_ERR_CBOR_SYNTAX,
    CborType = ODX_ERR_CBOR_TYPE,
    CborDepth = ODX_ERR_CBOR_DEPTH,
    SchemaUnknown = ODX_ERR_SCHEMA_UNKNOWN,
    NotFound = SchemaUnknown,
    SchemaInvalid = ODX_ERR_SCHEMA_INVALID,
    BlobState = ODX_ERR_BLOB_STATE,
    BlobOffset = ODX_ERR_BLOB_OFFSET,
    BlobCrc = ODX_ERR_BLOB_CRC,
    Rejected = ODX_ERR_REJECTED,
    AccessDenied = Rejected,
    NotSupported = ODX_ERR_NOT_SUPPORTED,
    Incomplete = ODX_ERR_INCOMPLETE,
    CborMissing = ODX_ERR_CBOR_MISSING,
    OutOfRange = ODX_ERR_OUT_OF_RANGE,
    ReadOnly = ODX_ERR_READ_ONLY,
    TooLarge = ODX_ERR_TOO_LARGE,
    Busy = ODX_ERR_BUSY
};

/** @brief CRC integrity profile enum mirroring `odx_crc_profile_t`. */
enum class CrcProfile : uint8_t {
    Crc32c = ODX_CRC32C,
    Crc8Fast = ODX_CRC8_FAST,
    Crc16K4 = ODX_CRC16_K4,
    Crc32K6 = ODX_CRC32_K6
};

/** @brief OMG DDS v1.4 inspired per-sample delivery Quality of Service policy. */
enum class Qos : uint8_t {
    BestEffort = ODX_QOS_BEST_EFFORT, /**< Unacknowledged fast datagram telemetry. */
    Reliable = ODX_QOS_RELIABLE       /**< Lossless `KEEP_ALL` delivery over pipe, ARQ, or `EVENT_PUSH`. */
};

/** @brief Wire message type enum mirroring `ODX_MSG_*` constants. */
enum class MsgType : uint8_t {
    TelemetryBatch = ODX_MSG_TELEMETRY_BATCH,
    TelemetryFrag = ODX_MSG_TELEMETRY_FRAG,
    Heartbeat = ODX_MSG_HEARTBEAT,
    Ack = ODX_MSG_ACK,
    Nack = ODX_MSG_NACK,
    SchemaReq = ODX_MSG_SCHEMA_REQ,
    SchemaResp = ODX_MSG_SCHEMA_RESP,
    CmdExec = ODX_MSG_CMD_EXEC,
    CmdPrepare = ODX_MSG_CMD_PREPARE,
    CmdPrepareAck = ODX_MSG_CMD_PREPARE_ACK,
    CmdCommit = ODX_MSG_CMD_COMMIT,
    CmdCancel = ODX_MSG_CMD_CANCEL,
    BlobStart = ODX_MSG_BLOB_START,
    BlobChunk = ODX_MSG_BLOB_CHUNK,
    BlobFinish = ODX_MSG_BLOB_FINISH,
    BlobAbort = ODX_MSG_BLOB_ABORT,
    BufSingle = ODX_MSG_BUF_SINGLE
};

/** @brief Diagnostic NACK reason enum mirroring `ODX_NACK_*` constants. */
enum class NackReason : uint16_t {
    None = ODX_NACK_NONE,
    BadVersion = ODX_NACK_BAD_VERSION,
    BadMsgType = ODX_NACK_BAD_MSG_TYPE,
    BadNodeId = ODX_NACK_BAD_NODE_ID,
    BadLength = ODX_NACK_BAD_LENGTH,
    BadCrc = ODX_NACK_BAD_CRC,
    InvalidPayload = ODX_NACK_INVALID_PAYLOAD,
    NotFinite = ODX_NACK_NOT_FINITE,
    SboNotArmed = ODX_NACK_SBO_NOT_ARMED,
    SboBadToken = ODX_NACK_SBO_BAD_TOKEN,
    SboCmdMismatch = ODX_NACK_SBO_CMD_MISMATCH,
    SboExpired = ODX_NACK_SBO_EXPIRED,
    SchemaUnknown = ODX_NACK_SCHEMA_UNKNOWN,
    BlobState = ODX_NACK_BLOB_STATE,
    BlobOffset = ODX_NACK_BLOB_OFFSET,
    BlobCrc = ODX_NACK_BLOB_CRC,
    Rejected = ODX_NACK_REJECTED,
    OutOfRange = ODX_NACK_OUT_OF_RANGE,
    ReadOnly = ODX_NACK_READ_ONLY,
    TooLarge = ODX_NACK_TOO_LARGE,
    Busy = ODX_NACK_BUSY
};

/** @brief Telemetry record field type enum mirroring `odx_field_type_t`. */
enum class FieldType : uint8_t {
    U8 = ODX_FIELD_U8,
    I8 = ODX_FIELD_I8,
    U16 = ODX_FIELD_U16,
    I16 = ODX_FIELD_I16,
    U32 = ODX_FIELD_U32,
    I32 = ODX_FIELD_I32,
    U64 = ODX_FIELD_U64,
    I64 = ODX_FIELD_I64,
    F32 = ODX_FIELD_F32,
    F64 = ODX_FIELD_F64,
    Bitmask = ODX_FIELD_BITMASK,
    Bytes = ODX_FIELD_BYTES
};

/** @brief Result passed to client command/SBO completion handlers. */
struct CmdResult {
    Status status{Status::Ok};                /**< Completion status code. */
    NackReason nack_reason{NackReason::None}; /**< Remote NACK reason if rejected. */
    uint16_t cmd_id{0U};                      /**< Command, parameter, or buffer ID. */
    uint32_t req_id{0U};                      /**< Correlated request sequence ID. */
    bool idempotent_hit{false};               /**< True if satisfied via peer idempotency cache. */

    /** @brief Return true when `status == Status::Ok`. */
    bool ok() const noexcept { return status == Status::Ok; }
};

/** @brief Generic non-void value-or-status return wrapper (`Result<T>`). */
template <typename T> struct Result {
    Status status{Status::Ok}; /**< Operation completion status. */
    T value{};                 /**< Decoded value when `ok()` holds. */

    /** @brief Return true when `status == Status::Ok`. */
    constexpr bool ok() const noexcept { return status == Status::Ok; }
    /** @brief Return decoded `value` when `ok()`, otherwise `fallback`. */
    [[nodiscard]] constexpr T value_or(T fallback) const noexcept { return ok() ? value : fallback; }
    /** @brief Access decoded `value` reference. */
    [[nodiscard]] constexpr const T &operator*() const noexcept { return value; }
    /** @brief Boolean contextual conversion equivalent to `ok()`. */
    constexpr explicit operator bool() const noexcept { return ok(); }
};

/** @brief Concept satisfied by link wrappers exposing raw C handle `odx_link_t *raw()`. */
template <typename T>
concept RawLinkProvider = requires(T &link) {
    { link.raw() };
} && std::is_same_v<decltype(std::declval<T &>().raw()), odx_link_t *>;

/** @brief Convert C status code `st` into `odx::Status`. */
inline Status to_status(odx_status_t st) noexcept { return static_cast<Status>(st); }
/** @brief Return short static ASCII name for `st` (e.g. `"OK"`, `"OUT_OF_RANGE"`). */
inline const char *to_string(Status st) noexcept { return odx_status_str(static_cast<odx_status_t>(st)); }
/** @brief Return true when `st == Status::Ok`. */
inline bool ok(Status st) noexcept { return st == Status::Ok; }

/** @brief Compute Castagnoli CRC-32C over byte span `data`. */
inline uint32_t crc32c(std::span<const uint8_t> data) noexcept { return odx_crc32c(data.data(), data.size()); }

/** @brief Compute Koopman CRC-8-Fast over byte span `data`. */
inline uint8_t crc8_fast(std::span<const uint8_t> data) noexcept { return odx_crc8_fast(data.data(), data.size()); }

/** @brief Compute Koopman CRC-16-K4 over byte span `data`. */
inline uint16_t crc16_k4(std::span<const uint8_t> data) noexcept { return odx_crc16_k4(data.data(), data.size()); }

/** @brief Compute Koopman CRC-32-K6 over byte span `data`. */
inline uint32_t crc32_k6(std::span<const uint8_t> data) noexcept { return odx_crc32_k6(data.data(), data.size()); }

/** @brief Compute generalized CRC profile checksum over byte span `data`. */
inline uint32_t crc_compute(CrcProfile profile, std::span<const uint8_t> data) noexcept {
    return odx_crc_compute(static_cast<odx_crc_profile_t>(profile), data.data(), data.size());
}

/** @brief Return true when `val` is finite (not NaN or Inf). */
inline bool is_finite(float val) noexcept { return odx_is_finite_f32(val); }
/** @brief Return true when `val` is finite (not NaN or Inf). */
inline bool is_finite(double val) noexcept { return odx_is_finite_f64(val); }

/** @brief Strictly validate a single RFC 8949 micro-CBOR payload span. */
inline Status validate_cbor(std::span<const uint8_t> data) noexcept {
    return to_status(odx_cbor_validate(data.data(), data.size()));
}

/** @brief Zero-allocation C++20 micro-CBOR encoder wrapping `odx_cbor_enc_t`. */
class CborEncoder {
public:
    /** @brief Initialize encoder writing into caller byte span `out`. */
    explicit CborEncoder(std::span<uint8_t> out) noexcept { odx_cbor_enc_init(&enc_, out.data(), out.size()); }
    /** @brief Append an unsigned integer item. */
    Status write_uint(uint64_t val) noexcept { return to_status(odx_cbor_enc_uint(&enc_, val)); }
    /** @brief Append a signed integer item. */
    Status write_int(int64_t val) noexcept { return to_status(odx_cbor_enc_int(&enc_, val)); }
    /** @brief Append a byte string item. */
    Status write_bytes(std::span<const uint8_t> b) noexcept {
        return to_status(odx_cbor_enc_bytes(&enc_, b.data(), b.size()));
    }
    /** @brief Append a UTF-8 text string item. */
    Status write_text(std::string_view sv) noexcept {
        return to_status(odx_cbor_enc_text(&enc_, sv.data(), sv.size()));
    }
    /** @brief Append a definite-length array header. */
    Status write_array(size_t count) noexcept { return to_status(odx_cbor_enc_array(&enc_, count)); }
    /** @brief Append a definite-length map header. */
    Status write_map(size_t pairs) noexcept { return to_status(odx_cbor_enc_map(&enc_, pairs)); }
    /** @brief Append a boolean simple value. */
    Status write_bool(bool v) noexcept { return to_status(odx_cbor_enc_bool(&enc_, v)); }
    /** @brief Append a null simple value. */
    Status write_null() noexcept { return to_status(odx_cbor_enc_null(&enc_)); }
    /** @brief Append a finite binary32 float. */
    Status write_f32(float v) noexcept { return to_status(odx_cbor_enc_f32(&enc_, v)); }
    /** @brief Append a finite binary64 float. */
    Status write_f64(double v) noexcept { return to_status(odx_cbor_enc_f64(&enc_, v)); }
    /** @brief Return span covering all encoded CBOR bytes written so far. */
    std::span<const uint8_t> encoded() const noexcept {
        return std::span<const uint8_t>(enc_.buf, odx_cbor_enc_size(&enc_));
    }

private:
    odx_cbor_enc_t enc_{};
};

/** @brief Zero-copy C++20 micro-CBOR decoder wrapping `odx_cbor_dec_t`. */
class CborDecoder {
public:
    /** @brief Initialize decoder over immutable input span `in`. */
    explicit CborDecoder(std::span<const uint8_t> in) noexcept { odx_cbor_dec_init(&dec_, in.data(), in.size()); }
    /** @brief Return unread byte count left in the input span. */
    size_t remaining() const noexcept { return odx_cbor_dec_remaining(&dec_); }
    /** @brief Peek the type tag of the next CBOR item without advancing. */
    Status peek_type(odx_cbor_type_t &out) const noexcept { return to_status(odx_cbor_dec_peek_type(&dec_, &out)); }
    /** @brief Read an unsigned integer item into `out`. */
    Status read_uint(uint64_t &out) noexcept { return to_status(odx_cbor_dec_get_uint(&dec_, &out)); }
    /** @brief Read a signed integer item into `out`. */
    Status read_int(int64_t &out) noexcept { return to_status(odx_cbor_dec_get_int(&dec_, &out)); }
    /** @brief Read a zero-copy byte string slice into `out`. */
    Status read_bytes(std::span<const uint8_t> &out) noexcept {
        const uint8_t *p = nullptr;
        size_t n = 0U;
        odx_status_t st = odx_cbor_dec_get_bytes(&dec_, &p, &n);
        if (st == ODX_OK) { out = std::span<const uint8_t>(p, n); }
        return to_status(st);
    }
    /** @brief Read a zero-copy UTF-8 text string slice into `out`. */
    Status read_text(std::string_view &out) noexcept {
        const char *p = nullptr;
        size_t n = 0U;
        odx_status_t st = odx_cbor_dec_get_text(&dec_, &p, &n);
        if (st == ODX_OK) { out = (p != nullptr) ? std::string_view(p, n) : std::string_view{}; }
        return to_status(st);
    }
    /** @brief Read a definite-length array header element count. */
    Status read_array(size_t &count) noexcept { return to_status(odx_cbor_dec_get_array(&dec_, &count)); }
    /** @brief Read a definite-length map header pair count. */
    Status read_map(size_t &pairs) noexcept { return to_status(odx_cbor_dec_get_map(&dec_, &pairs)); }
    /** @brief Read a boolean simple value into `out`. */
    Status read_bool(bool &out) noexcept { return to_status(odx_cbor_dec_get_bool(&dec_, &out)); }
    /** @brief Consume a null simple value. */
    Status read_null() noexcept { return to_status(odx_cbor_dec_get_null(&dec_)); }
    /** @brief Read a finite binary32/16 float into `out`. */
    Status read_f32(float &out) noexcept { return to_status(odx_cbor_dec_get_f32(&dec_, &out)); }
    /** @brief Read a finite binary64/32/16 float into `out`. */
    Status read_f64(double &out) noexcept { return to_status(odx_cbor_dec_get_f64(&dec_, &out)); }
    /** @brief Skip one complete CBOR item. */
    Status skip() noexcept { return to_status(odx_cbor_dec_skip(&dec_)); }

private:
    odx_cbor_dec_t dec_{};
};

/** @cond INTERNAL */
namespace detail {
using U8Span = std::span<uint8_t>;
using CU8Span = std::span<const uint8_t>;

template <typename Handler> inline void bind_telemetry_schema_callbacks(odx_app_callbacks_t &cbs) noexcept {
    if constexpr (requires(Handler &h, const odx_hdr_t &hdr, CU8Span rec) { h.on_telemetry(hdr, rec); }) {
        cbs.on_telemetry = [](void *ctx, const odx_hdr_t *hdr, const uint8_t *rec, uint16_t sz) {
            static_cast<Handler *>(ctx)->on_telemetry(*hdr, CU8Span(rec, sz));
        };
    }
    if constexpr (requires(Handler &h, uint16_t sid, U8Span out, uint16_t &len) { h.on_schema_read(sid, out, len); }) {
        cbs.on_schema_read = [](void *ctx, uint16_t sid, uint8_t *out, uint16_t *out_len) -> odx_status_t {
            uint16_t cap = *out_len;
            return static_cast<odx_status_t>(
                static_cast<Handler *>(ctx)->on_schema_read(sid, U8Span(out, cap), *out_len));
        };
    }
    if constexpr (requires(Handler &h, const odx_hdr_t &hdr, CU8Span p) { h.on_schema_resp(hdr, p); }) {
        cbs.on_schema_resp = [](void *ctx, const odx_hdr_t *hdr, const uint8_t *p, uint16_t len) {
            static_cast<Handler *>(ctx)->on_schema_resp(*hdr, CU8Span(p, len));
        };
    }
    if constexpr (requires(Handler &h, const odx_hdr_t &hdr, std::span<const uint8_t> p) { h.on_response(hdr, p); }) {
        cbs.on_response = [](void *ctx, const odx_hdr_t *hdr, const uint8_t *p, uint16_t len) {
            static_cast<Handler *>(ctx)->on_response(*hdr, std::span<const uint8_t>(p, len));
        };
    }
    if constexpr (requires(Handler &h, uint16_t nid, uint32_t ob, uint32_t nb) { h.on_peer_reboot(nid, ob, nb); }) {
        cbs.on_peer_reboot = [](void *ctx, uint16_t nid, uint32_t ob, uint32_t nb) {
            static_cast<Handler *>(ctx)->on_peer_reboot(nid, ob, nb);
        };
    }
    if constexpr (requires(Handler &h, Status err, const odx_hdr_t *hdr) { h.on_comm_error(err, hdr); }) {
        cbs.on_comm_error = [](void *ctx, odx_status_t err, const odx_hdr_t *hdr) {
            static_cast<Handler *>(ctx)->on_comm_error(to_status(err), hdr);
        };
    } else if constexpr (requires(Handler &h, Status err) { h.on_comm_error(err); }) {
        cbs.on_comm_error = [](void *ctx, odx_status_t err, const odx_hdr_t *) {
            static_cast<Handler *>(ctx)->on_comm_error(to_status(err));
        };
    }
}

template <typename Handler> inline void bind_cmd_callbacks(odx_app_callbacks_t &cbs) noexcept {
    if constexpr (requires(Handler &h, uint16_t cmd, CU8Span p) { h.on_cmd_exec(cmd, p); }) {
        cbs.on_cmd_exec = [](void *ctx, uint16_t cmd, const uint8_t *p, uint16_t len) -> odx_status_t {
            return static_cast<odx_status_t>(static_cast<Handler *>(ctx)->on_cmd_exec(cmd, CU8Span(p, len)));
        };
    }
    if constexpr (requires(Handler &h, uint16_t cmd, CU8Span p) { h.on_cmd_prepare(cmd, p); }) {
        cbs.on_cmd_prepare = [](void *ctx, uint16_t cmd, const uint8_t *p, uint16_t len) -> odx_status_t {
            return static_cast<odx_status_t>(static_cast<Handler *>(ctx)->on_cmd_prepare(cmd, CU8Span(p, len)));
        };
    }
    if constexpr (requires(Handler &h, uint16_t cmd) { h.on_cmd_commit(cmd); }) {
        cbs.on_cmd_commit = [](void *ctx, uint16_t cmd) -> odx_status_t {
            return static_cast<odx_status_t>(static_cast<Handler *>(ctx)->on_cmd_commit(cmd));
        };
    }
    if constexpr (requires(Handler &h, uint16_t cmd) { h.on_cmd_cancel(cmd); }) {
        cbs.on_cmd_cancel = [](void *ctx, uint16_t cmd) { static_cast<Handler *>(ctx)->on_cmd_cancel(cmd); };
    }
}

template <typename Handler> inline void bind_blob_buf_callbacks(odx_app_callbacks_t &cbs) noexcept {
    if constexpr (requires(Handler &h, uint16_t bt, uint32_t sz, uint32_t crc) { h.on_blob_start(bt, sz, crc); }) {
        cbs.on_blob_start = [](void *ctx, uint16_t bt, uint32_t sz, uint32_t crc) -> odx_status_t {
            return static_cast<odx_status_t>(static_cast<Handler *>(ctx)->on_blob_start(bt, sz, crc));
        };
    }
    if constexpr (requires(Handler &h, uint32_t off, CU8Span data) { h.on_blob_chunk(off, data); }) {
        cbs.on_blob_chunk = [](void *ctx, uint32_t off, const uint8_t *d, uint16_t len) -> odx_status_t {
            return static_cast<odx_status_t>(static_cast<Handler *>(ctx)->on_blob_chunk(off, CU8Span(d, len)));
        };
    }
    if constexpr (requires(Handler &h, uint16_t bt, uint32_t sz, uint32_t crc) { h.on_blob_finish(bt, sz, crc); }) {
        cbs.on_blob_finish = [](void *ctx, uint16_t bt, uint32_t sz, uint32_t crc) -> odx_status_t {
            return static_cast<odx_status_t>(static_cast<Handler *>(ctx)->on_blob_finish(bt, sz, crc));
        };
    }
    if constexpr (requires(Handler &h, uint16_t bt, Status r) { h.on_blob_abort(bt, r); }) {
        cbs.on_blob_abort = [](void *ctx, uint16_t bt, odx_status_t r) {
            static_cast<Handler *>(ctx)->on_blob_abort(bt, to_status(r));
        };
    }
    if constexpr (requires(Handler &h, const odx_hdr_t &hdr, CU8Span data) { h.on_buf_single(hdr, data); }) {
        cbs.on_buf_single = [](void *ctx, const odx_hdr_t *hdr, const uint8_t *d, uint16_t len) -> odx_status_t {
            return static_cast<odx_status_t>(static_cast<Handler *>(ctx)->on_buf_single(*hdr, CU8Span(d, len)));
        };
    }
}
} /* namespace detail */
/** @endcond */

/** @brief Build an `odx_app_callbacks_t` table wired via compile-time detection on `Handler`. */
template <typename Handler> odx_app_callbacks_t make_callbacks() noexcept {
    odx_app_callbacks_t cbs{};
    detail::bind_telemetry_schema_callbacks<Handler>(cbs);
    detail::bind_cmd_callbacks<Handler>(cbs);
    detail::bind_blob_buf_callbacks<Handler>(cbs);
    return cbs;
}

/** @brief Physical engineering unit codes mirroring `ODX_UNIT_*`. */
enum class Unit : uint16_t {
    None = ODX_UNIT_NONE,
    One = ODX_UNIT_ONE,
    Percent = ODX_UNIT_PERCENT,
    Ppm = ODX_UNIT_PPM,
    Decibel = ODX_UNIT_DECIBEL,
    Second = ODX_UNIT_SECOND,
    Hertz = ODX_UNIT_HERTZ,
    Rpm = ODX_UNIT_RPM,
    Meter = ODX_UNIT_METER,
    SquareMeter = ODX_UNIT_SQUARE_METER,
    CubicMeter = ODX_UNIT_CUBIC_METER,
    Liter = ODX_UNIT_LITER,
    MeterPerSec = ODX_UNIT_METER_PER_SEC,
    MeterPerSec2 = ODX_UNIT_METER_PER_SEC2,
    Radian = ODX_UNIT_RADIAN,
    DegreeAngle = ODX_UNIT_DEGREE_ANGLE,
    RadPerSec = ODX_UNIT_RAD_PER_SEC,
    RadPerSec2 = ODX_UNIT_RAD_PER_SEC2,
    Gram = ODX_UNIT_GRAM,
    Kilogram = ODX_UNIT_KILOGRAM,
    Newton = ODX_UNIT_NEWTON,
    NewtonMeter = ODX_UNIT_NEWTON_METER,
    Pascal = ODX_UNIT_PASCAL,
    Bar = ODX_UNIT_BAR,
    CubicMeterPerSec = ODX_UNIT_CUBIC_METER_PER_SEC,
    LiterPerMin = ODX_UNIT_LITER_PER_MIN,
    KilogramPerSec = ODX_UNIT_KILOGRAM_PER_SEC,
    Volt = ODX_UNIT_VOLT,
    Ampere = ODX_UNIT_AMPERE,
    Watt = ODX_UNIT_WATT,
    VoltAmpere = ODX_UNIT_VOLT_AMPERE,
    Var = ODX_UNIT_VAR,
    Joule = ODX_UNIT_JOULE,
    WattHour = ODX_UNIT_WATT_HOUR,
    Coulomb = ODX_UNIT_COULOMB,
    AmpereHour = ODX_UNIT_AMPERE_HOUR,
    Ohm = ODX_UNIT_OHM,
    Siemens = ODX_UNIT_SIEMENS,
    Farad = ODX_UNIT_FARAD,
    Henry = ODX_UNIT_HENRY,
    Weber = ODX_UNIT_WEBER,
    Tesla = ODX_UNIT_TESLA,
    Kelvin = ODX_UNIT_KELVIN,
    Celsius = ODX_UNIT_CELSIUS,
    Lux = ODX_UNIT_LUX,
    Lumen = ODX_UNIT_LUMEN,
    Candela = ODX_UNIT_CANDELA,
    Mole = ODX_UNIT_MOLE,
    Ph = ODX_UNIT_PH,
    Bit = ODX_UNIT_BIT,
    Byte = ODX_UNIT_BYTE,
    BitPerSec = ODX_UNIT_BIT_PER_SEC,
    BytePerSec = ODX_UNIT_BYTE_PER_SEC,
    UserMin = ODX_UNIT_USER_MIN
};

/** @brief Decimal SI power-of-10 prefix enum mirroring `ODX_SI_*`. */
enum class SiPrefix : int8_t {
    Yocto = ODX_SI_YOCTO,
    Zepto = ODX_SI_ZEPTO,
    Atto = ODX_SI_ATTO,
    Femto = ODX_SI_FEMTO,
    Pico = ODX_SI_PICO,
    Nano = ODX_SI_NANO,
    Micro = ODX_SI_MICRO,
    Milli = ODX_SI_MILLI,
    Centi = ODX_SI_CENTI,
    Deci = ODX_SI_DECI,
    None = ODX_SI_NONE,
    Deca = ODX_SI_DECA,
    Hecto = ODX_SI_HECTO,
    Kilo = ODX_SI_KILO,
    Mega = ODX_SI_MEGA,
    Giga = ODX_SI_GIGA,
    Tera = ODX_SI_TERA,
    Peta = ODX_SI_PETA,
    Exa = ODX_SI_EXA,
    Zetta = ODX_SI_ZETTA,
    Yotta = ODX_SI_YOTTA
};

/** @brief Return ASCII physical unit symbol for numeric `code` (`""` if unknown). */
inline std::string_view unit_symbol(uint16_t code) noexcept { return odx_unit_symbol(code); }
/** @brief Return ASCII physical unit symbol for `Unit` enumerator (`""` if none). */
inline std::string_view unit_symbol(Unit u) noexcept { return odx_unit_symbol(static_cast<uint16_t>(u)); }
/** @brief Return ASCII decimal SI prefix symbol for base-10 exponent `exp`. */
inline std::string_view si_prefix_symbol(int8_t exp) noexcept { return odx_si_prefix_symbol(exp); }
/** @brief Return ASCII decimal SI prefix symbol for `SiPrefix` enumerator. */
inline std::string_view si_prefix_symbol(SiPrefix p) noexcept { return odx_si_prefix_symbol(static_cast<int8_t>(p)); }

} /* namespace odx */

#endif /* ORDATRIX_DETAIL_CPP_CORE_HPP */
