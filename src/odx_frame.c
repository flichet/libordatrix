/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_frame.h"

#include <string.h>

#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"

static uint32_t odx_compute_crc(odx_crc_profile_t profile, odx_crc_fn_t crc_fn, const void *data, size_t len) {
    if (crc_fn != NULL) { return crc_fn(profile, data, len); }
    return odx_crc_compute(profile, data, len);
}

static void odx_write_frame_crc(odx_crc_profile_t profile, odx_crc_fn_t crc_fn, const uint8_t *span_data,
                                size_t span_len, uint8_t *out_tail) {
    uint32_t crc = odx_compute_crc(profile, crc_fn, span_data, span_len);
    if (profile == ODX_CRC8_FAST) {
        out_tail[0] = (uint8_t)(crc & 0xFFU);
    } else if (profile == ODX_CRC16_K4) {
        odx_le_write_u16(out_tail, (uint16_t)(crc & 0xFFFFU));
    } else {
        odx_le_write_u32(out_tail, crc);
    }
}

static bool odx_verify_frame_crc(odx_crc_profile_t profile, odx_crc_fn_t crc_fn, const uint8_t *span_data,
                                 size_t span_len, const uint8_t *tail) {
    uint32_t expected = odx_compute_crc(profile, crc_fn, span_data, span_len);
    if (profile == ODX_CRC8_FAST) { return (uint8_t)(expected & 0xFFU) == tail[0]; }
    if (profile == ODX_CRC16_K4) { return (uint16_t)(expected & 0xFFFFU) == odx_le_read_u16(tail); }
    if ((profile == ODX_CRC32C) || (profile == ODX_CRC32_K6)) { return expected == odx_le_read_u32(tail); }
    return false;
}

uint16_t odx_channel_max_payload(odx_channel_mode_t mode) {
    if ((mode == ODX_CHANNEL_DGRAM) || (mode == ODX_CHANNEL_PIPE) || (mode == ODX_CHANNEL_UNIFIED)) {
        return ODX_DEFAULT_MAX_PAYLOAD;
    }
    return 0U;
}

uint16_t odx_channel_max_frame(odx_channel_mode_t mode) {
    if ((mode == ODX_CHANNEL_DGRAM) || (mode == ODX_CHANNEL_PIPE) || (mode == ODX_CHANNEL_UNIFIED)) {
        return ODX_DEFAULT_FRAME_SIZE;
    }
    return 0U;
}

uint16_t odx_channel_effective_max_frame(odx_channel_mode_t mode, uint16_t max_frame_size) {
    uint16_t def_cap = odx_channel_max_frame(mode);
    if (def_cap == 0U) { return 0U; }
    if (max_frame_size == 0U) { return def_cap; }
    if ((max_frame_size < ODX_MIN_FRAME_SIZE) || (max_frame_size > ODX_MAX_FRAME_SIZE)) { return 0U; }
    return max_frame_size;
}

uint8_t odx_hdr_compute_crc8(const uint8_t wire_prefix[ODX_HDR_SIZE - 1U]) {
    if (wire_prefix == NULL) { return 0U; }
    return odx_crc8_fast(wire_prefix, ODX_HDR_SIZE - 1U);
}

uint8_t odx_frame_overhead(odx_crc_profile_t profile) {
    uint8_t crc_sz = odx_crc_profile_size(profile);
    return (crc_sz > 0U) ? (uint8_t)(ODX_HDR_SIZE + crc_sz) : 0U;
}

uint32_t odx_hdr_total_frame_len(const odx_hdr_t *hdr) {
    if (hdr == NULL) { return 0U; }
    uint8_t overhead = odx_frame_overhead(odx_flags_get_crc_profile(hdr->flags));
    if (overhead == 0U) { return 0U; }
    return (uint32_t)overhead + (uint32_t)hdr->payload_len + (uint32_t)odx_hdr_addr_size(hdr->flags);
}

odx_status_t odx_hdr_encode(uint8_t out[ODX_HDR_SIZE], const odx_hdr_t *hdr) {
    if ((out == NULL) || (hdr == NULL)) { return ODX_ERR_INVALID_ARG; }
    odx_hdr_t local;
    memcpy(&local, hdr, sizeof(local));

    if (((local.flags & (uint16_t)((~(uint32_t)ODX_FLAG_WIRE_MASK) & 0xFFFFU)) != 0U) ||
        ((local.flags & ODX_FLAG_RESERVED_V1_MASK) != 0U)) {
        return ODX_ERR_BAD_VERSION;
    }
    if (local.payload_len > 0x0FFFU) { return ODX_ERR_MTU_EXCEEDED; }

    odx_le_write_u16(&out[0], local.magic);
    out[2] = local.proto_ver;
    out[3] = local.msg_type;
    odx_le_write_u16(&out[4], local.node_id);
    odx_le_write_u16(&out[6], local.schema_or_cmd);
    odx_le_write_u32(&out[8], local.boot_id);
    odx_le_write_u32(&out[12], local.seq_or_req_id);
    odx_le_write_u32(&out[16], local.tick_ms);
    uint32_t packed = ((uint32_t)local.flags & 0x0FFFU) | (((uint32_t)local.payload_len & 0x0FFFU) << 12U);
    out[20] = (uint8_t)(packed & 0xFFU);
    out[21] = (uint8_t)((packed >> 8U) & 0xFFU);
    out[22] = (uint8_t)((packed >> 16U) & 0xFFU);
    out[23] = odx_hdr_compute_crc8(out);
    return ODX_OK;
}

odx_status_t odx_hdr_decode(const uint8_t in[ODX_HDR_SIZE], odx_hdr_t *hdr) {
    if ((in == NULL) || (hdr == NULL)) { return ODX_ERR_INVALID_ARG; }
    if (in[23] != odx_hdr_compute_crc8(in)) { return ODX_ERR_BAD_CRC; }

    uint32_t packed = (uint32_t)in[20] | ((uint32_t)in[21] << 8U) | ((uint32_t)in[22] << 16U);
    odx_hdr_t local;
    local.magic = odx_le_read_u16(&in[0]);
    local.proto_ver = in[2];
    local.msg_type = in[3];
    local.node_id = odx_le_read_u16(&in[4]);
    local.schema_or_cmd = odx_le_read_u16(&in[6]);
    local.boot_id = odx_le_read_u32(&in[8]);
    local.seq_or_req_id = odx_le_read_u32(&in[12]);
    local.tick_ms = odx_le_read_u32(&in[16]);
    local.flags = (uint16_t)(packed & 0x0FFFU);
    local.payload_len = (uint16_t)((packed >> 12U) & 0x0FFFU);

    if ((local.flags & ODX_FLAG_RESERVED_V1_MASK) != 0U) { return ODX_ERR_BAD_VERSION; }

    memcpy(hdr, &local, sizeof(local));
    return ODX_OK;
}

static bool odx_frame_msg_type_allowed(odx_channel_mode_t mode, uint8_t msg_type) {
    if (mode == ODX_CHANNEL_DGRAM) { return odx_msg_type_is_dgram(msg_type); }
    if (mode == ODX_CHANNEL_PIPE) { return odx_msg_type_is_session(msg_type); }
    return odx_msg_type_is_valid(msg_type);
}

static odx_status_t odx_frame_check_limits(const odx_hdr_t *local, uint16_t eff_frame) {
    odx_crc_profile_t profile = odx_flags_get_crc_profile(local->flags);
    bool strict_hd6 = (local->flags & ODX_FLAG_STRICT_HD6) != 0U;
    uint8_t overhead = odx_frame_overhead(profile);
    uint16_t hd_limit = odx_crc_profile_max_frame(profile, strict_hd6);
    uint32_t total_len = (uint32_t)overhead + (uint32_t)local->payload_len + (uint32_t)odx_hdr_addr_size(local->flags);
    if ((overhead == 0U) || (hd_limit == 0U) || (total_len > (uint32_t)eff_frame) || (total_len > (uint32_t)hd_limit)) {
        return ODX_ERR_MTU_EXCEEDED;
    }
    return ODX_OK;
}

odx_status_t odx_frame_validate_header(const odx_hdr_t *hdr, odx_channel_mode_t mode, uint16_t max_frame_size) {
    if (hdr == NULL) { return ODX_ERR_INVALID_ARG; }
    uint16_t eff_frame = odx_channel_effective_max_frame(mode, max_frame_size);
    if (eff_frame == 0U) { return ODX_ERR_INVALID_ARG; }

    odx_hdr_t local;
    memcpy(&local, hdr, sizeof(local));

    if (local.magic != ODX_FRAME_MAGIC) { return ODX_ERR_BAD_MAGIC; }
    if ((local.proto_ver != ODX_PROTO_VERSION) ||
        ((local.flags & (uint16_t)((~(uint32_t)ODX_FLAG_WIRE_MASK) & 0xFFFFU)) != 0U) ||
        ((local.flags & ODX_FLAG_RESERVED_V1_MASK) != 0U)) {
        return ODX_ERR_BAD_VERSION;
    }
    if (!odx_frame_msg_type_allowed(mode, local.msg_type)) { return ODX_ERR_BAD_MSG_TYPE; }
    if (local.node_id == ODX_NODE_ID_ANY) { return ODX_ERR_BAD_NODE_ID; }
    if (local.boot_id == 0U) { return ODX_ERR_BAD_BOOT_ID; }
    return odx_frame_check_limits(&local, eff_frame);
}

static odx_status_t odx_frame_prepare_local(odx_channel_mode_t mode, uint16_t max_frame_size, const odx_hdr_t *hdr,
                                            uint16_t dst_node_id, uint16_t buf_cap, odx_hdr_t *out_local,
                                            uint16_t *out_total) {
    if (((hdr->flags & ODX_FLAG_ADDRESSED) != 0U) && (dst_node_id == 0U)) { return ODX_ERR_BAD_NODE_ID; }
    memcpy(out_local, hdr, sizeof(*out_local));
    if (dst_node_id != 0U) { out_local->flags |= ODX_FLAG_ADDRESSED; }
    odx_status_t st = odx_frame_validate_header(out_local, mode, max_frame_size);
    if (st != ODX_OK) { return st; }
    *out_total = (uint16_t)odx_hdr_total_frame_len(out_local);
    return (buf_cap < *out_total) ? ODX_ERR_BUFFER_TOO_SMALL : ODX_OK;
}

odx_status_t odx_frame_seal_addressed(odx_channel_mode_t mode, uint16_t max_frame_size, const odx_hdr_t *hdr,
                                      uint16_t dst_node_id, uint8_t *frame_buf, uint16_t buf_cap, uint16_t *out_len,
                                      odx_crc_fn_t crc_fn) {
    if ((hdr == NULL) || (frame_buf == NULL) || (out_len == NULL)) { return ODX_ERR_INVALID_ARG; }
    odx_hdr_t local;
    uint16_t total_len = 0U;
    odx_status_t st = odx_frame_prepare_local(mode, max_frame_size, hdr, dst_node_id, buf_cap, &local, &total_len);
    if (st != ODX_OK) { return st; }
    st = odx_hdr_encode(frame_buf, &local);
    if (st != ODX_OK) { return st; }

    size_t crc_span = (size_t)ODX_HDR_SIZE + (size_t)local.payload_len;
    if ((local.flags & ODX_FLAG_ADDRESSED) != 0U) {
        odx_le_write_u16(frame_buf + crc_span, dst_node_id);
        crc_span += ODX_ADDR_SIZE;
    }
    odx_write_frame_crc(odx_flags_get_crc_profile(local.flags), crc_fn, frame_buf, crc_span, frame_buf + crc_span);
    *out_len = total_len;
    return ODX_OK;
}

odx_status_t odx_frame_seal(odx_channel_mode_t mode, uint16_t max_frame_size, const odx_hdr_t *hdr, uint8_t *frame_buf,
                            uint16_t buf_cap, uint16_t *out_len, odx_crc_fn_t crc_fn) {
    return odx_frame_seal_addressed(mode, max_frame_size, hdr, 0U, frame_buf, buf_cap, out_len, crc_fn);
}

odx_status_t odx_frame_encode_addressed(odx_channel_mode_t mode, uint16_t max_frame_size, const odx_hdr_t *hdr,
                                        uint16_t dst_node_id, const uint8_t *payload, uint8_t *out_frame,
                                        uint16_t out_cap, uint16_t *out_len, odx_crc_fn_t crc_fn) {
    if ((hdr == NULL) || (out_frame == NULL) || (out_len == NULL)) { return ODX_ERR_INVALID_ARG; }
    if ((hdr->payload_len > 0U) && (payload == NULL)) { return ODX_ERR_INVALID_ARG; }
    odx_hdr_t local;
    uint16_t total_len = 0U;
    odx_status_t st = odx_frame_prepare_local(mode, max_frame_size, hdr, dst_node_id, out_cap, &local, &total_len);
    if (st != ODX_OK) { return st; }
    if (local.payload_len > 0U) { memcpy(out_frame + ODX_HDR_SIZE, payload, local.payload_len); }
    return odx_frame_seal_addressed(mode, max_frame_size, &local, dst_node_id, out_frame, out_cap, out_len, crc_fn);
}

odx_status_t odx_frame_encode(odx_channel_mode_t mode, uint16_t max_frame_size, const odx_hdr_t *hdr,
                              const uint8_t *payload, uint8_t *out_frame, uint16_t out_cap, uint16_t *out_len,
                              odx_crc_fn_t crc_fn) {
    return odx_frame_encode_addressed(mode, max_frame_size, hdr, 0U, payload, out_frame, out_cap, out_len, crc_fn);
}

static odx_status_t odx_frame_verify_tail(const uint8_t *frame, uint16_t frame_len, const odx_hdr_t *local,
                                          uint16_t *out_dst_id, odx_crc_fn_t crc_fn) {
    uint8_t addr_sz = odx_hdr_addr_size(local->flags);
    if (frame_len != (uint16_t)odx_hdr_total_frame_len(local)) { return ODX_ERR_BAD_LENGTH; }
    size_t crc_span = (size_t)ODX_HDR_SIZE + (size_t)local->payload_len + (size_t)addr_sz;
    if (!odx_verify_frame_crc(odx_flags_get_crc_profile(local->flags), crc_fn, frame, crc_span, frame + crc_span)) {
        return ODX_ERR_BAD_CRC;
    }
    *out_dst_id = 0U;
    if (addr_sz > 0U) {
        *out_dst_id = odx_le_read_u16(frame + ODX_HDR_SIZE + local->payload_len);
        if (*out_dst_id == 0U) { return ODX_ERR_BAD_NODE_ID; }
    }
    return ODX_OK;
}

static odx_status_t odx_frame_validate_bounds(odx_channel_mode_t mode, uint16_t max_frame_size, uint16_t frame_len,
                                              uint16_t *out_max) {
    uint16_t max_frame = odx_channel_effective_max_frame(mode, max_frame_size);
    if (max_frame == 0U) { return ODX_ERR_INVALID_ARG; }
    if (frame_len < (ODX_HDR_SIZE + 1U)) { return ODX_ERR_BAD_LENGTH; }
    if (frame_len > max_frame) { return ODX_ERR_MTU_EXCEEDED; }
    *out_max = max_frame;
    return ODX_OK;
}

odx_status_t odx_frame_validate_addressed(odx_channel_mode_t mode, uint16_t max_frame_size, const uint8_t *frame,
                                          uint16_t frame_len, odx_hdr_t *out_hdr, uint16_t *out_dst_node_id,
                                          const uint8_t **out_payload, odx_crc_fn_t crc_fn) {
    if ((frame == NULL) || (out_hdr == NULL)) { return ODX_ERR_INVALID_ARG; }
    uint16_t max_frame = 0U;
    odx_status_t st = odx_frame_validate_bounds(mode, max_frame_size, frame_len, &max_frame);
    if (st != ODX_OK) { return st; }

    odx_hdr_t local;
    st = odx_hdr_decode(frame, &local);
    if (st == ODX_OK) { st = odx_frame_validate_header(&local, mode, max_frame); }
    uint16_t dst_id = 0U;
    if (st == ODX_OK) { st = odx_frame_verify_tail(frame, frame_len, &local, &dst_id, crc_fn); }
    if (st != ODX_OK) { return st; }

    memcpy(out_hdr, &local, sizeof(local));
    if (out_dst_node_id != NULL) { *out_dst_node_id = dst_id; }
    if (out_payload != NULL) { *out_payload = (local.payload_len > 0U) ? (frame + ODX_HDR_SIZE) : NULL; }
    return ODX_OK;
}

odx_status_t odx_frame_validate(odx_channel_mode_t mode, uint16_t max_frame_size, const uint8_t *frame,
                                uint16_t frame_len, odx_hdr_t *out_hdr, const uint8_t **out_payload,
                                odx_crc_fn_t crc_fn) {
    return odx_frame_validate_addressed(mode, max_frame_size, frame, frame_len, out_hdr, NULL, out_payload, crc_fn);
}
