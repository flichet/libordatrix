/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_dgram.h"

#include <string.h>

#include "ordatrix/odx_endian.h"

ODX_STATIC_ASSERT(ODX_HOST_IS_LITTLE_ENDIAN, "odx_dgram_tx_push_struct requires little-endian host byte order");

static odx_hdr_t odx_dgram_make_hdr(const odx_dgram_tx_t *tx, uint8_t msg_type, uint16_t flags, uint32_t tick_ms,
                                    uint16_t schema_id, uint16_t payload_len) {
    odx_hdr_t hdr;
    hdr.magic = ODX_FRAME_MAGIC;
    hdr.proto_ver = ODX_PROTO_VERSION;
    hdr.msg_type = msg_type;
    hdr.node_id = tx->cfg.node_id;
    uint16_t full_flags = odx_flags_with_crc_profile(flags, tx->crc_profile);
    if (tx->strict_hd6) { full_flags |= ODX_FLAG_STRICT_HD6; }
    if (tx->dst_node_id != 0U) { full_flags |= ODX_FLAG_ADDRESSED; }
    hdr.flags = full_flags;
    hdr.boot_id = tx->cfg.boot_id;
    hdr.seq_or_req_id = tx->seq_num;
    hdr.tick_ms = tick_ms;
    hdr.schema_or_cmd = schema_id;
    hdr.payload_len = payload_len;
    return hdr;
}

static odx_status_t odx_dgram_send_encoded(odx_dgram_tx_t *tx, const odx_hdr_t *hdr) {
    uint16_t sealed_len = 0U;
    odx_status_t st =
        odx_frame_seal_addressed(ODX_CHANNEL_DGRAM, tx->effective_max_frame, hdr, tx->dst_node_id, tx->cfg.tx_buf,
                                 tx->cfg.tx_buf_cap, &sealed_len, odx_dgram_io_crc_fn(tx->cfg.io));
    if (st != ODX_OK) { return st; }

    int32_t sent = tx->cfg.io->send_dgram(tx->cfg.io_ctx, tx->cfg.tx_buf, sealed_len);
    if (sent < 0) { return (odx_status_t)sent; }
    if (sent != (int32_t)sealed_len) { return ODX_ERR_IO; }
    tx->seq_num++;
    tx->frames_sent++;
    return ODX_OK;
}

static odx_status_t odx_dgram_send_fragmented(odx_dgram_tx_t *tx, uint16_t schema_id, uint32_t tick_ms,
                                              const uint8_t *data, uint16_t rec_size) {
    uint16_t max_data = tx->effective_frag_max_data;
    uint16_t part_total = (uint16_t)(((uint32_t)rec_size + (uint32_t)max_data - 1U) / (uint32_t)max_data);
    if ((part_total == 0U) || (part_total > ODX_DGRAM_MAX_FRAG_PARTS)) { return ODX_ERR_MTU_EXCEEDED; }

    uint32_t group_id = ++tx->frag_group_id;
    uint32_t offset = 0U;

    for (uint16_t part_idx = 0U; part_idx < part_total; ++part_idx) {
        uint16_t remaining = (uint16_t)((uint32_t)rec_size - offset);
        uint16_t chunk_len = (remaining > max_data) ? max_data : remaining;
        uint16_t payload_len = (uint16_t)(ODX_DGRAM_FRAG_HDR_SIZE + chunk_len);

        uint8_t *payload = tx->cfg.tx_buf + ODX_HDR_SIZE;
        odx_le_write_u32(&payload[0], group_id);
        odx_le_write_u16(&payload[4], rec_size);
        odx_le_write_u16(&payload[6], part_idx);
        odx_le_write_u16(&payload[8], part_total);
        odx_le_write_u16(&payload[10], tx->cfg.ttl_ms);
        memcpy(&payload[ODX_DGRAM_FRAG_HDR_SIZE], data + offset, chunk_len);

        odx_hdr_t hdr =
            odx_dgram_make_hdr(tx, ODX_MSG_TELEMETRY_FRAG, ODX_FLAG_FRAGMENTED, tick_ms, schema_id, payload_len);
        odx_status_t st = odx_dgram_send_encoded(tx, &hdr);
        if (st != ODX_OK) { return st; }
        offset += chunk_len;
    }

    tx->records_sent++;
    return ODX_OK;
}

static void odx_dgram_tx_apply_limits(odx_dgram_tx_t *tx, uint16_t effective, odx_crc_profile_t profile,
                                      bool strict_hd6) {
    uint8_t crc_sz = odx_crc_profile_size(profile);
    uint16_t overhead =
        (uint16_t)((uint16_t)odx_frame_overhead(profile) + ((tx->dst_node_id != 0U) ? (uint16_t)ODX_ADDR_SIZE : 0U));
    tx->crc_profile = profile;
    tx->strict_hd6 = strict_hd6;
    tx->crc_size = crc_sz;
    tx->effective_max_frame = effective;
    tx->effective_max_payload = (effective > overhead) ? (uint16_t)(effective - overhead) : 0U;
    uint16_t batch_min = (uint16_t)(ODX_DGRAM_BATCH_HDR_SIZE + ODX_DGRAM_BATCH_REC_HDR_SIZE);
    tx->effective_batch_max_rec =
        (tx->effective_max_payload > batch_min) ? (uint16_t)(tx->effective_max_payload - batch_min) : 0U;
    tx->effective_frag_max_data = (tx->effective_max_payload > ODX_DGRAM_FRAG_HDR_SIZE)
                                      ? (uint16_t)(tx->effective_max_payload - ODX_DGRAM_FRAG_HDR_SIZE)
                                      : 0U;
}

void odx_dgram_tx_set_dst_node_id(odx_dgram_tx_t *tx, uint16_t dst_node_id) {
    if (tx == NULL) { return; }
    if ((tx->pending_rec_count > 0U) && (tx->dst_node_id != dst_node_id)) { (void)odx_dgram_flush(tx); }
    tx->dst_node_id = dst_node_id;
    odx_dgram_tx_apply_limits(tx, tx->effective_max_frame, tx->crc_profile, tx->strict_hd6);
}

uint16_t odx_dgram_tx_get_dst_node_id(const odx_dgram_tx_t *tx) { return (tx != NULL) ? tx->dst_node_id : 0U; }

odx_status_t odx_dgram_tx_init(odx_dgram_tx_t *tx, const odx_dgram_tx_cfg_t *cfg) {
    if ((tx == NULL) || (cfg == NULL) || (cfg->io == NULL) || (cfg->io->send_dgram == NULL) || (cfg->tx_buf == NULL)) {
        return ODX_ERR_INVALID_ARG;
    }
    uint16_t effective = odx_channel_effective_max_frame(ODX_CHANNEL_DGRAM, cfg->max_frame_size);
    if (effective == 0U) { return ODX_ERR_INVALID_ARG; }
    if (cfg->tx_buf_cap < effective) { return ODX_ERR_BUFFER_TOO_SMALL; }
    if (cfg->node_id == ODX_NODE_ID_ANY) { return ODX_ERR_BAD_NODE_ID; }
    if (cfg->boot_id == 0U) { return ODX_ERR_BAD_BOOT_ID; }

    memset(tx, 0, sizeof(*tx));
    tx->cfg = *cfg;
    odx_dgram_tx_apply_limits(tx, effective, ODX_CRC32C, false);
    return ODX_OK;
}

static odx_status_t odx_dgram_resolve_mtu(const odx_dgram_tx_t *tx, uint16_t max_frame_size, odx_crc_profile_t profile,
                                          bool strict_hd6, uint16_t *out_target) {
    uint8_t crc_sz = odx_crc_profile_size(profile);
    uint16_t hd_limit = odx_crc_profile_max_frame(profile, strict_hd6);
    if ((crc_sz == 0U) || (hd_limit < ODX_MIN_FRAME_SIZE)) { return ODX_ERR_INVALID_ARG; }
    uint16_t target = (max_frame_size == 0U) ? tx->effective_max_frame : max_frame_size;
    if ((target < ODX_MIN_FRAME_SIZE) || (target > ODX_MAX_FRAME_SIZE)) { return ODX_ERR_INVALID_ARG; }
    if (target > hd_limit) { target = hd_limit; }
    if (target > tx->cfg.tx_buf_cap) { return ODX_ERR_BUFFER_TOO_SMALL; }
    *out_target = target;
    return ODX_OK;
}

odx_status_t odx_dgram_tx_configure_mtu(odx_dgram_tx_t *tx, uint16_t max_frame_size, odx_crc_profile_t profile,
                                        bool strict_hd6) {
    if (tx == NULL) { return ODX_ERR_INVALID_ARG; }
    uint16_t target = 0U;
    odx_status_t st = odx_dgram_resolve_mtu(tx, max_frame_size, profile, strict_hd6, &target);
    if (st != ODX_OK) { return st; }
    if (tx->pending_rec_count > 0U) {
        st = odx_dgram_flush(tx);
        if (st != ODX_OK) { return st; }
    }
    odx_dgram_tx_apply_limits(tx, target, profile, strict_hd6);
    return ODX_OK;
}

odx_status_t odx_dgram_flush(odx_dgram_tx_t *tx) {
    if (tx == NULL) { return ODX_ERR_INVALID_ARG; }
    if (tx->pending_rec_count == 0U) { return ODX_OK; }

    uint8_t *payload = tx->cfg.tx_buf + ODX_HDR_SIZE;
    odx_le_write_u16(&payload[0], tx->pending_rec_size);
    odx_le_write_u16(&payload[2], tx->pending_rec_count);
    odx_le_write_u16(&payload[4], tx->cfg.ttl_ms);
    odx_le_write_u16(&payload[6], 0U);

    odx_hdr_t hdr = odx_dgram_make_hdr(tx, ODX_MSG_TELEMETRY_BATCH, ODX_FLAG_NONE, tx->batch_last_tick_ms,
                                       tx->pending_schema_id, tx->pending_payload_len);
    uint16_t sent_recs = tx->pending_rec_count;

    odx_status_t st = odx_dgram_send_encoded(tx, &hdr);
    if (st != ODX_OK) { return st; }

    tx->records_sent += sent_recs;
    tx->pending_schema_id = 0U;
    tx->pending_rec_size = 0U;
    tx->pending_rec_count = 0U;
    tx->pending_payload_len = 0U;
    return ODX_OK;
}

static odx_status_t odx_dgram_flush_if_full(odx_dgram_tx_t *tx, uint16_t schema_id, uint16_t rec_size) {
    if (tx->pending_rec_count == 0U) { return ODX_OK; }
    uint32_t needed = (uint32_t)tx->pending_payload_len + ODX_DGRAM_BATCH_REC_HDR_SIZE + rec_size;
    bool mismatch = (tx->pending_schema_id != schema_id) || (tx->pending_rec_size != rec_size);
    if (mismatch || (needed > tx->effective_max_payload)) { return odx_dgram_flush(tx); }
    return ODX_OK;
}

odx_status_t odx_dgram_push_record(odx_dgram_tx_t *tx, uint16_t schema_id, uint32_t tick_ms, const uint8_t *data,
                                   uint16_t rec_size) {
    if ((tx == NULL) || (data == NULL) || (rec_size == 0U) || (tx->cfg.tx_buf == NULL) ||
        (tx->effective_frag_max_data == 0U)) {
        return ODX_ERR_INVALID_ARG;
    }
    odx_status_t st = odx_dgram_flush_if_full(tx, schema_id, rec_size);
    if (st != ODX_OK) { return st; }
    if (rec_size > tx->effective_batch_max_rec) {
        return odx_dgram_send_fragmented(tx, schema_id, tick_ms, data, rec_size);
    }
    if (tx->pending_rec_count == 0U) {
        tx->pending_schema_id = schema_id;
        tx->pending_rec_size = rec_size;
        tx->pending_payload_len = ODX_DGRAM_BATCH_HDR_SIZE;
        tx->batch_start_ms = odx_dgram_io_now_ms(tx->cfg.io, tx->cfg.io_ctx);
    }

    uint8_t *slot = tx->cfg.tx_buf + ODX_HDR_SIZE + tx->pending_payload_len;
    odx_le_write_u32(slot, tick_ms);
    memcpy(slot + ODX_DGRAM_BATCH_REC_HDR_SIZE, data, rec_size);
    tx->pending_payload_len = (uint16_t)(tx->pending_payload_len + ODX_DGRAM_BATCH_REC_HDR_SIZE + rec_size);
    tx->pending_rec_count++;
    tx->batch_last_tick_ms = tick_ms;

    if ((uint32_t)tx->pending_payload_len + ODX_DGRAM_BATCH_REC_HDR_SIZE + rec_size > tx->effective_max_payload) {
        return odx_dgram_flush(tx);
    }
    return ODX_OK;
}

static odx_status_t odx_dgram_check_field_finite(const odx_field_desc_t *f, const uint8_t *bytes) {
    if ((f->type == (uint8_t)ODX_FIELD_F32) && !odx_is_finite_f32_bits(odx_le_read_u32(bytes + f->offset))) {
        return ODX_ERR_NOT_FINITE;
    }
    if ((f->type == (uint8_t)ODX_FIELD_F64) && !odx_is_finite_f64_bits(odx_le_read_u64(bytes + f->offset))) {
        return ODX_ERR_NOT_FINITE;
    }
    return ODX_OK;
}

static odx_status_t odx_dgram_validate_struct_fields(const odx_schema_desc_t *schema, const uint8_t *bytes) {
    uint32_t expected_off = 0U;
    for (uint16_t i = 0U; i < schema->field_count; ++i) {
        const odx_field_desc_t *f = &schema->fields[i];
        if ((uint32_t)f->offset != expected_off) { return ODX_ERR_SCHEMA_INVALID; }
        odx_status_t st = odx_dgram_check_field_finite(f, bytes);
        if (st != ODX_OK) { return st; }
        expected_off += (uint32_t)f->size;
    }
    return (expected_off == (uint32_t)schema->rec_size) ? ODX_OK : ODX_ERR_SCHEMA_INVALID;
}

odx_status_t odx_dgram_tx_push_struct(odx_dgram_tx_t *tx, uint32_t tick_ms, const odx_schema_desc_t *schema,
                                      const void *record, size_t record_size) {
    if ((tx == NULL) || (schema == NULL) || (record == NULL)) { return ODX_ERR_INVALID_ARG; }
    odx_status_t st = odx_schema_validate(schema);
    if (st != ODX_OK) { return st; }
    if (schema->schema_id == 0U) { return ODX_ERR_SCHEMA_INVALID; }
    if (record_size != (size_t)schema->rec_size) { return ODX_ERR_BAD_LENGTH; }
    const uint8_t *bytes = (const uint8_t *)record;
    st = odx_dgram_validate_struct_fields(schema, bytes);
    if (st != ODX_OK) { return st; }
    return odx_dgram_push_record(tx, schema->schema_id, tick_ms, bytes, schema->rec_size);
}

odx_status_t odx_dgram_tx_poll(odx_dgram_tx_t *tx, uint32_t now_ms) {
    if (tx == NULL) { return ODX_ERR_INVALID_ARG; }
    if ((tx->pending_rec_count > 0U) && (tx->cfg.flush_interval_ms > 0U)) {
        uint32_t elapsed = now_ms - tx->batch_start_ms;
        if (elapsed >= tx->cfg.flush_interval_ms) { return odx_dgram_flush(tx); }
    }
    return ODX_OK;
}

odx_status_t odx_dgram_stream_init(odx_dgram_stream_t *stream, const odx_dgram_tx_cfg_t *tx_cfg,
                                   const odx_dgram_rx_cfg_t *rx_cfg) {
    if (stream == NULL) { return ODX_ERR_INVALID_ARG; }
    odx_status_t st = odx_dgram_tx_init(&stream->tx, tx_cfg);
    if (st != ODX_OK) { return st; }
    return odx_dgram_rx_init(&stream->rx, rx_cfg);
}
