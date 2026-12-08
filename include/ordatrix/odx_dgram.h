/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_dgram.h
 * @brief Best-effort datagram telemetry TX batcher/fragmenter and RX reassembler/watchdog API.
 */
#ifndef ODX_DGRAM_H
#define ODX_DGRAM_H

#include <stdbool.h>
#include <stdint.h>

#include "ordatrix/odx_callbacks.h"
#include "ordatrix/odx_io.h"
#include "ordatrix/odx_schema.h"
#include "ordatrix/odx_types.h"

#if defined(__BYTE_ORDER__) && defined(__ORDER_LITTLE_ENDIAN__)
/// @brief Evaluates to 1 on Little-Endian targets, permitting raw fixed-width struct pushes.
#define ODX_HOST_IS_LITTLE_ENDIAN (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
#elif defined(__LITTLE_ENDIAN__) || defined(_LITTLE_ENDIAN) || defined(_MSC_VER)
/// @brief Evaluates to 1 on Little-Endian targets, permitting raw fixed-width struct pushes.
#define ODX_HOST_IS_LITTLE_ENDIAN (1)
#else
/// @brief Evaluates to 1 on Little-Endian targets, permitting raw fixed-width struct pushes.
#define ODX_HOST_IS_LITTLE_ENDIAN (0)
#endif

#ifdef __cplusplus
extern "C" {
#endif

/// @brief Fixed batch payload header size in bytes (`rec_size`, `rec_count`, `ttl_ms`, `reserved`).
#define ODX_DGRAM_BATCH_HDR_SIZE 8U
/// @brief Per-record prefix size in bytes (`tick_ms`) inside a telemetry batch.
#define ODX_DGRAM_BATCH_REC_HDR_SIZE 4U
/// @brief Default non-fragmented batch record limit (`472 B`) at fallback `ODX_DEFAULT_FRAME_SIZE`
/// with 4-byte CRC (runtime limit up to `effective_max_payload - 12`).
#define ODX_DGRAM_BATCH_MAX_REC_SIZE (ODX_DEFAULT_MAX_PAYLOAD - ODX_DGRAM_BATCH_HDR_SIZE - ODX_DGRAM_BATCH_REC_HDR_SIZE)

/// @brief Fragment header size in bytes preceding chunk data inside `ODX_MSG_TELEMETRY_FRAG`.
#define ODX_DGRAM_FRAG_HDR_SIZE 12U
/// @brief Default fragment chunk capacity (`472 B`) at fallback `ODX_DEFAULT_FRAME_SIZE` with
/// 4-byte CRC (runtime limit up to `effective_max_payload - 12`).
#define ODX_DGRAM_FRAG_MAX_DATA (ODX_DEFAULT_MAX_PAYLOAD - ODX_DGRAM_FRAG_HDR_SIZE)
/// @brief Maximum fragment count per fragmented record (`64`, bitmask-tracked).
#define ODX_DGRAM_MAX_FRAG_PARTS 64U

ODX_STATIC_ASSERT(ODX_DGRAM_BATCH_MAX_REC_SIZE ==
                      (ODX_DEFAULT_MAX_PAYLOAD - ODX_DGRAM_BATCH_HDR_SIZE - ODX_DGRAM_BATCH_REC_HDR_SIZE),
                  "Default datagram batch max record must match payload ceiling");
ODX_STATIC_ASSERT(ODX_DGRAM_FRAG_MAX_DATA == (ODX_DEFAULT_MAX_PAYLOAD - ODX_DGRAM_FRAG_HDR_SIZE),
                  "Default datagram frag max chunk must match payload ceiling");
ODX_STATIC_ASSERT((ODX_MIN_FRAME_SIZE - ODX_ENVELOPE_OVERHEAD) >
                      (ODX_DGRAM_BATCH_HDR_SIZE + ODX_DGRAM_BATCH_REC_HDR_SIZE),
                  "Min frame payload must exceed datagram batch header");
ODX_STATIC_ASSERT((ODX_MIN_FRAME_SIZE - ODX_ENVELOPE_OVERHEAD) > ODX_DGRAM_FRAG_HDR_SIZE,
                  "Min frame payload must exceed datagram frag header");

/** @brief Configuration for initializing a datagram telemetry transmitter (`odx_dgram_tx_t`). */
typedef struct {
    const odx_dgram_io_t *io;   /**< Required datagram send/clock/CRC vtable. */
    void *io_ctx;               /**< Opaque context passed to `io` callbacks. */
    uint8_t *tx_buf;            /**< Caller-owned scratch buffer (`>= max_frame_size`). */
    uint16_t tx_buf_cap;        /**< Capacity of `tx_buf` in bytes. */
    uint16_t node_id;           /**< Local sender node ID (`0..65534`). */
    uint32_t boot_id;           /**< Non-zero local session/boot epoch identifier. */
    uint16_t ttl_ms;            /**< Default batch/fragment validity TTL in milliseconds. */
    uint32_t flush_interval_ms; /**< Auto-flush interval (`0` = manual `odx_dgram_flush`). */
    uint16_t max_frame_size;    /**< MTU ceiling (`0` = `ODX_DEFAULT_FRAME_SIZE`, else `64..4096`). */
} odx_dgram_tx_cfg_t;

/** @brief Zero-allocation datagram telemetry transmitter state. */
typedef struct {
    odx_dgram_tx_cfg_t cfg;           /**< Copied transmitter configuration. */
    uint16_t effective_max_frame;     /**< Clamped wire frame limit (bytes). */
    uint16_t effective_max_payload;   /**< Maximum usable payload bytes per frame. */
    uint16_t effective_batch_max_rec; /**< Max single record size before auto-fragmenting. */
    uint16_t effective_frag_max_data; /**< Max fragment chunk size inside `TELEMETRY_FRAG`. */
    odx_crc_profile_t crc_profile;    /**< Active CRC profile. */
    bool strict_hd6;                  /**< True when HD=6 length clamping is enabled. */
    uint8_t crc_size;                 /**< Trailing CRC size in bytes (`1`, `2`, or `4`). */
    uint16_t dst_node_id;             /**< Outbound destination node ID (`0` = unaddressed). */
    uint32_t seq_num;                 /**< Monotonic datagram sequence counter. */
    uint32_t frag_group_id;           /**< Rolling group ID assigned to fragmented records. */
    uint16_t pending_schema_id;       /**< Schema ID of queued records in current batch. */
    uint16_t pending_rec_size;        /**< Uniform record size of queued records. */
    uint16_t pending_rec_count;       /**< Count of queued records awaiting flush. */
    uint16_t pending_payload_len;     /**< Accumulated batch payload length in bytes. */
    uint32_t batch_start_ms;          /**< Clock timestamp when active batch opened (ms). */
    uint32_t batch_last_tick_ms;      /**< Sample timestamp of most recently pushed record (ms). */
    uint64_t frames_sent;             /**< Cumulative datagram frames sent. */
    uint64_t records_sent;            /**< Cumulative individual telemetry records sent. */
} odx_dgram_tx_t;

/** @brief Diagnostic counters maintained by a datagram receiver (`odx_dgram_rx_t`). */
typedef struct {
    uint64_t frames_ok;           /**< Valid datagram frames accepted. */
    uint64_t frames_bad_envelope; /**< Rejected due to magic/version/type/length/bounds error. */
    uint64_t frames_bad_crc;      /**< Rejected due to `hdr_crc8` or trailing CRC mismatch. */
    uint64_t frames_bad_node;     /**< Rejected due to `node_id` mismatch or invalid ID. */
    uint64_t frames_stale;        /**< Rejected due to stale batch/fragment TTL. */
    uint64_t frames_bad_payload;  /**< Rejected due to malformed batch/fragment record layout. */
    uint64_t frames_dropped_frag; /**< Fragmented groups dropped incomplete or evicted. */
    uint64_t records_ok;          /**< Total decoded records delivered to `on_telemetry`. */
    uint64_t packets_lost;        /**< Sequence gap packets detected. */
    uint64_t packets_duplicated;  /**< Replay/duplicate sequence packets dropped. */
    uint64_t packets_reordered;   /**< Out-of-order packets accepted within replay window. */
    uint64_t packets_too_old;     /**< Packets falling behind the 64-packet replay window. */
    uint64_t peer_reboots;        /**< Detected peer `boot_id` epoch transitions. */
    uint64_t watchdog_timeouts;   /**< Silence intervals exceeding `watchdog_timeout_ms`. */
} odx_dgram_rx_stats_t;

/** @brief Configuration for initializing a datagram telemetry receiver (`odx_dgram_rx_t`). */
typedef struct {
    const odx_dgram_io_t *io;             /**< Optional I/O contract (`NULL` uses software CRC). */
    const odx_app_callbacks_t *callbacks; /**< Required application callback table. */
    void *app_ctx;                        /**< Opaque caller context forwarded to callbacks. */
    uint16_t expected_node_id;            /**< Accepted peer `node_id` (`0` latches first valid peer). */
    uint32_t watchdog_timeout_ms;         /**< Silence watchdog duration (`0` disables). */
    uint8_t *reasm_buf;                   /**< Optional caller fragment reassembly buffer. */
    uint16_t reasm_buf_cap;               /**< Capacity of `reasm_buf` in bytes. */
    uint16_t max_frame_size;              /**< MTU ceiling (`0` = default, else `64..4096`). */
} odx_dgram_rx_cfg_t;

/** @brief Zero-allocation datagram receiver tracking replay window, fragments, and watchdog. */
typedef struct {
    odx_dgram_rx_cfg_t cfg;           /**< Copied receiver configuration. */
    uint16_t effective_max_frame;     /**< Resolved maximum accepted frame length (B). */
    uint16_t effective_max_payload;   /**< Maximum accepted payload length (B). */
    uint16_t effective_batch_max_rec; /**< Max single batch record byte length. */
    uint16_t effective_frag_max_data; /**< Max fragment slice byte length. */
    odx_crc_profile_t crc_profile;    /**< Expected/negotiated CRC profile. */
    bool strict_hd6;                  /**< True when HD=6 length checks apply. */
    uint16_t local_node_id;           /**< Local node ID filtering addressed datagrams (`0` accepts all). */
    odx_dgram_rx_stats_t stats;       /**< Cumulative diagnostic counters. */
    bool has_peer;                    /**< True once a valid peer `node_id`/`boot_id` is latched. */
    uint16_t peer_node_id;            /**< Active latched peer `node_id`. */
    uint32_t peer_boot_id;            /**< Active latched peer `boot_id`. */
    bool has_seq;                     /**< True after initial sequence baseline is established. */
    uint32_t last_seq;                /**< Highest in-sequence number observed. */
    uint64_t seen_mask;               /**< 64-bit sliding anti-replay window relative to `last_seq`. */
    bool has_clock_offset;            /**< True once sender-vs-receiver clock skew is locked. */
    uint32_t base_offset_ms;          /**< Tracked clock skew offset for TTL freshness checks. */
    uint32_t last_rx_ms;              /**< Receiver local timestamp of last accepted datagram (ms). */
    bool watchdog_reported;           /**< True after watchdog fire suppressed duplicate timeout events. */
    bool frag_active;                 /**< True while reassembling a multi-part record. */
    bool frag_complete;               /**< True once active fragment group completed delivery. */
    uint32_t frag_group_id;           /**< Active fragment group identifier. */
    uint16_t frag_schema_id;          /**< Schema ID of active fragmented record. */
    uint16_t frag_total_size;         /**< Declared full record byte size. */
    uint16_t frag_part_total;         /**< Total expected fragment parts (`<= 64`). */
    uint32_t frag_tick_ms;            /**< Origin timestamp of the fragmented record. */
    uint64_t frag_part_mask;          /**< Bitmask tracking received fragment parts. */
} odx_dgram_rx_t;

/** @brief Convenience pair bundling TX and RX datagram state on one endpoint. */
typedef struct {
    odx_dgram_tx_t tx; /**< Datagram transmitter handle. */
    odx_dgram_rx_t rx; /**< Datagram receiver handle. */
} odx_dgram_stream_t;

/** @brief Initialize `tx` with caller-supplied I/O contract and single-frame buffer. */
odx_status_t odx_dgram_tx_init(odx_dgram_tx_t *tx, const odx_dgram_tx_cfg_t *cfg);
/** @brief Reconfigure `tx` effective MTU ceiling and CRC profile after peer negotiation. */
odx_status_t odx_dgram_tx_configure_mtu(odx_dgram_tx_t *tx, uint16_t max_frame_size, odx_crc_profile_t profile,
                                        bool strict_hd6);
/** @brief Set outbound `dst_node_id` for multi-drop addressing (`0` disables `ODX_FLAG_ADDRESSED`,
 * `0xFFFF` broadcasts). */
void odx_dgram_tx_set_dst_node_id(odx_dgram_tx_t *tx, uint16_t dst_node_id);
/** @brief Return current configured outbound `dst_node_id` (`0` = unaddressed). */
uint16_t odx_dgram_tx_get_dst_node_id(const odx_dgram_tx_t *tx);
/** @brief Enqueue or transmit one telemetry record (batched or auto-fragmented if oversized). */
odx_status_t odx_dgram_push_record(odx_dgram_tx_t *tx, uint16_t schema_id, uint32_t tick_ms, const uint8_t *data,
                                   uint16_t rec_size);

/** @brief Inline wrapper casting a struct pointer to raw bytes for `odx_dgram_push_record`. */
static inline odx_status_t odx_dgram_push_raw(odx_dgram_tx_t *tx, uint16_t schema_id, uint32_t tick_ms,
                                              const void *record_ptr, uint16_t rec_size) {
    return odx_dgram_push_record(tx, schema_id, tick_ms, ODX_CAST_(const uint8_t *, record_ptr), rec_size);
}

/** @brief Validate floats for finiteness against `schema` and push a Little-Endian record. */
odx_status_t odx_dgram_tx_push_struct(odx_dgram_tx_t *tx, uint32_t tick_ms, const odx_schema_desc_t *schema,
                                      const void *record, size_t record_size);

/// @brief Type-checked helper macro asserting Little-Endian host layout and pushing `*sample_ptr`.
#define ODX_DGRAM_PUSH_STRUCT(tx, schema_id, tick_ms, sample_ptr)                                                      \
    odx_dgram_push_raw(                                                                                                \
        (tx), (schema_id), (tick_ms), (sample_ptr),                                                                    \
        ODX_CAST_(uint16_t,                                                                                            \
                  sizeof(*(sample_ptr)) +                                                                              \
                      0U * sizeof(char[(ODX_HOST_IS_LITTLE_ENDIAN && (sizeof(*(sample_ptr)) <= 0xFFFFU)) ? 1 : -1])))

/// @brief Schema-validated macro invoking `odx_dgram_tx_push_struct` for `*sample_ptr`.
#define ODX_DGRAM_PUSH_TYPED(tx, tick_ms, schema_ptr, sample_ptr)                                                      \
    odx_dgram_tx_push_struct(                                                                                          \
        (tx), (tick_ms), (schema_ptr), (sample_ptr),                                                                   \
        sizeof(*(sample_ptr)) +                                                                                        \
            0U * sizeof(char[(ODX_HOST_IS_LITTLE_ENDIAN && (sizeof(*(sample_ptr)) <= 0xFFFFU)) ? 1 : -1]))

/** @brief Immediately flush any pending batched telemetry frame from `tx`. */
odx_status_t odx_dgram_flush(odx_dgram_tx_t *tx);
/** @brief Poll `tx` batching timer and flush buffered records when `flush_interval_ms` elapses. */
odx_status_t odx_dgram_tx_poll(odx_dgram_tx_t *tx, uint32_t now_ms);

/** @brief Initialize `rx` with callbacks, optional fragment reassembly buffer, and watchdog config.
 */
odx_status_t odx_dgram_rx_init(odx_dgram_rx_t *rx, const odx_dgram_rx_cfg_t *cfg);
/** @brief Reconfigure `rx` effective MTU ceiling and CRC profile after peer negotiation. */
odx_status_t odx_dgram_rx_configure_mtu(odx_dgram_rx_t *rx, uint16_t max_frame_size, odx_crc_profile_t profile,
                                        bool strict_hd6);
/** @brief Set local `node_id` used to silently filter addressed datagrams destined for other nodes
 * (`0` accepts all). */
void odx_dgram_rx_set_local_node_id(odx_dgram_rx_t *rx, uint16_t local_node_id);
/** @brief Validate and dispatch one incoming datagram frame using current receive timestamp
 * `rx_now_ms`. */
odx_status_t odx_dgram_feed(odx_dgram_rx_t *rx, const uint8_t *datagram, uint16_t len, uint32_t rx_now_ms);
/** @brief Advance watchdog timeout evaluation on `rx` at time `now_ms`. */
odx_status_t odx_dgram_rx_poll(odx_dgram_rx_t *rx, uint32_t now_ms);
/** @brief Return read-only pointer to `rx` diagnostic counters. */
const odx_dgram_rx_stats_t *odx_dgram_rx_stats(const odx_dgram_rx_t *rx);

/** @brief Initialize both `tx` and `rx` halves of an `odx_dgram_stream_t`. */
odx_status_t odx_dgram_stream_init(odx_dgram_stream_t *stream, const odx_dgram_tx_cfg_t *tx_cfg,
                                   const odx_dgram_rx_cfg_t *rx_cfg);

#ifdef __cplusplus
}
#endif

#endif /* ODX_DGRAM_H */
