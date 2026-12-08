/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_session.h
 * @brief Reliable Zero-Trust session state machine, +1 B resync, SBO commands, and transactions.
 */
#ifndef ODX_SESSION_H
#define ODX_SESSION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ordatrix/odx_callbacks.h"
#include "ordatrix/odx_io.h"
#include "ordatrix/odx_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef ODX_SESSION_IDEMPOTENT_SLOTS
/// @brief Ring cache slot count for idempotent server-side request deduplication.
#ifdef ODX_IDEMP_CACHE_SIZE
#define ODX_SESSION_IDEMPOTENT_SLOTS ODX_IDEMP_CACHE_SIZE
#else
#define ODX_SESSION_IDEMPOTENT_SLOTS 16U
#endif
#endif
#ifndef ODX_IDEMP_CACHE_SIZE
/// @brief Alias for `ODX_SESSION_IDEMPOTENT_SLOTS` preserved for session cache configuration.
#define ODX_IDEMP_CACHE_SIZE ODX_SESSION_IDEMPOTENT_SLOTS
#endif
ODX_STATIC_ASSERT((ODX_IDEMP_CACHE_SIZE >= 1U) && (ODX_IDEMP_CACHE_SIZE <= 64U),
                  "odx_session idempotent cache slot count must be in [1..64]");
/// @brief Payload size in bytes for `ODX_MSG_ACK`.
#define ODX_ACK_PAYLOAD_SIZE 4U
/// @brief Payload size in bytes for `ODX_MSG_NACK`.
#define ODX_NACK_PAYLOAD_SIZE 8U
/// @brief Payload size in bytes for `ODX_MSG_CMD_PREPARE_ACK`.
#define ODX_PREPARE_ACK_PAYLOAD_SZ 12U
/// @brief Payload size in bytes for `ODX_MSG_CMD_COMMIT`.
#define ODX_COMMIT_PAYLOAD_SIZE 8U
#ifndef ODX_SBO_DEFAULT_TTL_MS
/// @brief Default Select-Before-Operate (SBO) prepare lifetime in milliseconds.
#define ODX_SBO_DEFAULT_TTL_MS 2000U
#endif
ODX_STATIC_ASSERT((ODX_SBO_DEFAULT_TTL_MS >= 50U) && (ODX_SBO_DEFAULT_TTL_MS <= 600000U),
                  "ODX_SBO_DEFAULT_TTL_MS must be in [50..600000]");
#ifndef ODX_RX_ASSEMBLY_DEFAULT_MS
/// @brief Default inter-byte frame assembly timeout in milliseconds (`0` config selects this).
#define ODX_RX_ASSEMBLY_DEFAULT_MS 500U
#endif
ODX_STATIC_ASSERT((ODX_RX_ASSEMBLY_DEFAULT_MS >= 10U) && (ODX_RX_ASSEMBLY_DEFAULT_MS <= 600000U),
                  "ODX_RX_ASSEMBLY_DEFAULT_MS must be in [10..600000]");

/** @brief Configuration for initializing a stream session (`odx_session_t`). */
typedef struct {
    const odx_pipe_io_t *io;              /**< Required byte-stream pipe send/clock/CRC contract. */
    void *io_ctx;                         /**< Opaque caller context forwarded to `io`. */
    const odx_app_callbacks_t *callbacks; /**< Required application callback vtable. */
    void *app_ctx;                        /**< Opaque caller context forwarded to callbacks. */
    uint8_t *rx_buf;                      /**< Caller-owned sliding RX assembly buffer. */
    size_t rx_buf_cap;                    /**< Capacity of `rx_buf` in bytes (`>= 2 * max_frame`). */
    uint8_t *tx_buf;                      /**< Caller-owned reliable TX staging buffer. */
    size_t tx_buf_cap;                    /**< Capacity of `tx_buf` in bytes (`>= max_frame`). */
    uint16_t node_id;                     /**< Local node ID (`1..65534`). */
    uint32_t boot_id;                     /**< Non-zero local session/boot epoch identifier. */
    uint16_t expected_node_id;            /**< Expected peer `node_id` (`0` latches first sender). */
    uint32_t sbo_ttl_ms;                  /**< SBO prepare token TTL (`0` defaults to `2000 ms`). */
    uint32_t req_timeout_ms;              /**< Client command/SBO request timeout (ms). */
    uint32_t heartbeat_interval_ms;       /**< Periodic keepalive heartbeat interval (`0` disables). */
    uint32_t heartbeat_timeout_ms;        /**< Heartbeat link-loss timeout (`0` disables). */
    uint16_t max_frame_size;              /**< Pipe MTU ceiling (`0` = default, else `64..4096`). */
    bool allow_dgram_frames;              /**< True in unified mode to forward datagram frames. */
    void (*on_dgram_frame)(void *app_ctx, const uint8_t *raw_frame, uint16_t raw_len,
                           uint32_t now_ms); /**< Unified mode datagram dispatch hook. */
    uint32_t rx_assembly_timeout_ms;         /**< Partial frame stall discard timeout (`0` = 500 ms). */
} odx_session_cfg_t;

/** @brief Runtime frame, resync, SBO, idempotency, and error counters for `odx_session_t`. */
typedef struct {
    uint64_t frames_rx_ok;       /**< Valid session frames decoded and accepted. */
    uint64_t frames_tx_ok;       /**< Frames successfully transmitted onto pipe I/O. */
    uint64_t frames_bad_header;  /**< Frames discarded due to header/length/type errors. */
    uint64_t frames_bad_crc;     /**< Frames rejected on `hdr_crc8` or trailing CRC mismatch. */
    uint64_t frames_bad_node;    /**< Frames rejected due to mismatched or invalid `node_id`. */
    uint64_t resync_bytes;       /**< Malformed leading bytes skipped by `+1 B` resync scanner. */
    uint64_t tx_busy;            /**< Deferred flush attempts triggered by pipe `TX_BUSY`. */
    uint64_t tx_io_errors;       /**< Hard I/O write failures observed on pipe flush. */
    uint64_t idempotent_hits;    /**< Retried requests satisfied from idempotency cache. */
    uint64_t sbo_armed_count;    /**< Server SBO prepare authorizations armed. */
    uint64_t sbo_committed;      /**< SBO transactions successfully committed. */
    uint64_t sbo_rejected;       /**< SBO commits rejected (`BAD_TOKEN`/`CMD_MISMATCH`). */
    uint64_t sbo_expired;        /**< SBO prepares invalidated after TTL expiration. */
    uint64_t heartbeat_timeouts; /**< Keepalive heartbeat expirations detected. */
    uint64_t req_timeouts;       /**< Client transactions aborted on timeout. */
    uint64_t peer_reboots;       /**< Observed peer `boot_id` epoch transitions. */
} odx_session_stats_t;

/** @brief Cached server-side request/response pair keyed by `(req_id, msg_type, cmd_id)`. */
typedef struct {
    bool valid;                                       /**< True when slot holds a cached reply. */
    uint32_t req_id;                                  /**< Original client request ID. */
    uint8_t req_msg_type;                             /**< Original request `msg_type`. */
    uint16_t cmd_id;                                  /**< Request command or schema ID. */
    uint8_t resp_msg_type;                            /**< Cached response message type (`ACK`/`NACK`/`PREPARE_ACK`). */
    uint8_t resp_len;                                 /**< Cached response payload byte length. */
    uint8_t resp_payload[ODX_PREPARE_ACK_PAYLOAD_SZ]; /**< Stored serialized response payload bytes. */
} odx_session_idemp_entry_t;

/** @brief Tracked outbound session request awaiting response or timeout. */
typedef struct {
    bool active;      /**< True while low-level single request awaits reply. */
    uint32_t req_id;  /**< Outbound request identifier. */
    uint8_t msg_type; /**< Outbound request message type. */
    uint16_t cmd_id;  /**< Outbound command/schema identifier. */
    uint32_t sent_ms; /**< Transmission timestamp (ms). */
} odx_session_pending_req_t;

/** @brief Active inbound BLOB reassembly and running CRC-32C tracker. */
typedef struct {
    bool active;           /**< True while receiving an inbound multi-chunk BLOB. */
    bool deferred_crc;     /**< True when `ODX_FLAG_DEFERRED_CRC` skips per-chunk CRC checks. */
    uint16_t blob_type;    /**< Active BLOB stream/sink identifier. */
    uint32_t total_size;   /**< Declared total byte length from `BLOB_START`. */
    uint32_t expected_crc; /**< Expected full-stream `CRC-32C`. */
    uint32_t received;     /**< Next expected byte offset / accumulated byte count. */
    uint32_t running_crc;  /**< Incremental running `CRC-32C` digest. */
} odx_blob_rx_state_t;

/** @brief Completion outcome delivered to client-side command/SBO transaction callbacks. */
typedef struct {
    odx_status_t status;           /**< Final transaction status (`ODX_OK` or negative error). */
    odx_nack_reason_t nack_reason; /**< Peer NACK reason code if rejected. */
    uint16_t cmd_id;               /**< Executed command/parameter ID. */
    uint32_t req_id;               /**< Correlated final wire `req_id`. */
    bool idempotent_hit;           /**< True if answered from peer idempotency cache. */
} odx_cmd_result_t;

/** @brief Completion callback invoked when a client-side `exec` / `exec_sbo` transaction ends. */
typedef void (*odx_cmd_done_fn_t)(void *user_ctx, const odx_cmd_result_t *result);

/** @brief Client-side `exec` / SBO transaction state machine phases. */
typedef enum {
    ODX_TXN_IDLE = 0,             /**< No client transaction in flight. */
    ODX_TXN_WAIT_EXEC_ACK = 1,    /**< Waiting for direct `CMD_EXEC` reply. */
    ODX_TXN_WAIT_PREPARE_ACK = 2, /**< Waiting for `CMD_PREPARE_ACK` token in SBO flow. */
    ODX_TXN_PENDING_COMMIT = 3,   /**< Preparing to queue `CMD_COMMIT` once TX room opens. */
    ODX_TXN_WAIT_COMMIT_ACK = 4   /**< Waiting for final `CMD_COMMIT` completion reply. */
} odx_session_txn_state_t;

/** @brief In-flight client command or two-phase SBO transaction state. */
typedef struct {
    uint8_t state;             /**< Current `odx_session_txn_state_t` phase. */
    uint16_t cmd_id;           /**< Target command ID. */
    uint32_t initial_req_id;   /**< Initial request sequence ID (`CMD_EXEC` or `CMD_PREPARE`). */
    uint32_t active_req_id;    /**< Currently awaited wire `req_id`. */
    uint32_t started_ms;       /**< Transaction start timestamp (ms). */
    uint32_t timeout_ms;       /**< Transaction deadline budget (ms). */
    uint64_t pending_token;    /**< Received SBO prepare token awaiting commit TX. */
    odx_cmd_done_fn_t on_done; /**< Completion handler invoked on ACK/NACK/timeout. */
    void *user_ctx;            /**< Opaque caller context forwarded to `on_done`. */
} odx_session_client_txn_t;

/** @brief Zero-allocation Ordatrix session instance managing TX/RX sliding windows, SBO, and BLOB
 * state. */
typedef struct {
    odx_session_cfg_t cfg;          /**< Caller configuration and backing buffers. */
    uint16_t effective_max_frame;   /**< Resolved wire MTU ceiling (bytes). */
    uint16_t effective_max_payload; /**< Resolved maximum payload bytes per session frame. */
    odx_crc_profile_t crc_profile;  /**< Active CRC profile. */
    bool strict_hd6;                /**< True when HD=6 length bounds apply. */
    bool crc_negotiated;            /**< True once peer CRC downgrade/upgrade completed. */
    uint8_t crc_size;               /**< Active trailing CRC byte width (`1`, `2`, or `4`). */
    uint8_t crc_neg_profile;        /**< Staged CRC profile awaiting commit after reply TX. */
    bool crc_neg_strict;            /**< Staged HD=6 setting awaiting commit. */
    bool crc_neg_staged;            /**< True when a CRC profile change is pending commit. */
    bool peer_epoch_locked;         /**< True once valid peer `boot_id` session is active. */
    odx_session_stats_t stats;      /**< Cumulative TX/RX/SBO/BLOB session counters. */

    size_t rx_off;                   /**< Linear RX ring read cursor offset. */
    size_t rx_count;                 /**< Unparsed RX bytes currently buffered. */
    bool rx_parsing;                 /**< Re-entrancy guard during `odx_session_feed`. */
    uint32_t rx_assembly_timeout_ms; /**< Partial-frame stall discard timeout (ms). */
    uint32_t rx_last_byte_ms;        /**< Timestamp of most recent appended RX byte (ms). */

    size_t tx_off;                /**< Linear TX ring read offset awaiting `send_bytes`. */
    size_t tx_count;              /**< Pending TX bytes awaiting transport drain. */
    bool tx_flushing;             /**< Re-entrancy guard during TX flush. */
    bool tx_building;             /**< Guards concurrent frame staging inside callbacks. */
    bool tx_flush_stalled;        /**< True if transport reported `TX_BUSY` on flush. */
    uint32_t tx_flush_stalled_ms; /**< Timestamp when TX flush backpressure started (ms). */

    bool has_peer;              /**< True once peer `node_id`/`boot_id` is latched. */
    uint16_t peer_node_id;      /**< Latched remote `node_id`. */
    uint32_t peer_boot_id;      /**< Latched remote `boot_id`. */
    uint16_t dst_node_id;       /**< Configured outbound destination `node_id` (`0` = unaddressed). */
    uint16_t reply_dst_node_id; /**< Destination node ID echoed on replies to addressed requests. */

    uint32_t next_req_id;   /**< Next monotonically increasing outbound `req_id`. */
    bool has_clock;         /**< True after first monotonic clock sample was captured. */
    uint32_t last_poll_ms;  /**< Last monotonic `odx_session_poll` timestamp (ms). */
    uint32_t last_rx_ms;    /**< Last valid session frame reception timestamp (ms). */
    uint32_t hb_last_tx_ms; /**< Last outbound heartbeat transmission timestamp (ms). */
    bool hb_waiting_ack;    /**< True while waiting for peer heartbeat acknowledgment. */

    bool sbo_armed;            /**< True when server-side SBO prepare state is active. */
    uint16_t sbo_cmd_id;       /**< Armed SBO target command ID. */
    uint64_t sbo_token;        /**< Random 64-bit token guarding active SBO commit. */
    uint32_t sbo_armed_ms;     /**< Server clock timestamp when SBO was armed (ms). */
    uint32_t sbo_ttl_ms;       /**< Configured SBO prepare lifetime (ms). */
    uint64_t token_prng_state; /**< Internal PRNG state seeding SBO tokens. */

    odx_session_idemp_entry_t idemp_cache[ODX_IDEMP_CACHE_SIZE]; /**< Ring cache deduplicating retried requests. */
    size_t idemp_next;                                           /**< Next write slot in `idemp_cache`. */

    odx_session_pending_req_t pending_req; /**< Active low-level request tracking state. */
    odx_session_client_txn_t client_txn;   /**< Active high-level client command/SBO txn. */
    odx_blob_rx_state_t blob_rx;           /**< Active inbound BLOB reassembly state. */
} odx_session_t;

/** @brief Compile-time ABI stamp guarding `odx_session_t` layout across translation units. */
#define ODX_SESSION_ABI_STAMP_                                                                                         \
    ((ODX_CAST_(uint64_t, sizeof(odx_session_t)) * 0x9E3779B185EBCA87ULL) ^                                            \
     (ODX_CAST_(uint64_t, sizeof(odx_session_cfg_t)) << 16U) ^ ODX_CAST_(uint64_t, ODX_IDEMP_CACHE_SIZE))

/** @brief Initialize `sess` with caller-supplied TX/RX buffers, `boot_id != 0`, and timeouts. */
odx_status_t odx_session_init(odx_session_t *sess, const odx_session_cfg_t *cfg);
/** @brief ABI-verified session initializer checking caller @p abi_stamp against library layout before `memset`. */
odx_status_t odx_session_init_abi(odx_session_t *sess, const odx_session_cfg_t *cfg, uint64_t abi_stamp);
#if !defined(ODX_NO_ABI_REDIRECT_) && !defined(ODX_DOXYGEN)
#define odx_session_init(sess, cfg) odx_session_init_abi((sess), (cfg), ODX_SESSION_ABI_STAMP_)
#endif
/** @brief Reconfigure `sess` effective MTU ceiling and active CRC profile after negotiation. */
odx_status_t odx_session_configure_mtu(odx_session_t *sess, uint16_t max_frame_size, odx_crc_profile_t profile,
                                       bool strict_hd6);
/** @brief Set outbound `dst_node_id` (`0` disables `ODX_FLAG_ADDRESSED`, `0xFFFF` broadcasts). */
void odx_session_set_dst_node_id(odx_session_t *sess, uint16_t dst_node_id);
/** @brief Return current configured outbound `dst_node_id` (`0` = unaddressed). */
uint16_t odx_session_get_dst_node_id(const odx_session_t *sess);
/** @brief Push arbitrary received byte chunks into `sess` for +1 B sliding-window frame parsing. */
odx_status_t odx_session_feed(odx_session_t *sess, const uint8_t *data, size_t len);
/** @brief Flush queued TX bytes and advance SBO TTL, heartbeat, and transaction timers at `now_ms`.
 */
odx_status_t odx_session_poll(odx_session_t *sess, uint32_t now_ms);
/** @brief Return read-only pointer to `sess` runtime statistics. */
const odx_session_stats_t *odx_session_stats(const odx_session_t *sess);

/** @brief Encode and queue an arbitrary session frame onto `sess` TX buffer. */
odx_status_t odx_session_send_frame(odx_session_t *sess, uint8_t msg_type, uint16_t flags, uint32_t req_id,
                                    uint32_t tick_ms, uint16_t schema_or_cmd, const uint8_t *payload,
                                    uint16_t payload_len);

/** @brief Queue a pre-encoded wire frame onto `sess` (used for unified channel multiplexing). */
odx_status_t odx_session_send_raw_frame(odx_session_t *sess, const uint8_t *frame, uint16_t frame_len);

/** @brief Send an `ODX_MSG_HEARTBEAT` frame on `sess`. */
odx_status_t odx_session_send_heartbeat(odx_session_t *sess, uint32_t *out_req_id);
/** @brief Send an `ODX_MSG_SCHEMA_REQ` frame querying `schema_id`. */
odx_status_t odx_session_send_schema_req(odx_session_t *sess, uint16_t schema_id, uint32_t *out_req_id);
/** @brief Send a validated CBOR command execution frame (`ODX_MSG_CMD_EXEC`). */
odx_status_t odx_session_send_cmd_exec(odx_session_t *sess, uint16_t cmd_id, const uint8_t *cbor_payload, uint16_t len,
                                       uint32_t *out_req_id);
/** @brief Send an SBO arming request (`ODX_MSG_CMD_PREPARE`) with optional CBOR payload. */
odx_status_t odx_session_send_cmd_prepare(odx_session_t *sess, uint16_t cmd_id, const uint8_t *cbor_payload,
                                          uint16_t len, uint32_t *out_req_id);
/** @brief Send an SBO commit request (`ODX_MSG_CMD_COMMIT`) with `prepare_token`. */
odx_status_t odx_session_send_cmd_commit(odx_session_t *sess, uint16_t cmd_id, uint64_t prepare_token,
                                         uint32_t *out_req_id);
/** @brief Send an SBO cancel frame (`ODX_MSG_CMD_CANCEL`) and cancel any matching local
 * transaction. */
odx_status_t odx_session_send_cmd_cancel(odx_session_t *sess, uint16_t cmd_id, uint32_t *out_req_id);

/** @brief Return true when a client command or SBO transaction is active on `sess`. */
bool odx_session_txn_busy(const odx_session_t *sess);
/** @brief Silently clear the active client-side transaction without invoking its completion
 * callback. */
void odx_session_cancel_txn(odx_session_t *sess);
/** @brief Abort the active client-side transaction and notify `on_done` with `status`. */
void odx_session_abort_txn(odx_session_t *sess, odx_status_t status);

/** @brief In-place CBOR encoder callback writing directly into reserved TX frame payload storage.
 */
typedef odx_status_t (*odx_cbor_fill_fn_t)(void *fill_ctx, uint8_t *out, uint16_t cap, uint16_t *out_len);

/** @brief Start an asynchronous single-phase command transaction (`ODX_MSG_CMD_EXEC`). */
odx_status_t odx_session_exec(odx_session_t *sess, uint16_t cmd_id, const uint8_t *cbor_payload, uint16_t len,
                              uint32_t timeout_ms, odx_cmd_done_fn_t on_done, void *user_ctx, uint32_t *out_req_id);

/** @brief Start an asynchronous two-phase SBO transaction (`Prepare -> Commit`). */
odx_status_t odx_session_exec_sbo(odx_session_t *sess, uint16_t cmd_id, const uint8_t *cbor_payload, uint16_t len,
                                  uint32_t timeout_ms, odx_cmd_done_fn_t on_done, void *user_ctx, uint32_t *out_req_id);

/** @brief Start a command or SBO transaction by encoding CBOR directly into reserved TX buffer
 * space. */
odx_status_t odx_session_exec_fill(odx_session_t *sess, bool sbo, uint16_t cmd_id, odx_cbor_fill_fn_t fill,
                                   void *fill_ctx, uint32_t timeout_ms, odx_cmd_done_fn_t on_done, void *user_ctx,
                                   uint32_t *out_req_id);

#ifdef __cplusplus
}
#endif

#endif /* ODX_SESSION_H */
