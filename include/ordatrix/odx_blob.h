/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_blob.h
 * @brief Chunked binary object (BLOB) transfer API over an active Ordatrix session.
 */
#ifndef ODX_BLOB_H
#define ODX_BLOB_H

#include <stdbool.h>
#include <stdint.h>

#include "ordatrix/odx_session.h"
#include "ordatrix/odx_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/// @brief Payload size in bytes for `ODX_MSG_BLOB_START`.
#define ODX_BLOB_START_HDR_SIZE 8U
/// @brief Header overhead in bytes for `ODX_MSG_BLOB_CHUNK`.
#define ODX_BLOB_CHUNK_HDR_SIZE 8U
/// @brief Payload size in bytes for `ODX_MSG_BLOB_FINISH`.
#define ODX_BLOB_FINISH_HDR_SIZE 8U
/// @brief Payload size in bytes for `ODX_MSG_BLOB_ABORT`.
#define ODX_BLOB_ABORT_HDR_SIZE 4U
/// @brief Default raw data bytes carried by one `ODX_MSG_BLOB_CHUNK` at `ODX_DEFAULT_FRAME_SIZE`
/// with 4-byte CRC (runtime capacity up to `effective_max_payload - ODX_BLOB_CHUNK_HDR_SIZE`).
#define ODX_BLOB_MAX_CHUNK_DATA (ODX_DEFAULT_MAX_PAYLOAD - ODX_BLOB_CHUNK_HDR_SIZE)

ODX_STATIC_ASSERT(ODX_BLOB_MAX_CHUNK_DATA == (ODX_DEFAULT_MAX_PAYLOAD - ODX_BLOB_CHUNK_HDR_SIZE),
                  "ODX_BLOB_MAX_CHUNK_DATA must equal default payload minus chunk header");
ODX_STATIC_ASSERT((ODX_MIN_FRAME_SIZE - ODX_ENVELOPE_OVERHEAD) > ODX_BLOB_CHUNK_HDR_SIZE,
                  "Min frame payload must exceed BLOB chunk header");

/** @brief Incremental state tracker for sending a contiguous BLOB over `odx_session_t`. */
typedef struct {
    odx_session_t *sess; /**< Bound session used to transmit BLOB control/chunk frames. */
    uint16_t blob_type;  /**< Logical BLOB transfer type or target sink ID. */
    const uint8_t *data; /**< Caller-owned immutable payload buffer. */
    uint32_t total_size; /**< Total payload length in bytes. */
    uint32_t total_crc;  /**< Precomputed Castagnoli CRC-32C of `data`. */
    uint32_t offset;     /**< Byte offset of the next chunk to transmit. */
    uint16_t chunk_size; /**< Effective per-chunk data capacity in bytes. */
    bool finished;       /**< True once `ODX_MSG_BLOB_FINISH` has been sent. */
} odx_blob_tx_t;

/** @brief Send an `ODX_MSG_BLOB_START` control frame announcing size and CRC-32C. */
odx_status_t odx_session_send_blob_start(odx_session_t *sess, uint16_t blob_type, uint32_t total_size,
                                         uint32_t expected_crc, uint32_t *out_req_id);

/** @brief Send an `ODX_MSG_BLOB_CHUNK` frame carrying chunk bytes at `offset`. */
odx_status_t odx_session_send_blob_chunk(odx_session_t *sess, uint16_t blob_type, uint32_t offset, const uint8_t *data,
                                         uint16_t len, uint32_t *out_req_id);

/** @brief Send an `ODX_MSG_BLOB_FINISH` frame committing the completed BLOB transfer. */
odx_status_t odx_session_send_blob_finish(odx_session_t *sess, uint16_t blob_type, uint32_t total_size,
                                          uint32_t expected_crc, uint32_t *out_req_id);

/** @brief Send an `ODX_MSG_BLOB_ABORT` frame terminating an active BLOB transfer. */
odx_status_t odx_session_send_blob_abort(odx_session_t *sess, uint16_t blob_type, odx_status_t reason,
                                         uint32_t *out_req_id);

/** @brief Initialize an incremental `odx_blob_tx_t` transfer context (`chunk_size == 0` selects max
 * chunk) and compute total CRC-32C. */
odx_status_t odx_blob_tx_init(odx_blob_tx_t *tx, odx_session_t *sess, uint16_t blob_type, const uint8_t *data,
                              uint32_t total_size, uint16_t chunk_size);

/** @brief Transmit the `ODX_MSG_BLOB_START` header for `tx`. */
odx_status_t odx_blob_tx_send_start(odx_blob_tx_t *tx, uint32_t *out_req_id);
/** @brief Transmit the next data chunk for `tx` (`ODX_OK` when queued, `ODX_ERR_BLOB_STATE` if
 * complete). */
odx_status_t odx_blob_tx_send_next_chunk(odx_blob_tx_t *tx, uint32_t *out_req_id);
/** @brief Transmit `ODX_MSG_BLOB_FINISH` once all chunks of `tx` have been queued. */
odx_status_t odx_blob_tx_send_finish(odx_blob_tx_t *tx, uint32_t *out_req_id);

#ifdef __cplusplus
}
#endif

#endif /* ODX_BLOB_H */
