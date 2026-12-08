/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_types.h
 * @brief Fundamental wire constants, status codes, message types, header flags, and NACK reasons.
 */
#ifndef ODX_TYPES_H
#define ODX_TYPES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(ODX_INCLUDE_USER_DEFINE_FILE) && !defined(__cppcheck__)
#if defined(ODX_USER_FILE)
#include ODX_USER_FILE
#elif defined(__has_include)
#if __has_include(<odx_user.h>)
#include <odx_user.h>
#else
#include "odx_user.h"
#endif
#else
#include "odx_user.h"
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

#if defined(__cplusplus) || (defined(_MSC_VER) && (!defined(__STDC_VERSION__) || (__STDC_VERSION__ < 201112L)))
/// @brief Portable compile-time assertion macro for C++ and C11 headers.
#define ODX_STATIC_ASSERT(cond, msg) static_assert((cond), msg)
#else
/// @brief Portable compile-time assertion macro for C++ and C11 headers.
#define ODX_STATIC_ASSERT(cond, msg) _Static_assert((cond), msg)
#endif

#ifdef __cplusplus
/// @brief Internal cast helper avoiding `-Wold-style-cast` in C++20 builds.
#define ODX_CAST_(T, v) static_cast<T>(v)
#else
/// @brief Internal cast helper for ISO C11 builds.
#define ODX_CAST_(T, v) ((T)(v))
#endif

/// @brief 16-bit Little-Endian wire magic `"OX"` (`0x584F`).
#define ODX_FRAME_MAGIC 0x584FU
/// @brief Fixed wire header size in bytes.
#define ODX_HDR_SIZE 24U
/// @brief Default trailing CRC size in bytes (`CRC-32C` / `CRC-32-K6`; wire trailer is `1`/`2`/`4`
/// B per profile).
#define ODX_CRC_SIZE 4U
/// @brief Default wire framing overhead with 4-byte CRC (`ODX_HDR_SIZE + ODX_CRC_SIZE`;
/// `25`/`26`/`28` B per profile).
#define ODX_ENVELOPE_OVERHEAD (ODX_HDR_SIZE + ODX_CRC_SIZE)
/// @brief Minimum configurable adaptive frame size in bytes.
#define ODX_MIN_FRAME_SIZE 64U
/// @brief Hard upper bound for adaptive wire frame size in bytes (4 KiB).
#define ODX_MAX_FRAME_SIZE 4096U
/// @brief Maximum payload size in bytes at `ODX_MAX_FRAME_SIZE` with 4-byte CRC (`4069 B` for
/// 2-byte `CRC16_K4`, `4071 B` for 1-byte `CRC8_FAST`).
#define ODX_MAX_PAYLOAD (ODX_MAX_FRAME_SIZE - ODX_ENVELOPE_OVERHEAD)
/// @brief Maximum wire payload size in bytes with minimum 1-byte `ODX_CRC8_FAST` trailer (`4071
/// B`).
#define ODX_MAX_PAYLOAD_1B_CRC (ODX_MAX_FRAME_SIZE - ODX_HDR_SIZE - 1U)
/// @brief Hard upper bound for BLOB/buffer transfers (`~256 MiB`, Castagnoli `HD=4` safe ceiling).
#define ODX_MAX_BLOB_SIZE 268435451U

#ifndef ODX_DEFAULT_FRAME_SIZE
/// @brief Neutral transport-agnostic default maximum frame size in bytes when `max_frame_size == 0`.
#define ODX_DEFAULT_FRAME_SIZE 512U
#endif
ODX_STATIC_ASSERT((ODX_DEFAULT_FRAME_SIZE >= ODX_MIN_FRAME_SIZE) && (ODX_DEFAULT_FRAME_SIZE <= ODX_MAX_FRAME_SIZE),
                  "ODX_DEFAULT_FRAME_SIZE must be in [64..4096]");
/// @brief Default maximum payload size in bytes at `ODX_DEFAULT_FRAME_SIZE` with 4-byte CRC.
#define ODX_DEFAULT_MAX_PAYLOAD (ODX_DEFAULT_FRAME_SIZE - ODX_ENVELOPE_OVERHEAD)

/// @brief Sentinel timeout returned by `odx_link_next_wait` when idle with no active timers.
#define ODX_WAIT_FOREVER 0xFFFFFFFFU

/// @brief Recommended minimum session RX ring capacity for default frames (`2 *
/// ODX_DEFAULT_FRAME_SIZE`).
#define ODX_SESSION_MIN_RX_BUF (2U * ODX_DEFAULT_FRAME_SIZE)
/// @brief Recommended minimum session TX ring capacity for default frames.
#define ODX_SESSION_MIN_TX_BUF ODX_DEFAULT_FRAME_SIZE

/// @brief Wildcard `expected_node_id` latching onto the first valid peer `node_id`.
#define ODX_NODE_ID_ANY 0x0000U
/// @brief Broadcast destination node ID (`0xFFFF`) accepted by every node when addressed.
#define ODX_NODE_ID_BROADCAST 0xFFFFU
/// @brief Size in bytes of the trailing Little-Endian `dst_node_id` field when `ODX_FLAG_ADDRESSED`
/// is set.
#define ODX_ADDR_SIZE 2U

/** @brief Ordatrix protocol and library status codes. */
typedef enum {
    ODX_OK = 0,
    ODX_ERR_INVALID_ARG = -1,
    ODX_ERR_BUFFER_TOO_SMALL = -2,
    ODX_ERR_MTU_EXCEEDED = -3,
    ODX_ERR_BAD_MAGIC = -4,
    ODX_ERR_BAD_VERSION = -5,
    ODX_ERR_BAD_MSG_TYPE = -6,
    ODX_ERR_BAD_LENGTH = -7,
    ODX_ERR_BAD_CRC = -8,
    ODX_ERR_BAD_NODE_ID = -9,
    ODX_ERR_BAD_BOOT_ID = -10,
    ODX_ERR_NOT_FINITE = -11,
    ODX_ERR_STALE = -12,
    ODX_ERR_IO = -13,
    ODX_ERR_TX_BUSY = -14,
    ODX_ERR_BUSY = ODX_ERR_TX_BUSY,
    ODX_ERR_TIMEOUT = -15,
    ODX_ERR_SBO_NOT_ARMED = -16,
    ODX_ERR_SBO_BAD_TOKEN = -17,
    ODX_ERR_SBO_CMD_MISMATCH = -18,
    ODX_ERR_SBO_EXPIRED = -19,
    ODX_ERR_CBOR_SYNTAX = -20,
    ODX_ERR_CBOR_TYPE = -21,
    ODX_ERR_CBOR_DEPTH = -22,
    ODX_ERR_SCHEMA_UNKNOWN = -23,
    ODX_ERR_SCHEMA_INVALID = -24,
    ODX_ERR_BLOB_STATE = -25,
    ODX_ERR_BLOB_OFFSET = -26,
    ODX_ERR_BLOB_CRC = -27,
    ODX_ERR_REJECTED = -28,
    ODX_ERR_NOT_SUPPORTED = -29,
    ODX_ERR_INCOMPLETE = -30,
    ODX_ERR_CBOR_MISSING = -31,
    ODX_ERR_OUT_OF_RANGE = -32,
    ODX_ERR_READ_ONLY = -33,
    ODX_ERR_TOO_LARGE = -34
} odx_status_t;

/** @brief Return a concise human-readable ASCII name for status code `st`. */
const char *odx_status_str(odx_status_t st);

/** @brief Wire message type identifier stored in `odx_hdr_t.msg_type`. */
typedef uint8_t odx_msg_type_t;

/* Datagram stream message types */
/// @brief Batched fixed-stride telemetry records over datagram or unified pipe.
#define ODX_MSG_TELEMETRY_BATCH ODX_CAST_(odx_msg_type_t, 0x01U)
/// @brief Fragmented large telemetry record over datagram or unified pipe.
#define ODX_MSG_TELEMETRY_FRAG ODX_CAST_(odx_msg_type_t, 0x02U)

/* Session control, schema, command and binary object message types */
/// @brief Session liveness and boot-epoch probe frame.
#define ODX_MSG_HEARTBEAT ODX_CAST_(odx_msg_type_t, 0x10U)
/// @brief Positive response frame confirming request completion.
#define ODX_MSG_ACK ODX_CAST_(odx_msg_type_t, 0x11U)
/// @brief Negative response frame carrying `odx_nack_reason_t` and signed status code.
#define ODX_MSG_NACK ODX_CAST_(odx_msg_type_t, 0x12U)

/// @brief Schema manifest query frame requesting descriptor for `schema_or_cmd`.
#define ODX_MSG_SCHEMA_REQ ODX_CAST_(odx_msg_type_t, 0x20U)
/// @brief Schema manifest response carrying CBOR metadata payload.
#define ODX_MSG_SCHEMA_RESP ODX_CAST_(odx_msg_type_t, 0x21U)

/// @brief Direct command execution request.
#define ODX_MSG_CMD_EXEC ODX_CAST_(odx_msg_type_t, 0x30U)
/// @brief Select-Before-Operate (SBO) arming request.
#define ODX_MSG_CMD_PREPARE ODX_CAST_(odx_msg_type_t, 0x31U)
/// @brief SBO prepare acknowledgment carrying 12-byte `[prepare_token_le64, sbo_ttl_ms_le32]`.
#define ODX_MSG_CMD_PREPARE_ACK ODX_CAST_(odx_msg_type_t, 0x32U)
/// @brief SBO commit request carrying 64-bit `prepare_token`.
#define ODX_MSG_CMD_COMMIT ODX_CAST_(odx_msg_type_t, 0x33U)
/// @brief SBO cancellation request disarming staged state.
#define ODX_MSG_CMD_CANCEL ODX_CAST_(odx_msg_type_t, 0x34U)

/// @brief Start chunked binary object upload.
#define ODX_MSG_BLOB_START ODX_CAST_(odx_msg_type_t, 0x40U)
/// @brief Transfer one chunk of a binary object.
#define ODX_MSG_BLOB_CHUNK ODX_CAST_(odx_msg_type_t, 0x41U)
/// @brief Finalize a completed binary object transfer and verify CRC-32C.
#define ODX_MSG_BLOB_FINISH ODX_CAST_(odx_msg_type_t, 0x42U)
/// @brief Abort an in-progress binary object transfer.
#define ODX_MSG_BLOB_ABORT ODX_CAST_(odx_msg_type_t, 0x43U)
/// @brief Single-frame reliable buffer delivery (fast-path when `len <= max_chunk`).
#define ODX_MSG_BUF_SINGLE ODX_CAST_(odx_msg_type_t, 0x44U)

/* Wire header flags (12-bit wire field embedded in `odx_hdr_t.flags`) */
/// @brief Empty frame flag mask.
#define ODX_FLAG_NONE 0x0000U
/// @brief Marks a fragmented datagram telemetry frame.
#define ODX_FLAG_FRAGMENTED 0x0001U
/// @brief Marks a response frame paired by `seq_or_req_id`.
#define ODX_FLAG_IS_RESPONSE 0x0002U
/// @brief Indicates the response came from the session idempotency cache.
#define ODX_FLAG_IDEMPOTENT_HIT 0x0004U
/// @brief Marks a response frame acknowledging an incoming heartbeat.
#define ODX_FLAG_HEARTBEAT_ACK 0x0008U
/// @brief Defers BLOB expected CRC verification until `BLOB_FINISH` for one-pass streaming readers.
#define ODX_FLAG_DEFERRED_CRC 0x0010U
/// @brief Wire header flag indicating a trailing 2-byte Little-Endian `dst_node_id`.
#define ODX_FLAG_ADDRESSED 0x0020U
/// @brief Reserved v1 wire flag for microsecond timestamp semantics (rejected fail-closed).
#define ODX_FLAG_TICK_US 0x0040U
/// @brief Reserved v1 wire flag for trailing authentication MAC tag (rejected fail-closed).
#define ODX_FLAG_AUTH 0x0080U
/// @brief Bit shift for the 2-bit CRC profile selector inside `odx_hdr_t.flags`.
#define ODX_FLAG_CRC_SHIFT 8U
/// @brief Bit mask selecting the 2-bit CRC profile inside `odx_hdr_t.flags`.
#define ODX_FLAG_CRC_MASK 0x0300U
/// @brief Enforces strict HD=6 chunk ceiling (659 B for CRC-32C, 4096 B for CRC-32-K6).
#define ODX_FLAG_STRICT_HD6 0x0400U
/// @brief Convenience alias for `ODX_FLAG_STRICT_HD6`.
#define ODX_STRICT_HD6 ODX_FLAG_STRICT_HD6
/// @brief Valid 12-bit wire mask for `odx_hdr_t.flags`.
#define ODX_FLAG_WIRE_MASK 0x0FFFU
/// @brief Reserved `v1.0` bits inside the 12-bit wire flags (rejected fail-closed).
#define ODX_FLAG_RESERVED_V1_MASK ODX_CAST_(uint16_t, ODX_FLAG_TICK_US | ODX_FLAG_AUTH | 0x0800U)

/** @brief Wire CRC integrity profile encoded in header bits `8..9`. */
typedef enum {
    ODX_CRC32C = 0,    /**< Castagnoli `0x1EDC6F41` (4 B), `HD=6 <= 659 B`, `HD=4 <= 256 MiB`. */
    ODX_CRC8_FAST = 1, /**< Koopman `0xA6 / 0x14D` (1 B), `HD=2 <= 4096 B`, `HD=3 <= 31 B`. */
    ODX_CRC16_K4 = 2,  /**< Koopman `0xD175 / 0x1A2EB` (2 B), `HD=4 <= 4095 B`. */
    ODX_CRC32_K6 = 3   /**< Koopman `0x992C1A4C / 0x132583499` (4 B), `HD=6 <= 4096 B`. */
} odx_crc_profile_t;

/** @brief Extract `odx_crc_profile_t` from 16-bit header `flags`. */
static inline odx_crc_profile_t odx_flags_get_crc_profile(uint16_t flags) {
    return ODX_CAST_(odx_crc_profile_t, (flags & ODX_FLAG_CRC_MASK) >> ODX_FLAG_CRC_SHIFT);
}

/** @brief Return `flags` with CRC profile bits updated to `profile`. */
static inline uint16_t odx_flags_with_crc_profile(uint16_t flags, odx_crc_profile_t profile) {
    return ODX_CAST_(uint16_t, (flags & ODX_CAST_(uint16_t, (~ODX_CAST_(uint32_t, ODX_FLAG_CRC_MASK)) & 0xFFFFU)) |
                                   ((ODX_CAST_(uint16_t, profile) & 0x03U) << ODX_FLAG_CRC_SHIFT));
}

/** @brief Wire NACK diagnostic reason code stored in `ODX_MSG_NACK` payload bytes 0..1. */
typedef uint16_t odx_nack_reason_t;

#define ODX_NACK_NONE ODX_CAST_(odx_nack_reason_t, 0U)            /**< No error / unspecified NACK reason. */
#define ODX_NACK_BAD_VERSION ODX_CAST_(odx_nack_reason_t, 1U)     /**< Unsupported wire `proto_ver`. */
#define ODX_NACK_BAD_MSG_TYPE ODX_CAST_(odx_nack_reason_t, 2U)    /**< Unknown or disallowed `msg_type`. */
#define ODX_NACK_BAD_NODE_ID ODX_CAST_(odx_nack_reason_t, 3U)     /**< Unexpected source or invalid node ID. */
#define ODX_NACK_BAD_LENGTH ODX_CAST_(odx_nack_reason_t, 4U)      /**< Payload length mismatch for message type. */
#define ODX_NACK_BAD_CRC ODX_CAST_(odx_nack_reason_t, 5U)         /**< Frame or header CRC mismatch. */
#define ODX_NACK_INVALID_PAYLOAD ODX_CAST_(odx_nack_reason_t, 6U) /**< Malformed CBOR or invalid payload field. */
#define ODX_NACK_NOT_FINITE ODX_CAST_(odx_nack_reason_t, 7U)      /**< Non-finite NaN/Inf floating-point scalar. */
#define ODX_NACK_SBO_NOT_ARMED ODX_CAST_(odx_nack_reason_t, 8U)   /**< `CMD_COMMIT` received without armed SBO state. */
#define ODX_NACK_SBO_BAD_TOKEN ODX_CAST_(odx_nack_reason_t, 9U)   /**< SBO token mismatch on `CMD_COMMIT`. */
#define ODX_NACK_SBO_CMD_MISMATCH ODX_CAST_(odx_nack_reason_t, 10U) /**< SBO `cmd_id` mismatch on `CMD_COMMIT`. */
#define ODX_NACK_SBO_EXPIRED ODX_CAST_(odx_nack_reason_t, 11U)      /**< SBO prepare token TTL expired before commit. */
#define ODX_NACK_SCHEMA_UNKNOWN ODX_CAST_(odx_nack_reason_t, 12U)   /**< Requested `schema_id` or ID not registered. */
#define ODX_NACK_BLOB_STATE ODX_CAST_(odx_nack_reason_t, 13U)       /**< Invalid BLOB state transition. */
#define ODX_NACK_BLOB_OFFSET ODX_CAST_(odx_nack_reason_t, 14U)      /**< Non-contiguous BLOB chunk offset. */
#define ODX_NACK_BLOB_CRC ODX_CAST_(odx_nack_reason_t, 15U)         /**< End-to-end BLOB CRC-32C verification failed. */
#define ODX_NACK_REJECTED ODX_CAST_(odx_nack_reason_t, 16U)         /**< Application handler rejected operation. */
#define ODX_NACK_OUT_OF_RANGE ODX_CAST_(odx_nack_reason_t, 17U)     /**< Parameter write violated registered limits. */
#define ODX_NACK_READ_ONLY ODX_CAST_(odx_nack_reason_t, 18U)        /**< Attempted write/exec on read-only entry. */
#define ODX_NACK_TOO_LARGE ODX_CAST_(odx_nack_reason_t, 19U)        /**< Object exceeds configured capacity or limit. */
#define ODX_NACK_BUSY ODX_CAST_(odx_nack_reason_t, 20U)             /**< Peer resource busy; retry later. */

/** @brief Return true if `msg_type` belongs to datagram telemetry framing. */
static inline bool odx_msg_type_is_dgram(uint8_t msg_type) {
    return (msg_type == ODX_MSG_TELEMETRY_BATCH) || (msg_type == ODX_MSG_TELEMETRY_FRAG);
}

/** @brief Return true if `msg_type` belongs to session control/schema framing. */
static inline bool odx_msg_type_is_session_ctrl(uint8_t msg_type) {
    return (msg_type == ODX_MSG_HEARTBEAT) || (msg_type == ODX_MSG_ACK) || (msg_type == ODX_MSG_NACK) ||
           (msg_type == ODX_MSG_SCHEMA_REQ) || (msg_type == ODX_MSG_SCHEMA_RESP);
}

/** @brief Return true if `msg_type` belongs to command/SBO framing. */
static inline bool odx_msg_type_is_session_cmd(uint8_t msg_type) {
    return (msg_type == ODX_MSG_CMD_EXEC) || (msg_type == ODX_MSG_CMD_PREPARE) ||
           (msg_type == ODX_MSG_CMD_PREPARE_ACK) || (msg_type == ODX_MSG_CMD_COMMIT) ||
           (msg_type == ODX_MSG_CMD_CANCEL);
}

/** @brief Return true if `msg_type` belongs to bulk/BLOB framing. */
static inline bool odx_msg_type_is_session_blob(uint8_t msg_type) {
    return (msg_type == ODX_MSG_BLOB_START) || (msg_type == ODX_MSG_BLOB_CHUNK) || (msg_type == ODX_MSG_BLOB_FINISH) ||
           (msg_type == ODX_MSG_BLOB_ABORT) || (msg_type == ODX_MSG_BUF_SINGLE);
}

/** @brief Return true if `msg_type` belongs to reliable session framing. */
static inline bool odx_msg_type_is_session(uint8_t msg_type) {
    return odx_msg_type_is_session_ctrl(msg_type) || odx_msg_type_is_session_cmd(msg_type) ||
           odx_msg_type_is_session_blob(msg_type);
}

/** @brief Return true if `msg_type` is a valid Ordatrix frame type. */
static inline bool odx_msg_type_is_valid(uint8_t msg_type) {
    return odx_msg_type_is_dgram(msg_type) || odx_msg_type_is_session(msg_type);
}

#ifdef __cplusplus
}
#endif

#endif /* ODX_TYPES_H */
