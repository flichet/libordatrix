/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_callbacks.h
 * @brief Application callback dispatch table invoked after header HEC and trailer CRC verification.
 */
#ifndef ODX_CALLBACKS_H
#define ODX_CALLBACKS_H

#include <stdint.h>

#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Upper application contract invoked only after Zero-Trust header HEC and trailer CRC
 * validation.
 *
 * For `on_schema_read`, `*out_len` contains the capacity of `out` on entry and must be updated
 * with the actual encoded manifest size on return.
 */
typedef struct {
    void (*on_telemetry)(void *app_ctx, const odx_hdr_t *hdr, const uint8_t *rec,
                         uint16_t rec_sz); /**< Unpacked telemetry record arrival callback. */
    odx_status_t (*on_schema_read)(void *app_ctx, uint16_t schema_id, uint8_t *out,
                                   uint16_t *out_len); /**< Schema request handler supplying CBOR manifest. */
    odx_status_t (*on_cmd_prepare)(void *app_ctx, uint16_t cmd_id, const uint8_t *payload,
                                   uint16_t len);                  /**< Two-phase SBO prepare stage handler. */
    odx_status_t (*on_cmd_commit)(void *app_ctx, uint16_t cmd_id); /**< Two-phase SBO commit execution handler. */
    odx_status_t (*on_blob_chunk)(void *app_ctx, uint32_t offset, const uint8_t *data,
                                  uint16_t len); /**< Streaming inbound BLOB data chunk handler. */

    /* Optional extended lifecycle callbacks */
    void (*on_schema_resp)(void *app_ctx, const odx_hdr_t *hdr, const uint8_t *payload,
                           uint16_t len); /**< Inbound schema response payload handler. */
    odx_status_t (*on_cmd_exec)(void *app_ctx, uint16_t cmd_id, const uint8_t *payload,
                                uint16_t len);             /**< Immediate command execution handler (`CMD_EXEC`). */
    void (*on_cmd_cancel)(void *app_ctx, uint16_t cmd_id); /**< Two-phase SBO cancellation notification. */
    odx_status_t (*on_blob_start)(void *app_ctx, uint16_t blob_type, uint32_t total_size,
                                  uint32_t expected_crc); /**< Inbound BLOB stream open handler. */
    odx_status_t (*on_blob_finish)(void *app_ctx, uint16_t blob_type, uint32_t total_size,
                                   uint32_t actual_crc); /**< Inbound BLOB stream CRC-verified completion handler. */
    void (*on_blob_abort)(void *app_ctx, uint16_t blob_type,
                          odx_status_t reason); /**< Inbound BLOB stream abort notification. */
    void (*on_response)(void *app_ctx, const odx_hdr_t *hdr, const uint8_t *payload,
                        uint16_t len); /**< Client response/ACK/NACK routing callback. */
    void (*on_peer_reboot)(void *app_ctx, uint16_t node_id, uint32_t old_boot_id,
                           uint32_t new_boot_id); /**< Peer `boot_id` change notification. */
    void (*on_comm_error)(void *app_ctx, odx_status_t err,
                          const odx_hdr_t *hdr); /**< Frame/CRC/protocol validation error notification. */
    odx_status_t (*on_buf_single)(void *app_ctx, const odx_hdr_t *hdr, const uint8_t *data,
                                  uint16_t len); /**< Single-frame buffer (`ODX_MSG_BUF_SINGLE`) arrival handler. */
} odx_app_callbacks_t;

#ifdef __cplusplus
}
#endif

#endif /* ODX_CALLBACKS_H */
