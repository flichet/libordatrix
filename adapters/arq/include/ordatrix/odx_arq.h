/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_arq.h
 * @brief Optional Selective-Repeat Micro-ARQ shim with SACK and Jacobson-Karels RTT.
 */
#ifndef ODX_ARQ_H
#define ODX_ARQ_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ordatrix/odx_io.h"
#include "ordatrix/odx_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Wire framing magic `"AQ"` (`0x5141` Little-Endian). */
#define ODX_ARQ_MAGIC 0x5141U
/** @brief Fixed ARQ header length in bytes (including trailing CRC-8K/3 HEC). */
#define ODX_ARQ_HDR_SIZE 12U
/** @brief Maximum configurable sliding window size in segments. */
#define ODX_ARQ_MAX_WINDOW 8U

/** @brief Default initial RTO in milliseconds before the first RTT sample. */
#define ODX_ARQ_DEFAULT_INIT_RTO_MS 100U
/** @brief Default lower clamp on adaptive RTO in milliseconds. */
#define ODX_ARQ_DEFAULT_MIN_RTO_MS 10U
/** @brief Default upper clamp on exponential RTO backoff in milliseconds. */
#define ODX_ARQ_DEFAULT_MAX_RTO_MS 2000U
/** @brief Default delayed standalone ACK timeout in milliseconds (`0` disables delay). */
#define ODX_ARQ_DEFAULT_ACK_DELAY_MS 5U
/** @brief Default maximum retransmission count per segment before abort. */
#define ODX_ARQ_DEFAULT_MAX_RETRIES 8U
/** @brief Default stalled partial raw-frame assembly timeout in milliseconds. */
#define ODX_ARQ_DEFAULT_RX_TIMEOUT_MS 500U

/** @brief ARQ frame type bits `0..1` inside `flags`. */
#define ODX_ARQ_TYPE_MASK 0x03U
/** @brief In-order / selective-repeat payload segment. */
#define ODX_ARQ_PKT_DATA 0x00U
/** @brief Standalone cumulative ACK + SACK bitmap segment. */
#define ODX_ARQ_PKT_ACK 0x01U
/** @brief Peer reset synchronization request with new non-zero `epoch_id`. */
#define ODX_ARQ_PKT_RST_SYN 0x02U
/** @brief Peer reset acknowledgment confirming synchronized epoch. */
#define ODX_ARQ_PKT_RST_ACK 0x03U

/** @brief Bit shift for 2-bit `odx_crc_profile_t` selector inside ARQ `flags`. */
#define ODX_ARQ_CRC_SHIFT 2U
/** @brief Mask selecting the 2-bit CRC profile inside ARQ `flags`. */
#define ODX_ARQ_CRC_MASK 0x0CU
/** @brief Indicates `ack_seq` and `sack_mask` carry valid receiver window state. */
#define ODX_ARQ_FLAG_ACK_VALID 0x10U
/** @brief Requests immediate standalone acknowledgment if no piggyback DATA occurs. */
#define ODX_ARQ_FLAG_NEED_ACK 0x20U
/** @brief Reserved flag bits `6..7` (must be `0` on the wire). */
#define ODX_ARQ_FLAG_RESERVED_MASK 0xC0U

/** @brief Unpacked 12-byte Micro-ARQ wire header. */
typedef struct odx_arq_hdr {
    uint8_t flags;        /**< Type (`0..1`), CRC profile (`2..3`), ACK flags (`4..5`), reserved (`6..7` =
                             0). */
    uint8_t seq;          /**< Modulo-256 DATA segment sequence number. */
    uint8_t ack_seq;      /**< Cumulative receiver next-expected sequence number (`rcv_nxt`). */
    uint8_t sack_mask;    /**< Selective-ACK bitmap (`b`: `0..6` -> `ack_seq + 1 + b`). */
    uint8_t peer_tag;     /**< Sender's 8-bit hash of expected peer `epoch_id` (`0` if
                             unlatched/RST_SYN). */
    uint16_t epoch_id;    /**< Non-zero sender epoch ID detecting peer reboots cleanly. */
    uint16_t payload_len; /**< Payload byte length (`1..slot_mtu` for DATA, `0` for control frames). */
} odx_arq_hdr_t;

/** @brief Internal transmit window slot tracking SACK, RTT timing, and retry count. */
typedef struct odx_arq_tx_slot {
    uint16_t len;           /**< Payload byte length stored in `tx_slots_buf`. */
    uint8_t seq;            /**< Modulo-256 sequence number assigned to this slot. */
    uint8_t retries;        /**< Timeout retransmission counter for exponential backoff abort. */
    bool active;            /**< True while awaiting cumulative acknowledgment. */
    bool sacked;            /**< True once confirmed via receiver `sack_mask`. */
    bool retransmitted;     /**< True after any retransmission (Karn's algorithm guard). */
    bool fast_retx_done;    /**< True once fast SACK selective retransmit has fired. */
    bool rtt_sampled;       /**< True once an unambiguous RTT measurement was recorded. */
    bool pending_tx;        /**< True when initial wire TX was deferred by raw TX backpressure. */
    uint32_t tx_started_ms; /**< Original first-transmission timestamp for Karn-safe RTT. */
    uint32_t last_tx_ms;    /**< Latest transmission timestamp governing RTO expiration. */
} odx_arq_tx_slot_t;

/** @brief Internal receive reorder slot tracking buffered out-of-order segments. */
typedef struct odx_arq_rx_slot {
    uint16_t len;  /**< Payload byte length stored in `rx_slots_buf`. */
    uint8_t seq;   /**< Modulo-256 segment sequence number. */
    bool occupied; /**< True when holding a validated out-of-order segment. */
} odx_arq_rx_slot_t;

/** @brief Diagnostic counters and RTT estimator state exposed by @ref odx_arq_get_stats. */
typedef struct odx_arq_stats {
    uint32_t data_tx;             /**< Original DATA segments queued for transmission. */
    uint32_t data_rx;             /**< Unique valid DATA segments accepted into the receiver. */
    uint32_t data_retx_timeout;   /**< Retransmissions triggered by RTO timeout. */
    uint32_t data_retx_fast_sack; /**< Selective retransmissions triggered by SACK holes. */
    uint32_t acks_tx;             /**< Standalone ACK control frames emitted. */
    uint32_t acks_piggybacked;    /**< Outbound DATA frames carrying live `ACK_VALID` state. */
    uint32_t sack_blocks_rx;      /**< Distinct SACK hole confirmations learned from peer bitmaps. */
    uint32_t out_of_order_rx;     /**< Valid DATA segments received beyond `rcv_nxt`. */
    uint32_t dup_rx;              /**< Duplicate or already-buffered DATA segments received. */
    uint32_t bad_crc_drops;       /**< Wire packets dropped due to header/trailer integrity failure. */
    uint32_t resync_bytes;        /**< Unaligned bytes discarded during +1 B stream resync. */
    uint32_t epoch_resets;        /**< Peer epoch resets / reboot resynchronizations performed. */
    uint32_t timeout_aborts;      /**< TX window aborts after exceeding `max_retries`. */
    uint32_t srtt_ms;             /**< Current integer smoothed RTT estimate in milliseconds. */
    uint32_t rto_ms;              /**< Current adaptive/backed-off RTO in milliseconds. */
} odx_arq_stats_t;

/**
 * @brief Configuration referencing caller-owned buffers for a zero-heap `odx_arq_t` instance.
 */
typedef struct odx_arq_cfg {
    const odx_pipe_io_t *raw_io; /**< Underlying noisy byte-stream contract (`send_bytes` required). */
    void *raw_io_ctx;            /**< Opaque context passed to @p raw_io callbacks. */
    /** @brief Callback delivering lossless in-order decoded stream bytes upward. */
    void (*on_deliver_bytes)(void *app_ctx, const uint8_t *data, size_t len);
    /** @brief Optional error notification invoked on `max_retries` window abort. */
    void (*on_error)(void *app_ctx, odx_status_t err);
    void *app_ctx;                   /**< Opaque application context passed to callbacks. */
    uint8_t *tx_slots_buf;           /**< Caller storage of at least `window_size * slot_mtu` bytes. */
    size_t tx_slots_cap;             /**< Byte capacity of @p tx_slots_buf. */
    uint8_t *rx_slots_buf;           /**< Caller storage of at least `window_size * slot_mtu` bytes. */
    size_t rx_slots_cap;             /**< Byte capacity of @p rx_slots_buf. */
    uint8_t *raw_rx_buf;             /**< Caller ingress Bip-Buffer (`>= 2 * max_wire_pkt`). */
    size_t raw_rx_cap;               /**< Byte capacity of @p raw_rx_buf. */
    uint8_t *raw_tx_buf;             /**< Caller single-frame wire staging buffer (`>= max_wire_pkt`). */
    size_t raw_tx_cap;               /**< Byte capacity of @p raw_tx_buf. */
    uint8_t window_size;             /**< Sliding window size in `[1 .. ODX_ARQ_MAX_WINDOW]`. */
    uint16_t slot_mtu;               /**< Maximum DATA payload bytes per ARQ segment. */
    odx_crc_profile_t crc_profile;   /**< Wire trailer CRC integrity profile (`0..3`). */
    uint16_t epoch_id;               /**< Explicit non-zero local epoch ID (0 folds from @p boot_id). */
    uint32_t boot_id;                /**< Non-zero boot epoch folded into `epoch_id` when `epoch_id == 0`. */
    uint32_t initial_rto_ms;         /**< Initial RTO before first RTT sample (`0` defaults to 100 ms). */
    uint32_t min_rto_ms;             /**< Lower bound on adaptive RTO (`0` defaults to 10 ms). */
    uint32_t max_rto_ms;             /**< Upper bound on backoff RTO (`0` defaults to 2000 ms). */
    uint32_t ack_delay_ms;           /**< Delayed standalone ACK holdoff in ms (`0` emits immediately). */
    uint8_t max_retries;             /**< Max RTO retransmissions before abort (`0` defaults to 8). */
    uint32_t rx_assembly_timeout_ms; /**< Stalled partial raw-frame timeout in ms (`0` defaults to
                                        500). */
} odx_arq_cfg_t;

/** @brief Deterministic Selective-Repeat Micro-ARQ state instance. */
typedef struct odx_arq {
    odx_arq_cfg_t cfg;                              /**< Active sanitized configuration copy. */
    odx_arq_tx_slot_t tx_slots[ODX_ARQ_MAX_WINDOW]; /**< Transmit window metadata. */
    odx_arq_rx_slot_t rx_slots[ODX_ARQ_MAX_WINDOW]; /**< Receive reorder metadata. */
    odx_arq_stats_t stats;                          /**< Cumulative diagnostic statistics. */
    size_t raw_rx_off;                              /**< Read cursor in `raw_rx_buf`. */
    size_t raw_rx_count;                            /**< Buffered raw bytes in `raw_rx_buf`. */
    bool raw_rx_parsing;                            /**< Reentrancy guard for `odx_arq_feed_raw`. */
    bool raw_rx_has_byte_ms;                        /**< True once `raw_rx_last_byte_ms` is valid. */
    uint32_t raw_rx_last_byte_ms;                   /**< Timestamp of most recent raw ingress byte. */
    uint16_t raw_tx_off;                            /**< Pending read offset inside `raw_tx_buf`. */
    uint16_t raw_tx_len;                            /**< Remaining unsent byte count in `raw_tx_buf`. */
    uint16_t local_epoch_id;                        /**< Active non-zero sender epoch identifier. */
    uint16_t peer_epoch_id;                         /**< Latched non-zero peer epoch identifier. */
    bool peer_epoch_known;                          /**< True once first valid peer packet latched. */
    bool ever_tx;                                   /**< True once at least one packet staged on TX. */
    bool rst_syn_pending;                           /**< True when `RST_SYN` awaits wire TX. */
    bool rst_ack_pending;                           /**< True when `RST_ACK` awaits wire TX. */
    bool ack_pending;                               /**< True when receiver state awaits ACK TX. */
    bool ack_timer_armed;                           /**< True while delayed ACK timer is running. */
    uint32_t ack_pending_since_ms;                  /**< Timestamp when delayed ACK became pending. */
    uint8_t rx_contiguous_since_ack;                /**< Delivered segments since last ACK transmission. */
    uint8_t snd_una;                                /**< Oldest unacknowledged TX sequence number. */
    uint8_t snd_nxt;                                /**< Next sequence number to assign on TX write. */
    uint8_t rcv_nxt;                                /**< Next expected in-order RX sequence number. */
    uint8_t crc_size;                               /**< Wire trailer CRC size in bytes (`1`/`2`/`4`). */
    uint16_t max_wire_pkt;                          /**< Maximum wire packet length (`12 + slot_mtu + crc_sz`). */
    uint32_t srtt_x8;                               /**< Scaled smoothed RTT (`SRTT * 8`, ms). */
    uint32_t rttvar_x4;                             /**< Scaled RTT variance (`RTTVAR * 4`, ms). */
    bool rtt_init;                                  /**< True after first unambiguous Karn sample. */
    bool has_poll_clock;                            /**< True after `raw_io.get_tick_ms` or `odx_arq_poll`. */
    uint32_t last_poll_ms;                          /**< Latest monotonic millisecond timestamp observed. */
    bool initialized;                               /**< True after successful `odx_arq_init`. */
} odx_arq_t;

/**
 * @brief Populates @p cfg with safe default Micro-ARQ timing and CRC parameters.
 *
 * @param cfg Configuration structure to reset to defaults.
 */
void odx_arq_cfg_init(odx_arq_cfg_t *cfg);

/**
 * @brief Initializes a zero-heap Selective-Repeat Micro-ARQ instance.
 *
 * @param arq Uninitialized or reinitialized ARQ handle.
 * @param cfg Caller configuration referencing static TX/RX slot and wire ring buffers.
 * @return ODX_OK on success, or ODX_ERR_INVALID_ARG if parameters fail validation.
 */
odx_status_t odx_arq_init(odx_arq_t *arq, const odx_arq_cfg_t *cfg);

/**
 * @brief Triggers an explicit epoch reset request (`RST_SYN`) toward the peer.
 *
 * @param arq Initialized ARQ handle.
 * @return ODX_OK on success, or ODX_ERR_INVALID_ARG.
 */
odx_status_t odx_arq_send_reset(odx_arq_t *arq);

/**
 * @brief Upper `odx_pipe_io_t::send_bytes` shim writing application bytes into the ARQ TX window.
 *
 * @param ctx `odx_arq_t *` handle bound as upper `pipe_io_ctx`.
 * @param data Application stream bytes from upper `odx_session_t` / `odx_link_t`.
 * @param len Byte length to enqueue into free ARQ window slots.
 * @return Non-negative accepted byte count (`0 .. len`, returning `0` on full-window backpressure),
 *         or negative `odx_status_t` on invalid arguments or fatal raw TX error.
 */
int32_t odx_arq_write(void *ctx, const uint8_t *data, uint16_t len);

/**
 * @brief Returns a static `odx_pipe_io_t` adapter bridging upper `odx_session_t`/`odx_link_t` TX &
 * clock.
 *
 * @return Const pointer to an immutable `odx_pipe_io_t` vtable with `send_bytes = odx_arq_write`.
 */
const odx_pipe_io_t *odx_arq_upper_pipe_io(void);

/**
 * @brief Returns an `odx_transport_t` vtable backed by `odx_arq_t` with `ODX_TRANSPORT_CAP_RELIABLE_PIPE`.
 *
 * @return Value copy of an `odx_transport_t` vtable advertising `ODX_TRANSPORT_CAP_RELIABLE_PIPE`.
 */
odx_transport_t odx_arq_transport(void);

/**
 * @brief Ingests raw noisy wire bytes into `raw_rx_buf` and processes all valid ARQ frames.
 *
 * @param arq  Initialized ARQ handle.
 * @param data Raw bytes arriving from the physical transport.
 * @param len  Byte length of @p data.
 * @return ODX_OK on success, ODX_ERR_BUFFER_TOO_SMALL on reentrant overflow, or
 * ODX_ERR_INVALID_ARG.
 */
odx_status_t odx_arq_feed_raw(odx_arq_t *arq, const uint8_t *data, size_t len);

/**
 * @brief Drives pending raw TX drains, delayed ACKs, assembly stall timeouts, and RTO retransmits.
 *
 * @param arq    Initialized ARQ handle.
 * @param now_ms Current monotonic millisecond timestamp.
 * @return ODX_OK on success, or an error code if raw TX reported a fatal error.
 */
odx_status_t odx_arq_poll(odx_arq_t *arq, uint32_t now_ms);

/**
 * @brief Copies current ARQ runtime counters and RTT estimator state to @p out_stats.
 *
 * @param arq       Initialized ARQ handle.
 * @param out_stats Destination snapshot structure.
 * @return ODX_OK on success, or ODX_ERR_INVALID_ARG.
 */
odx_status_t odx_arq_get_stats(const odx_arq_t *arq, odx_arq_stats_t *out_stats);

#ifdef __cplusplus
}
#endif

#endif /* ODX_ARQ_H */
