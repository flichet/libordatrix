/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_xfer.h
 * @brief Arbitrary-size buffer transfer, streaming sinks, and adaptive link control declarations.
 */
#ifndef ODX_XFER_H
#define ODX_XFER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ordatrix/odx_session.h"
#include "ordatrix/odx_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/// @brief Reserved system command ID for host subscription / prescaler updates on RW streams.
#define ODX_LINK_SYS_STREAM_CFG 0xFF02U
/// @brief Reserved system command ID for confirmed single-event push over unconfirmed links.
#define ODX_LINK_SYS_EVENT_PUSH 0xFF03U

/* Access flag bits stored in `odx_link_entry_t.flags`. */
#define ODX_LINK_READ 0x01U    /**< Entry permits read queries (`PARAM_GET` / catalog value). */
#define ODX_LINK_WRITE 0x02U   /**< Entry permits write/command execution or stream period updates. */
#define ODX_LINK_SBO 0x04U     /**< Writes/commands require two-phase `Select-Before-Operate`. */
#define ODX_LINK_LIMITS 0x08U  /**< Typed numeric range `[min_val, max_val]` is enforced. */
#define ODX_LINK_RX_BIND 0x10U /**< Entry represents an inbound RX stream sink binding. */
/// @brief Exempts a telemetry stream from automatic adaptive throttling.
#define ODX_LINK_CRITICAL 0x20U
/// @brief Routes stream/log updates via OMG DDS v1.4 `RELIABLE` (`KEEP_ALL`) delivery contour.
#define ODX_LINK_RELIABLE 0x40U

/** @brief OMG DDS v1.4 inspired per-sample Quality of Service policy. */
typedef enum {
    ODX_QOS_BEST_EFFORT = 0, /**< Unacknowledged fast telemetry (`ODX_MSG_TELEMETRY_BATCH`). */
    ODX_QOS_RELIABLE = 1     /**< Lossless `KEEP_ALL` delivery over reliable pipe or `EVENT_PUSH`. */
} odx_qos_t;

/// @brief Read-only access flag mask.
#define ODX_ACCESS_RO ODX_LINK_READ
/// @brief Read/write access flag mask.
#define ODX_ACCESS_RW (ODX_LINK_READ | ODX_LINK_WRITE)
/// @brief Read/write access flag mask requiring two-phase SBO confirmation.
#define ODX_ACCESS_RW_SBO (ODX_LINK_READ | ODX_LINK_WRITE | ODX_LINK_SBO)

/* Concise access aliases. */
#define ODX_RO ODX_ACCESS_RO      /**< Shorthand read-only access mask. */
#define ODX_RW ODX_ACCESS_RW      /**< Shorthand read/write access mask. */
#define ODX_SBO ODX_ACCESS_RW_SBO /**< Shorthand read/write + SBO access mask. */

/// @brief Quality-of-service hint for bulk background buffer transfers.
#define ODX_QOS_BULK 0U
#ifndef ODX_LINK_MAX_PENDING_SINGLE
/// @brief Maximum simultaneously tracked short `ODX_MSG_BUF_SINGLE` completions.
#define ODX_LINK_MAX_PENDING_SINGLE 4U
#endif
ODX_STATIC_ASSERT((ODX_LINK_MAX_PENDING_SINGLE >= 1U) && (ODX_LINK_MAX_PENDING_SINGLE <= 32U),
                  "ODX_LINK_MAX_PENDING_SINGLE must be in [1..32]");

/** @brief Forward declaration of the high-level Ordatrix link instance. */
typedef struct odx_link_s odx_link_t;

/** @brief Completion callback invoked on the receiving side when a full buffer arrives. */
typedef void (*odx_buf_ready_fn_t)(void *user_ctx, uint16_t entry_id, const uint8_t *data, size_t len,
                                   odx_status_t status);

/** @brief Pull-style chunk producer callback for zero-RAM streaming TX (`odx_send_buf_reader`). */
typedef int32_t (*odx_buf_reader_fn_t)(void *user_ctx, uint32_t offset, uint8_t *dst, uint16_t len);

/** @brief Streaming RX chunk callback invoked per chunk without full-file buffering. */
typedef odx_status_t (*odx_blob_chunk_fn_t)(void *user_ctx, uint16_t entry_id, uint32_t offset, const uint8_t *data,
                                            uint16_t len);

/** @brief Streaming RX finalization callback invoked after end-to-end CRC-32C verification. */
typedef odx_status_t (*odx_blob_commit_fn_t)(void *user_ctx, uint16_t entry_id, uint32_t total_size, uint32_t crc32c);

/** @brief Streaming RX abort callback invoked when an active sink transfer is canceled or fails. */
typedef void (*odx_blob_abort_fn_t)(void *user_ctx, uint16_t entry_id, odx_status_t reason);

/** @brief Single static outbound reliable large-buffer transfer slot (`1 TX` per link). */
typedef struct {
    bool active;                /**< True while a multi-chunk outbound transfer is in flight. */
    bool wait_start_ack;        /**< Waiting for peer `ACK` to `ODX_MSG_BLOB_START`. */
    bool wait_chunk_ack;        /**< Waiting for peer `ACK` to active `ODX_MSG_BLOB_CHUNK`. */
    bool wait_finish_ack;       /**< Waiting for peer `ACK` to `ODX_MSG_BLOB_FINISH`. */
    bool use_reader;            /**< True when streaming chunks via `reader` callback instead of RAM slice. */
    uint16_t entry_id;          /**< Target remote `BUF`/`BLOB` catalog entry ID. */
    uint32_t xfer_id;           /**< Monotonic local transfer sequence counter. */
    uint32_t req_id;            /**< Currently awaited reliable session `req_id`. */
    uint32_t total_len;         /**< Total payload byte length. */
    uint32_t offset;            /**< Next byte offset queued or transmitted. */
    uint32_t total_crc;         /**< Full-payload Castagnoli `CRC-32C`. */
    uint32_t sent_ms;           /**< Dispatch timestamp (ms) of active step for timeout tracking. */
    uint32_t timeout_ms;        /**< Request timeout budget (ms). */
    const uint8_t *data;        /**< Caller contiguous payload buffer when `!use_reader`. */
    odx_buf_reader_fn_t reader; /**< Pull-based chunk producer callback when `use_reader`. */
    void *reader_ctx;           /**< Opaque caller context forwarded to `reader`. */
    odx_cmd_done_fn_t on_done;  /**< Completion callback invoked when transfer finishes or fails. */
    void *user_ctx;             /**< Opaque caller context forwarded to `on_done`. */
} odx_link_tx_xfer_t;

/** @brief Single static inbound reliable large-buffer / BLOB sink slot (`1 RX` per link). */
typedef struct {
    bool active;        /**< True while receiving a multi-chunk inbound BLOB/buffer. */
    bool is_blob_sink;  /**< True when bound to streaming `odx_blob_bind_sink`, else RAM buffer. */
    uint16_t entry_id;  /**< Matched local catalog entry ID. */
    uint32_t total_len; /**< Expected total payload length announced in `BLOB_START`. */
    uint32_t received;  /**< Contiguous bytes delivered to buffer/sink so far. */
} odx_link_rx_xfer_t;

/** @brief Pending short `ODX_MSG_BUF_SINGLE` completion slot. */
typedef struct {
    bool active;               /**< True while awaiting `ACK`/`NACK` for short buffer send. */
    uint16_t entry_id;         /**< Target remote buffer catalog entry ID. */
    uint32_t req_id;           /**< Correlated `ODX_MSG_BUF_SINGLE` request ID. */
    uint32_t sent_ms;          /**< Transmission timestamp (ms) for timeout expiration. */
    uint32_t timeout_ms;       /**< Per-request timeout duration (ms). */
    odx_cmd_done_fn_t on_done; /**< Caller completion callback. */
    void *user_ctx;            /**< Opaque caller context forwarded to `on_done`. */
} odx_link_single_pending_t;

/** @brief Return milliseconds until next scheduled work, `0` if ready now, or `ODX_WAIT_FOREVER`.
 */
uint32_t odx_link_next_wait(const odx_link_t *link, uint32_t now_ms);

/** @brief Configure deadband sensitivity threshold (`+/- delta`) and slow heartbeat pulse on a
 * stream. */
odx_status_t odx_link_stream_set_deadband(odx_link_t *link, uint16_t id, double delta, uint32_t heartbeat_ms);

/** @brief Remotely subscribe or update stream `id` period (`0` stops, `< min_period` is rejected).
 */
odx_status_t odx_link_stream_set_period(odx_link_t *link, uint16_t id, uint32_t period_ms, uint32_t timeout_ms,
                                        odx_cmd_done_fn_t done_cb, void *user_ctx);

/** @brief Trigger Circuit Breaker: abort active transfers and revert RW streams to
 * `init_period_ms`. */
void odx_link_on_disconnect(odx_link_t *link);

/** @brief Return current adaptive stream rate divisor (`1`, `2`, `4`, or `8`). */
uint8_t odx_link_throttle_div(const odx_link_t *link);

/** @brief Bind an inbound/outbound static byte buffer catalog entry (`ODX_LINK_KIND_BUF`). */
odx_status_t odx_buf_bind(odx_link_t *link, uint16_t id, const char *name, uint8_t *rx_buf, size_t rx_cap,
                          uint8_t flags, odx_buf_ready_fn_t on_ready, void *user_ctx);

/** @brief Bind a streaming zero-RAM inbound sink entry (`ODX_LINK_KIND_BLOB`). */
odx_status_t odx_blob_bind_sink(odx_link_t *link, uint16_t id, const char *name, uint8_t flags,
                                odx_blob_chunk_fn_t on_chunk, odx_blob_commit_fn_t on_commit,
                                odx_blob_abort_fn_t on_abort, void *user_ctx);

/** @brief Transmit an arbitrary-length buffer (`0 B .. multi-MB`) over the reliable channel.
 *  @note `qos` is reserved for future priority classes (pass `ODX_QOS_BULK`); returns `ODX_ERR_TX_BUSY`
 *        when the transport TX queue is full, or `ODX_ERR_BUSY` (numeric synonym of `ODX_ERR_TX_BUSY`,
 *        `-14`) when a transfer slot is already active. */
odx_status_t odx_send_buf(odx_link_t *link, uint16_t target_id, const uint8_t *data, uint32_t len, uint8_t qos,
                          odx_cmd_done_fn_t on_done, void *user_ctx);

/** @brief Stream an arbitrary-length payload using a pull-based `reader` callback in zero extra RAM.
 *  @note `qos` is reserved (`ODX_QOS_BULK`); returns `ODX_ERR_TX_BUSY` on transport congestion or
 *        `ODX_ERR_BUSY` (numeric synonym of `ODX_ERR_TX_BUSY`, `-14`) when another long transfer is already
 *        in progress. */
odx_status_t odx_send_buf_reader(odx_link_t *link, uint16_t target_id, uint32_t total_len, odx_buf_reader_fn_t reader,
                                 void *reader_ctx, uint8_t qos, odx_cmd_done_fn_t on_done, void *user_ctx);

#ifdef __cplusplus
}
#endif

#endif /* ODX_XFER_H */
