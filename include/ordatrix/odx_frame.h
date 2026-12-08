/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_frame.h
 * @brief Ordatrix 24-byte wire frame header, channel limits, and CRC envelope codecs.
 */
#ifndef ODX_FRAME_H
#define ODX_FRAME_H

#include <stddef.h>
#include <stdint.h>

#include "ordatrix/odx_types.h"
#include "ordatrix/odx_version.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Logical unpacked representation of the 24-byte Ordatrix wire header. */
typedef struct {
    uint16_t magic;         /**< Wire frame magic marker (`ODX_FRAME_MAGIC = 0x584F`). */
    uint8_t proto_ver;      /**< Wire protocol version (`ODX_PROTO_VERSION = 1`). */
    uint8_t msg_type;       /**< Wire message discriminator (`ODX_MSG_*`). */
    uint16_t node_id;       /**< Originating sender node identifier (`0..65534`). */
    uint16_t flags;         /**< Packed 12-bit frame flags (`ODX_FLAG_*` and CRC profile). */
    uint32_t boot_id;       /**< Sender non-zero session/boot epoch identifier. */
    uint32_t seq_or_req_id; /**< Datagram sequence number or reliable request ID. */
    uint32_t tick_ms;       /**< Sender monotonic timestamp (ms). */
    uint16_t schema_or_cmd; /**< Schema ID, command ID, BLOB type, or stream ID. */
    uint16_t payload_len;   /**< Payload byte length in `[0 .. 4071]` before optional `dst_node_id`/CRC. */
} odx_hdr_t;

ODX_STATIC_ASSERT(sizeof(odx_hdr_t) == ODX_HDR_SIZE, "odx_hdr_t must be exactly 24 bytes");
ODX_STATIC_ASSERT((sizeof(odx_hdr_t) % 4U) == 0U, "odx_hdr_t size must be a multiple of 4 bytes");
ODX_STATIC_ASSERT(offsetof(odx_hdr_t, magic) == 0U, "magic offset must be 0");
ODX_STATIC_ASSERT(offsetof(odx_hdr_t, proto_ver) == 2U, "proto_ver offset must be 2");
ODX_STATIC_ASSERT(offsetof(odx_hdr_t, msg_type) == 3U, "msg_type offset must be 3");
ODX_STATIC_ASSERT(offsetof(odx_hdr_t, node_id) == 4U, "node_id offset must be 4");
ODX_STATIC_ASSERT(offsetof(odx_hdr_t, boot_id) == 8U, "boot_id offset must be 8");
ODX_STATIC_ASSERT(offsetof(odx_hdr_t, seq_or_req_id) == 12U, "seq_or_req_id offset must be 12");
ODX_STATIC_ASSERT(offsetof(odx_hdr_t, tick_ms) == 16U, "tick_ms offset must be 16");
ODX_STATIC_ASSERT(ODX_MAX_FRAME_SIZE <= 4096U, "ODX_MAX_FRAME_SIZE must fit 12-bit payload_len");
ODX_STATIC_ASSERT(ODX_MIN_FRAME_SIZE > ODX_ENVELOPE_OVERHEAD, "ODX_MIN_FRAME_SIZE must exceed envelope overhead");
ODX_STATIC_ASSERT((ODX_DEFAULT_FRAME_SIZE >= ODX_MIN_FRAME_SIZE) && (ODX_DEFAULT_FRAME_SIZE <= ODX_MAX_FRAME_SIZE),
                  "ODX_DEFAULT_FRAME_SIZE must be in [ODX_MIN_FRAME_SIZE..ODX_MAX_FRAME_SIZE]");
ODX_STATIC_ASSERT((ODX_HDR_SIZE + ODX_DEFAULT_MAX_PAYLOAD + ODX_CRC_SIZE) == ODX_DEFAULT_FRAME_SIZE,
                  "Default max payload plus envelope must equal ODX_DEFAULT_FRAME_SIZE");

/** @brief Channel framing mode governing permitted message types and MTU ceiling. */
typedef enum { ODX_CHANNEL_DGRAM = 1, ODX_CHANNEL_PIPE = 2, ODX_CHANNEL_UNIFIED = 3 } odx_channel_mode_t;

/** @brief Custom multi-profile CRC callback compatible with `odx_dgram_io_t` and `odx_pipe_io_t`.
 */
typedef uint32_t (*odx_crc_fn_t)(odx_crc_profile_t profile, const void *data, size_t len);

/** @brief Return the default maximum payload size in bytes for `mode`. */
uint16_t odx_channel_max_payload(odx_channel_mode_t mode);
/** @brief Return the default maximum frame size in bytes for `mode`. */
uint16_t odx_channel_max_frame(odx_channel_mode_t mode);
/** @brief Resolve the effective maximum frame size for `mode`, validating `max_frame_size` (0 =
 * default). */
uint16_t odx_channel_effective_max_frame(odx_channel_mode_t mode, uint16_t max_frame_size);

/** @brief Compute Koopman `0xA6` header error check (`hdr_crc8`) over wire bytes `0..22`. */
uint8_t odx_hdr_compute_crc8(const uint8_t wire_prefix[ODX_HDR_SIZE - 1U]);

/** @brief Serialize `hdr` into 24 Little-Endian wire bytes with trailing `hdr_crc8`. */
odx_status_t odx_hdr_encode(uint8_t out[ODX_HDR_SIZE], const odx_hdr_t *hdr);
/** @brief Deserialize 24 Little-Endian wire bytes into `hdr`, verifying `hdr_crc8` and reserved
 * flags. */
odx_status_t odx_hdr_decode(const uint8_t in[ODX_HDR_SIZE], odx_hdr_t *hdr);

/** @brief Return trailing addressing byte count (`2` when `ODX_FLAG_ADDRESSED` is set, else `0`).
 */
static inline uint8_t odx_hdr_addr_size(uint16_t flags) {
    return ((flags & ODX_FLAG_ADDRESSED) != 0U) ? ODX_CAST_(uint8_t, ODX_ADDR_SIZE) : 0U;
}

/** @brief Return fixed wire overhead bytes (`24B hdr + CRC tail`) for `profile`, or `0` if invalid.
 */
uint8_t odx_frame_overhead(odx_crc_profile_t profile);
/** @brief Compute total wire frame byte length for `hdr` (24 B header + payload + optional 2 B
 * `dst_node_id` + CRC tail). */
uint32_t odx_hdr_total_frame_len(const odx_hdr_t *hdr);

/** @brief Validate magic, protocol version, flags, message type, and payload length of `hdr` before
 * trusting fields. */
odx_status_t odx_frame_validate_header(const odx_hdr_t *hdr, odx_channel_mode_t mode, uint16_t max_frame_size);

/** @brief Encode header, optional `dst_node_id`, and trailing CRC onto a pre-populated frame
 * buffer. */
odx_status_t odx_frame_seal_addressed(odx_channel_mode_t mode, uint16_t max_frame_size, const odx_hdr_t *hdr,
                                      uint16_t dst_node_id, uint8_t *frame_buf, uint16_t buf_cap, uint16_t *out_len,
                                      odx_crc_fn_t crc_fn);

/** @brief Encode header and trailing CRC onto a frame whose payload is already at
 * `frame_buf + ODX_HDR_SIZE`. */
odx_status_t odx_frame_seal(odx_channel_mode_t mode, uint16_t max_frame_size, const odx_hdr_t *hdr, uint8_t *frame_buf,
                            uint16_t buf_cap, uint16_t *out_len, odx_crc_fn_t crc_fn);

/** @brief Encode a complete wire frame with optional `dst_node_id` (`0` = unaddressed) into
 * `out_frame`. */
odx_status_t odx_frame_encode_addressed(odx_channel_mode_t mode, uint16_t max_frame_size, const odx_hdr_t *hdr,
                                        uint16_t dst_node_id, const uint8_t *payload, uint8_t *out_frame,
                                        uint16_t out_cap, uint16_t *out_len, odx_crc_fn_t crc_fn);

/** @brief Encode a complete wire frame (`24B hdr + payload + CRC`) into `out_frame`. */
odx_status_t odx_frame_encode(odx_channel_mode_t mode, uint16_t max_frame_size, const odx_hdr_t *hdr,
                              const uint8_t *payload, uint8_t *out_frame, uint16_t out_cap, uint16_t *out_len,
                              odx_crc_fn_t crc_fn);

/** @brief Verify wire frame header, length, CRC, and optional `dst_node_id` (`*out_dst_node_id = 0`
 * when unaddressed). */
odx_status_t odx_frame_validate_addressed(odx_channel_mode_t mode, uint16_t max_frame_size, const uint8_t *frame,
                                          uint16_t frame_len, odx_hdr_t *out_hdr, uint16_t *out_dst_node_id,
                                          const uint8_t **out_payload, odx_crc_fn_t crc_fn);

/** @brief Verify wire frame header (`hdr_crc8`), exact length, and trailing CRC before exposing
 * payload. */
odx_status_t odx_frame_validate(odx_channel_mode_t mode, uint16_t max_frame_size, const uint8_t *frame,
                                uint16_t frame_len, odx_hdr_t *out_hdr, const uint8_t **out_payload,
                                odx_crc_fn_t crc_fn);

#ifdef __cplusplus
}
#endif

#endif /* ODX_FRAME_H */
