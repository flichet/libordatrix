/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_link_types.h
 * @brief Link catalog, callback, configuration, and instance type definitions for `odx_link.h`.
 */
#ifndef ODX_LINK_TYPES_H
#define ODX_LINK_TYPES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ordatrix/odx_callbacks.h"
#include "ordatrix/odx_dgram.h"
#include "ordatrix/odx_enum.h"
#include "ordatrix/odx_io.h"
#include "ordatrix/odx_schema.h"
#include "ordatrix/odx_session.h"
#include "ordatrix/odx_types.h"
#include "ordatrix/odx_units.h"
#include "ordatrix/odx_xfer.h"

#ifdef __cplusplus
extern "C" {
#endif

/// @brief Minimum user-assigned catalog entry ID.
#define ODX_LINK_MIN_USER_ID 1U
/// @brief Maximum user-assigned catalog entry ID (`0x7FFF`).
#define ODX_LINK_MAX_USER_ID 0x7FFFU
/// @brief Bitmask distinguishing paginated remote catalog browse commands (`0x8000 | cursor`).
#define ODX_LINK_SYS_BROWSE_MASK 0x8000U
/// @brief Maximum valid paginated remote catalog browse cursor (`0x7DFF`, before `0xFE00`).
#define ODX_LINK_MAX_BROWSE_CURSOR 0x7DFFU
/// @brief Base schema ID for on-demand enum metadata dictionaries (`0xFE01..0xFEFF`).
#define ODX_LINK_SYS_ENUM_BASE 0xFE00U
/// @brief Maximum distinct `ODX_ENUM` dictionaries published on a single link (`1..255`).
#define ODX_LINK_MAX_ENUM_TYPES 255U
/// @brief Reserved system command ID for endpoint HELLO capability exchange.
#define ODX_LINK_SYS_HELLO 0xFF00U
/// @brief Reserved system command ID for remote parameter writes.
#define ODX_LINK_SYS_PARAM_WRITE 0xFF01U
/// @brief Built-in telemetry schema ID for link scalar stream frames.
#define ODX_LINK_SCHEMA_STREAM 0xFF10U
/// @brief Built-in telemetry schema ID for link diagnostic log frames.
#define ODX_LINK_SCHEMA_LOG 0xFF11U
/// @brief Fixed wire size in bytes of one scalar stream telemetry record.
#define ODX_LINK_STREAM_REC_SIZE 12U
#ifndef ODX_LINK_LOG_MAX_TEXT
/// @brief Maximum UTF-8 byte length of a single link log message.
#if (ODX_DGRAM_BATCH_MAX_REC_SIZE >= 242U)
#define ODX_LINK_LOG_MAX_TEXT 240U
#else
#define ODX_LINK_LOG_MAX_TEXT (ODX_DGRAM_BATCH_MAX_REC_SIZE - 2U)
#endif
#endif
#ifndef ODX_LINK_NAME_MAX
/// @brief Maximum byte length including NUL of a local link catalog entry name.
#define ODX_LINK_NAME_MAX 32U
#endif
#ifndef ODX_LINK_REMOTE_NAME_MAX
/// @brief Maximum byte length including NUL of a decoded remote catalog entry name on receivers.
#if (ODX_LINK_NAME_MAX > 128U)
#define ODX_LINK_REMOTE_NAME_MAX ODX_LINK_NAME_MAX
#else
#define ODX_LINK_REMOTE_NAME_MAX 128U
#endif
#endif
#ifndef ODX_DEFAULT_DGRAM_TTL_MS
/// @brief Default datagram batch/fragment freshness time-to-live in milliseconds.
#define ODX_DEFAULT_DGRAM_TTL_MS 500U
#endif
#ifndef ODX_DEFAULT_REQ_TIMEOUT_MS
/// @brief Default reliable request/command completion timeout in milliseconds.
#define ODX_DEFAULT_REQ_TIMEOUT_MS 1000U
#endif

ODX_STATIC_ASSERT(ODX_LINK_STREAM_REC_SIZE <= ODX_DGRAM_BATCH_MAX_REC_SIZE, "odx_link_stream_rec_fits_dgram_batch");
ODX_STATIC_ASSERT((ODX_LINK_LOG_MAX_TEXT >= 16U) && (ODX_LINK_LOG_MAX_TEXT <= 240U),
                  "ODX_LINK_LOG_MAX_TEXT must be in [16..240]");
ODX_STATIC_ASSERT((2U + ODX_LINK_LOG_MAX_TEXT) <= ODX_DGRAM_BATCH_MAX_REC_SIZE, "odx_link_log_rec_fits_dgram_batch");
ODX_STATIC_ASSERT((ODX_LINK_NAME_MAX >= 8U) && (ODX_LINK_NAME_MAX <= 256U), "ODX_LINK_NAME_MAX must be in [8..256]");
ODX_STATIC_ASSERT((ODX_LINK_REMOTE_NAME_MAX >= ODX_LINK_NAME_MAX) && (ODX_LINK_REMOTE_NAME_MAX <= 256U),
                  "ODX_LINK_REMOTE_NAME_MAX must be in [ODX_LINK_NAME_MAX..256]");
ODX_STATIC_ASSERT(ODX_DEFAULT_DGRAM_TTL_MS <= 65535U, "ODX_DEFAULT_DGRAM_TTL_MS must fit uint16_t");
ODX_STATIC_ASSERT((ODX_DEFAULT_REQ_TIMEOUT_MS >= 10U) && (ODX_DEFAULT_REQ_TIMEOUT_MS <= 600000U),
                  "ODX_DEFAULT_REQ_TIMEOUT_MS must be in [10..600000]");

/** @brief Scalar wire value tags used by parameters and periodic streams. */
typedef enum {
    ODX_VAL_NONE = 0, /**< Unassigned or untyped value slot. */
    ODX_VAL_BOOL = 1, /**< Boolean scalar (`bool`). */
    ODX_VAL_I32 = 2,  /**< Signed 32-bit integer (`int32_t`). */
    ODX_VAL_U32 = 3,  /**< Unsigned 32-bit integer (`uint32_t`). */
    ODX_VAL_I64 = 4,  /**< Signed 64-bit integer (`int64_t`). */
    ODX_VAL_U64 = 5,  /**< Unsigned 64-bit integer (`uint64_t`). */
    ODX_VAL_F32 = 6,  /**< Finite IEEE-754 float (`float`). */
    ODX_VAL_F64 = 7   /**< Finite IEEE-754 double (`double`). */
} odx_val_type_t;

/** @brief Link catalog entry kind. */
typedef enum {
    ODX_LINK_KIND_PARAM = 1,  /**< Readable/writable scalar configuration parameter. */
    ODX_LINK_KIND_STREAM = 2, /**< Periodic or Send-on-Delta telemetry stream. */
    ODX_LINK_KIND_CMD = 3,    /**< Callable command entry (direct or SBO). */
    ODX_LINK_KIND_BUF = 4,    /**< Static memory buffer exchange endpoint. */
    ODX_LINK_KIND_BLOB = 5    /**< Streaming zero-RAM binary object sink. */
} odx_link_kind_t;

/** @brief Severity level tags carried by `ODX_LINK_SCHEMA_LOG` frames. */
typedef enum {
    ODX_LOG_TRACE = 0, /**< Detailed trace diagnostics. */
    ODX_LOG_DEBUG = 1, /**< Debug diagnostics. */
    ODX_LOG_INFO = 2,  /**< Informational milestone events. */
    ODX_LOG_WARN = 3,  /**< Non-fatal warning conditions. */
    ODX_LOG_ERROR = 4  /**< Recoverable or fatal error events. */
} odx_log_level_t;

/** @brief Untagged scalar payload union wrapped by `odx_link_val_t`. */
typedef union {
    bool b;       /**< `ODX_VAL_BOOL` payload. */
    int32_t i32;  /**< `ODX_VAL_I32` payload. */
    uint32_t u32; /**< `ODX_VAL_U32` payload. */
    int64_t i64;  /**< `ODX_VAL_I64` payload. */
    uint64_t u64; /**< `ODX_VAL_U64` payload. */
    float f32;    /**< `ODX_VAL_F32` payload. */
    double f64;   /**< `ODX_VAL_F64` payload. */
} odx_link_raw_val_t;

/** @brief Tagged scalar value exchanged across link parameters and streams. */
typedef struct {
    uint8_t type;         /**< Active scalar tag (`odx_val_type_t`). */
    odx_link_raw_val_t v; /**< Underlying untagged scalar payload. */
} odx_link_val_t;

/** @brief User callback signature for bound integer-argument link commands. */
typedef odx_status_t (*odx_cmd_fn_t)(void *user_ctx, int64_t arg);

/** @brief Optional atomic scalar load/store hook for C++20 `std::atomic<T>` local bindings. */
typedef bool (*odx_link_atomic_rw_fn_t)(void *ptr, bool is_write, odx_link_val_t *val);

/** @brief Single published parameter, stream, command, buffer, or sink entry in a link catalog. */
typedef struct {
    uint16_t id;             /**< Numeric catalog entry ID. */
    uint8_t kind;            /**< Entry kind (`odx_link_kind_t`). */
    uint8_t val_type;        /**< Scalar value tag (`odx_val_type_t`). */
    uint8_t flags;           /**< Access, SBO, limits, critical, and RX flags (`ODX_LINK_*`). */
    uint8_t bound_size;      /**< Native scalar byte width (`0` = default width, else `1`/`2`/`4`/`8`). */
    uint8_t enum_id;         /**< Assigned `1`-based enum schema ID (`0` = non-enum, `1..255`). */
    uint32_t period_ms;      /**< Active periodic publish interval (`0` = muted/manual). */
    uint32_t init_period_ms; /**< Initial publish interval restored on disconnect/circuit break. */
    union {
        uint32_t min_period_ms; /**< Minimum permitted publish interval enforced on remote updates (`TX`). */
        uint32_t rx_name_hash;  /**< FNV-1a hash of long inbound stream name when `ODX_LINK_RX_BIND` is set. */
    };
    uint32_t last_tx_ms;                 /**< Timestamp (ms) of last periodic stream transmission. */
    uint32_t last_sample_ms;             /**< Timestamp (ms) of latest sampled stream value. */
    bool has_last_tx;                    /**< True once at least one periodic sample was queued. */
    double deadband_delta;               /**< Send-on-Delta suppression threshold (`0` disables). */
    uint32_t heartbeat_ms;               /**< Maximum silence interval before forced Send-on-Delta pulse. */
    uint16_t unit_code;                  /**< Engineering unit code (`ODX_UNIT_*`). */
    int8_t si_prefix;                    /**< Decimal SI prefix exponent (`ODX_SI_*`). */
    odx_link_val_t last_sent_val;        /**< Previously emitted value for Send-on-Delta comparisons. */
    bool has_last_sent_val;              /**< True after initial value emission for deadband diffing. */
    char name[ODX_LINK_NAME_MAX];        /**< Null-terminated entry symbol name. */
    void *bound_ptr;                     /**< Optional caller pointer for zero-copy local binding. */
    odx_link_val_t storage;              /**< Internal storage backing unbound parameters/streams. */
    odx_link_val_t min_val;              /**< Optional inclusive minimum bound (`ODX_LINK_LIMITS`). */
    odx_link_val_t max_val;              /**< Optional inclusive maximum bound (`ODX_LINK_LIMITS`). */
    odx_cmd_fn_t cmd_fn;                 /**< Registered handler for `ODX_LINK_KIND_CMD`. */
    void *cmd_ctx;                       /**< Opaque caller context forwarded to `cmd_fn`. */
    uint8_t *rx_buf;                     /**< Backing RX buffer for `ODX_LINK_KIND_BUF`. */
    size_t rx_cap;                       /**< Byte capacity of `rx_buf`. */
    odx_buf_ready_fn_t on_buf_ready;     /**< Completion callback for `ODX_LINK_KIND_BUF`. */
    odx_blob_chunk_fn_t on_blob_chunk;   /**< Streaming chunk handler for `ODX_LINK_KIND_BLOB`. */
    odx_blob_commit_fn_t on_blob_commit; /**< CRC-verified commit handler for `ODX_LINK_KIND_BLOB`. */
    odx_blob_abort_fn_t on_blob_abort;   /**< Abort handler for `ODX_LINK_KIND_BLOB`. */
    void *xfer_ctx;                      /**< Opaque caller context for buffer/BLOB callbacks. */
    odx_link_atomic_rw_fn_t atomic_rw;   /**< Optional atomic load/store hook for `bound_ptr`. */
    const odx_enum_desc_t *enum_desc;    /**< Optional constant `ODX_ENUM` descriptor (`NULL` if non-enum). */
} odx_link_entry_t;

/** @brief Cached most recent inbound sample for a stream ID. */
typedef struct {
    uint16_t id;          /**< Inbound stream channel ID. */
    uint8_t val_type;     /**< Wire value tag (`odx_val_type_t`). */
    bool valid;           /**< True once at least one sample has been cached. */
    uint32_t tick_ms;     /**< Sender timestamp (ms) of cached sample. */
    odx_link_val_t value; /**< Cached latest scalar sample value. */
} odx_link_rx_sample_t;

/** @brief Decoded remote catalog descriptor item yielded during `odx_link_browse_async`. */
typedef struct {
    uint16_t id;                         /**< Remote catalog entry ID. */
    uint8_t kind;                        /**< Remote entry kind (`odx_link_kind_t`). */
    uint8_t val_type;                    /**< Remote scalar value tag (`odx_val_type_t`). */
    uint8_t flags;                       /**< Remote access and limit flags (`ODX_LINK_*`). */
    int8_t si_prefix;                    /**< Decimal SI prefix exponent (`ODX_SI_*`). */
    uint16_t unit_code;                  /**< Engineering unit code (`ODX_UNIT_*`). */
    uint32_t period_ms;                  /**< Active stream publish period (ms). */
    uint32_t min_period_ms;              /**< Minimum configurable stream period (ms). */
    bool has_limits;                     /**< True when `min_val`/`max_val` limits were reported. */
    bool has_val;                        /**< True when initial scalar value is included. */
    uint16_t enum_id;                    /**< Remote enum schema ID (`0` = non-enum, `1..255` -> `0xFE00|id`). */
    odx_link_val_t min_val;              /**< Typed minimum limit value. */
    odx_link_val_t max_val;              /**< Typed maximum limit value. */
    double min_f64;                      /**< Lower limit converted to `double`. */
    double max_f64;                      /**< Upper limit converted to `double`. */
    odx_link_val_t val;                  /**< Reported scalar value. */
    char name[ODX_LINK_REMOTE_NAME_MAX]; /**< Decoded remote entry symbol name. */
} odx_link_remote_item_t;

/** @brief Remote peer identity, catalog count, and negotiated MTU/CRC capabilities. */
typedef struct {
    uint16_t node_id;              /**< Remote peer node identifier. */
    uint16_t dgram_ep;             /**< Remote advertised datagram endpoint port. */
    uint16_t catalog_count;        /**< Total published entries on remote peer. */
    uint16_t peer_dgram_max_frame; /**< Remote datagram frame ceiling (bytes). */
    uint16_t peer_pipe_max_frame;  /**< Remote pipe frame ceiling (bytes). */
    odx_crc_profile_t crc_profile; /**< Negotiated active CRC profile. */
    bool strict_hd6;               /**< True when remote requested strict HD=6 framing. */
    uint64_t catalog_hash;         /**< Deterministic 64-bit FNV-1a hash of remote catalog. */
} odx_link_hello_info_t;

/** @brief Asynchronous completion callback for `odx_link_param_get_async`. */
typedef void (*odx_link_param_get_fn_t)(void *user_ctx, odx_status_t status, uint16_t param_id,
                                        const odx_link_val_t *val);
/** @brief Asynchronous completion callback for `odx_link_hello_req_async`. */
typedef void (*odx_link_hello_fn_t)(void *user_ctx, odx_status_t status, const odx_link_hello_info_t *info);
/** @brief Item visitor callback invoked per discovered remote catalog entry. */
typedef void (*odx_link_browse_item_fn_t)(void *user_ctx, const odx_link_remote_item_t *item);
/** @brief Completion callback invoked after finishing or failing a browse page. */
typedef void (*odx_link_browse_done_fn_t)(void *user_ctx, odx_status_t status, uint16_t total_count,
                                          uint16_t next_cursor);
/** @brief Item visitor callback invoked per decoded enumerator of `SCHEMA_REQ(0xFE00 | enum_id)`. */
typedef void (*odx_link_enum_item_fn_t)(void *user_ctx, uint16_t enum_id, int64_t val, const char *name,
                                        size_t name_len);
/** @brief Completion callback invoked after finishing or failing `odx_link_enum_get_async`. */
typedef void (*odx_link_enum_done_fn_t)(void *user_ctx, odx_status_t status, uint16_t enum_id, const char *type_name,
                                        size_t type_name_len, uint8_t count);

/** @brief High-level application event callbacks dispatched by `odx_link_t`. */
typedef struct {
    odx_status_t (*on_param_write)(void *app_ctx, uint16_t param_id,
                                   const odx_link_val_t *new_val); /**< Inbound write validation hook. */
    void (*on_param_changed)(void *app_ctx, uint16_t param_id,
                             const odx_link_val_t *new_val); /**< Post-commit parameter notification hook. */
    void (*on_stream)(void *app_ctx, uint16_t stream_id, uint32_t tick_ms,
                      const odx_link_val_t *val); /**< Inbound telemetry stream sample callback. */
    void (*on_log)(void *app_ctx, odx_log_level_t level, uint32_t tick_ms,
                   const char *text); /**< Inbound link diagnostic log callback. */
    void (*on_hello_ep)(void *app_ctx,
                        uint16_t remote_dgram_ep); /**< Remote datagram endpoint announcement callback. */
    void (*on_peer_reboot)(void *app_ctx, uint16_t node_id, uint32_t old_boot_id,
                           uint32_t new_boot_id); /**< Peer reboot epoch change callback. */
    void (*on_comm_error)(void *app_ctx, odx_status_t err,
                          const odx_hdr_t *hdr); /**< Communication/framing error callback. */
} odx_link_callbacks_t;

/** @brief Caller-provided configuration and backing buffers for `odx_link_t`. */
typedef struct {
    const odx_dgram_io_t *dgram_io;        /**< Optional datagram fast-channel I/O contract. */
    void *dgram_io_ctx;                    /**< Opaque context passed to `dgram_io`. */
    const odx_pipe_io_t *pipe_io;          /**< Optional reliable byte-stream pipe I/O contract. */
    void *pipe_io_ctx;                     /**< Opaque context passed to `pipe_io`. */
    uint8_t *dgram_tx_buf;                 /**< Caller datagram scratch frame buffer (`>= dgram_max_frame`). */
    uint16_t dgram_tx_buf_cap;             /**< Byte capacity of `dgram_tx_buf`. */
    uint8_t *pipe_rx_buf;                  /**< Caller reliable session RX ring buffer. */
    size_t pipe_rx_buf_cap;                /**< Byte capacity of `pipe_rx_buf`. */
    uint8_t *pipe_tx_buf;                  /**< Caller reliable session TX ring buffer. */
    size_t pipe_tx_buf_cap;                /**< Byte capacity of `pipe_tx_buf`. */
    odx_link_entry_t *entries;             /**< Caller-owned array backing local object dictionary. */
    uint16_t entries_cap;                  /**< Maximum entries storable in `entries`. */
    odx_link_rx_sample_t *rx_cache;        /**< Optional caller array caching latest inbound stream values. */
    uint16_t rx_cache_cap;                 /**< Entry capacity of `rx_cache`. */
    const odx_link_callbacks_t *callbacks; /**< Application event handler table (optional). */
    void *app_ctx;                         /**< Opaque caller context forwarded to callbacks. */
    uint16_t node_id;                      /**< Local node identifier (`1..65534`). */
    uint32_t boot_id;                      /**< Non-zero local session/boot epoch identifier. */
    uint16_t expected_node_id;             /**< Accepted peer `node_id` (`0` latches first sender). */
    uint16_t local_dgram_ep;               /**< Advertised local datagram endpoint port. */
    uint16_t dgram_max_frame;              /**< Datagram frame ceiling (`0` = default, else `64..4096`). */
    uint16_t pipe_max_frame;               /**< Reliable pipe frame ceiling (`0` = default, else `64..4096`). */
    uint16_t dgram_ttl_ms;                 /**< Datagram telemetry validity TTL (ms). */
    uint32_t dgram_flush_interval_ms;      /**< Automatic telemetry flush delay (ms, `0` = manual). */
    uint32_t dgram_watchdog_timeout_ms;    /**< Datagram silence watchdog timeout (ms, `0` disables). */
    uint32_t pipe_sbo_ttl_ms;              /**< SBO prepare token TTL (ms). */
    uint32_t pipe_req_timeout_ms;          /**< Reliable RPC request timeout (ms). */
    uint32_t pipe_hb_interval_ms;          /**< Keepalive heartbeat send interval (ms, `0` disables). */
    uint32_t pipe_hb_timeout_ms;           /**< Keepalive heartbeat silence timeout (ms, `0` disables). */
    const odx_transport_t *transport;      /**< Optional unified/dual `odx_transport_t` bridge. */
    void *transport_ctx;                   /**< Opaque context passed to `transport` vtable. */
    odx_crc_profile_t crc_profile;         /**< Initial CRC integrity profile. */
    bool strict_hd6;                       /**< Enable strict Hamming distance 6 length clamping. */
    uint32_t transport_caps;               /**< Additional `ODX_TRANSPORT_CAP_*` capabilities for direct `pipe_io`. */
} odx_link_cfg_t;

#ifndef ODX_LINK_MAX_PENDING_EVENTS
/// @brief Maximum simultaneously tracked confirmed `ODX_LINK_SYS_EVENT_PUSH` (`0xFF03`) retries.
#define ODX_LINK_MAX_PENDING_EVENTS 4U
#endif
ODX_STATIC_ASSERT((ODX_LINK_MAX_PENDING_EVENTS >= 1U) && (ODX_LINK_MAX_PENDING_EVENTS <= 32U),
                  "ODX_LINK_MAX_PENDING_EVENTS must be in [1..32]");
#ifndef ODX_LINK_EVENT_MAX_RETRIES
/// @brief Maximum `ODX_LINK_SYS_EVENT_PUSH` (`0xFF03`) retransmissions before timing out.
#define ODX_LINK_EVENT_MAX_RETRIES 8U
#endif
ODX_STATIC_ASSERT((ODX_LINK_EVENT_MAX_RETRIES >= 1U) && (ODX_LINK_EVENT_MAX_RETRIES <= 32U),
                  "ODX_LINK_EVENT_MAX_RETRIES must be in [1..32]");

/** @brief Pending `ODX_LINK_SYS_EVENT_PUSH` confirmation slot for reliable unconfirmed TX. */
typedef struct {
    bool active;             /**< True while awaiting peer `ACK` for event-pushed TX. */
    bool commit_entry;       /**< True when `ACK` commits `last_tx_ms`/`last_sent_val`. */
    uint8_t kind;            /**< Wire event kind (`1` = stream, `2` = log). */
    uint8_t retries;         /**< Retransmission count reusing `req_id`. */
    uint16_t entry_id;       /**< Local catalog stream entry ID awaiting `ACK` commit. */
    uint32_t req_id;         /**< Retained `ODX_MSG_CMD_EXEC` request ID for dedup. */
    uint32_t orig_tick_ms;   /**< Original sample/event timestamp preserved across retries. */
    uint32_t sent_ms;        /**< Most recent TX timestamp governing retry timeout (ms). */
    uint32_t timeout_ms;     /**< Per-attempt acknowledgment timeout window (ms). */
    odx_link_val_t sent_val; /**< Sample value re-encoded on retry and committed on `ACK`. */
} odx_link_event_pending_t;

/** @brief Unified high-level Ordatrix link instance (`odx_transport_t`, dual, dgram-only, or
 * unified pipe). */
struct odx_link_s {
    odx_link_cfg_t cfg;                      /**< Copied link configuration. */
    bool has_dgram_tx;                       /**< True if datagram TX capability is configured. */
    bool has_pipe;                           /**< True if reliable pipe channel is configured. */
    bool unified_mode;                       /**< True when datagrams multiplex over pipe I/O. */
    uint32_t eff_transport_caps;             /**< Combined `ODX_TRANSPORT_CAP_*` flags for routing QoS. */
    bool rx_from_reliable;                   /**< True while dispatching inbound RX from reliable pipe. */
    bool rx_force_reliable;                  /**< Temporary unified-mode reliable batch marker. */
    odx_dgram_io_t unified_dgram_io;         /**< Internal unified datagram-over-pipe shim I/O. */
    const odx_transport_t *active_transport; /**< Bound `odx_transport_t` vtable if active. */
    void *active_transport_ctx;              /**< Bound context for `active_transport`. */
    odx_transport_t transport_bridge;        /**< Adapter bridging transport callbacks to link. */
    odx_dgram_io_t dgram_bridge_io;          /**< Bridged datagram I/O contract over `transport`. */
    odx_pipe_io_t pipe_bridge_io;            /**< Bridged pipe I/O contract over `transport`. */
    uint16_t negotiated_dgram_mtu;           /**< Active negotiated datagram frame limit (B). */
    uint16_t negotiated_pipe_mtu;            /**< Active negotiated pipe frame limit (B). */
    odx_crc_profile_t active_crc_profile;    /**< Active negotiated CRC integrity profile. */
    bool active_strict_hd6;                  /**< Active negotiated HD=6 enforcement flag. */
    bool connect_pending;                    /**< True while async transport connect is pending. */
    bool transport_ready;                    /**< True once underlying transport reports ready. */
    bool circuit_tripped;                    /**< True after disconnect tripped Circuit Breaker. */
    uint32_t peer_reboot_seq;                /**< Observed peer reboot count. */
    bool dgram_flush_retry;                  /**< True when congested datagram TX awaits retry. */
    uint32_t dgram_flush_retry_ms;           /**< Scheduled timestamp for datagram TX retry (ms). */
    uint8_t throttle_div;                    /**< Adaptive telemetry rate divisor (`1`/`2`/`4`/`8`). */
    uint16_t throttle_ok_streak;             /**< Consecutive clean cycles before throttling recovers. */
    uint64_t last_dgram_lost;                /**< Last sampled local lost-datagram count. */
    uint64_t last_peer_dgram_lost;           /**< Last sampled remote lost-datagram count. */
    uint32_t next_xfer_id;                   /**< Monotonic large-transfer identifier generator. */
    odx_link_tx_xfer_t tx_xfer;              /**< Active outbound reliable large-transfer slot. */
    odx_link_rx_xfer_t rx_xfer;              /**< Active inbound reliable large-transfer slot. */
    odx_link_single_pending_t pending_singles[ODX_LINK_MAX_PENDING_SINGLE]; /**< Pending short buffer TX slots. */
    odx_link_event_pending_t pending_events[ODX_LINK_MAX_PENDING_EVENTS];   /**< Pending `0xFF03` event pushes. */
    uint16_t pending_log_len; /**< Retained reliable log `0xFF03` payload byte length. */
    uint8_t pending_log_payload[5U + 2U + ODX_LINK_LOG_MAX_TEXT]; /**< Retained log `0xFF03` wire payload. */
    odx_dgram_tx_t dgram_tx;                                      /**< Embedded best-effort datagram transmitter. */
    odx_dgram_rx_t dgram_rx;                                      /**< Embedded best-effort datagram receiver. */
    uint8_t dgram_reasm_buf[2U + ODX_LINK_LOG_MAX_TEXT];          /**< Internal reassembly scratch for log records. */
    odx_session_t session;                                        /**< Embedded reliable command/SBO/BLOB session. */
    odx_app_callbacks_t dgram_cbs;                                /**< Internal datagram-channel callback table. */
    odx_app_callbacks_t pipe_cbs;                                 /**< Internal reliable-pipe callback table. */
    uint16_t entry_count;                                         /**< Number of registered catalog entries. */
    uint16_t pub_count;                                           /**< Number of remotely visible catalog entries. */
    uint16_t rx_cache_count;                                      /**< Occupied entries in `rx_cache`. */
    uint16_t remote_dgram_ep;                                     /**< Peer datagram endpoint announced via HELLO. */
    uint16_t dst_node_id;                      /**< Outbound destination node ID (`0` = unaddressed). */
    bool has_poll_clock;                       /**< True after `last_now_ms` has been captured. */
    uint32_t last_now_ms;                      /**< Most recent monotonic clock observed (ms). */
    bool staged_param_valid;                   /**< True when server staged an SBO param write. */
    uint16_t staged_param_id;                  /**< Target ID of staged SBO parameter write. */
    odx_link_val_t staged_param_val;           /**< Staged parameter value awaiting `CMD_COMMIT`. */
    bool staged_cmd_valid;                     /**< True when server staged an SBO command. */
    uint16_t staged_cmd_id;                    /**< Target ID of staged SBO command. */
    int64_t staged_cmd_arg;                    /**< Staged argument awaiting `CMD_COMMIT`. */
    uint8_t pending_schema_kind;               /**< Kind of active async HELLO/GET/BROWSE request. */
    uint32_t pending_schema_req_id;            /**< Awaited request ID for schema/HELLO RPC. */
    uint16_t pending_schema_arg;               /**< Context argument (param ID or cursor) for RPC. */
    uint32_t pending_schema_started_ms;        /**< Dispatch timestamp (ms) of active schema RPC. */
    uint32_t pending_schema_timeout_ms;        /**< Timeout budget (ms) for active schema RPC. */
    odx_link_param_get_fn_t on_param_get_done; /**< Async `param_get_async` completion callback. */
    odx_link_hello_fn_t on_hello_done;         /**< Async HELLO/connect completion callback. */
    odx_link_browse_item_fn_t on_browse_item;  /**< Item visitor callback for catalog browse. */
    odx_link_browse_done_fn_t on_browse_done;  /**< Page completion callback for catalog browse. */
    odx_link_enum_item_fn_t on_enum_item;      /**< Item visitor callback for enum schema query. */
    odx_link_enum_done_fn_t on_enum_done;      /**< Completion callback for enum schema query. */
    void *pending_schema_ctx;                  /**< Opaque caller context for schema/HELLO RPC. */
    bool auto_sbo_active;                      /**< True while awaiting initial TX before SBO upgrade. */
    uint16_t auto_sbo_cmd_id;                  /**< Command ID for optional automatic SBO upgrade. */
    uint32_t auto_sbo_started_ms;              /**< Start timestamp (ms) bounding total RPC timeout. */
    uint32_t auto_sbo_timeout_ms;              /**< Total RPC timeout budget (ms) for SBO upgrade. */
    uint16_t auto_sbo_payload_len;             /**< Cached CBOR payload length for SBO upgrade. */
    uint8_t auto_sbo_payload[32];              /**< Cached CBOR payload bytes for SBO upgrade. */
    odx_cmd_done_fn_t auto_sbo_user_cb;        /**< Caller completion callback wrapped by auto-SBO. */
    void *auto_sbo_user_ctx;                   /**< Opaque context for `auto_sbo_user_cb`. */
};

/** @brief Backing buffer descriptor populated by `ODX_LINK_STATIC` for single-call static startup. */
typedef struct {
    uint8_t *dgram_tx_buf;          /**< Caller datagram scratch TX buffer. */
    uint16_t dgram_tx_buf_cap;      /**< Capacity in bytes of `dgram_tx_buf`. */
    uint8_t *pipe_rx_buf;           /**< Caller session pipe RX ring buffer. */
    size_t pipe_rx_buf_cap;         /**< Capacity in bytes of `pipe_rx_buf`. */
    uint8_t *pipe_tx_buf;           /**< Caller session pipe TX staging buffer. */
    size_t pipe_tx_buf_cap;         /**< Capacity in bytes of `pipe_tx_buf`. */
    odx_link_entry_t *entries;      /**< Caller catalog entry array. */
    uint16_t entries_cap;           /**< Maximum number of catalog entries. */
    odx_link_rx_sample_t *rx_cache; /**< Caller latest-sample stream RX cache. */
    uint16_t rx_cache_cap;          /**< Maximum cached RX stream slots. */
    uint16_t frame_max;             /**< Configured per-channel wire frame ceiling. */
} odx_link_static_buffers_t;

/** @brief Compile-time ABI stamp guarding caller vs compiled library struct/macro compatibility. */
#define ODX_ABI_STAMP                                                                                                  \
    ((ODX_CAST_(uint64_t, sizeof(odx_link_t)) * 0x9E3779B185EBCA87ULL) ^                                               \
     (ODX_CAST_(uint64_t, sizeof(odx_link_entry_t)) << 32U) ^ (ODX_CAST_(uint64_t, sizeof(odx_session_t)) << 16U) ^    \
     ODX_CAST_(uint64_t, ODX_LINK_REMOTE_NAME_MAX))

#ifdef __cplusplus
}
#endif

#endif /* ODX_LINK_TYPES_H */
