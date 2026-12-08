/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_blob.h"

#include <string.h>

#include "odx_session_internal.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"

static uint32_t odx_blob_next_req_id(odx_session_t *sess) { return odx_session_alloc_req_id(sess); }

odx_status_t odx_session_send_blob_start(odx_session_t *sess, uint16_t blob_type, uint32_t total_size,
                                         uint32_t expected_crc, uint32_t *out_req_id) {
    if ((sess == NULL) || (total_size == 0U)) { return ODX_ERR_INVALID_ARG; }
    uint8_t buf[ODX_BLOB_START_HDR_SIZE];
    odx_le_write_u32(&buf[0], total_size);
    odx_le_write_u32(&buf[4], expected_crc);
    uint32_t req = odx_blob_next_req_id(sess);
    odx_status_t st = odx_session_send_frame(sess, ODX_MSG_BLOB_START, ODX_FLAG_NONE, req, odx_session_current_ms(sess),
                                             blob_type, buf, (uint16_t)sizeof(buf));
    if ((st == ODX_OK) && (out_req_id != NULL)) { *out_req_id = req; }
    return st;
}

odx_status_t odx_session_send_blob_chunk(odx_session_t *sess, uint16_t blob_type, uint32_t offset, const uint8_t *data,
                                         uint16_t len, uint32_t *out_req_id) {
    if ((sess == NULL) || (data == NULL) || (len == 0U) || (sess->effective_max_payload <= ODX_BLOB_CHUNK_HDR_SIZE) ||
        (sess->effective_max_payload > ODX_MAX_PAYLOAD_1B_CRC)) {
        return ODX_ERR_INVALID_ARG;
    }
    uint16_t max_chunk = (uint16_t)(sess->effective_max_payload - ODX_BLOB_CHUNK_HDR_SIZE);
    if (len > max_chunk) { return ODX_ERR_MTU_EXCEEDED; }
    uint32_t req = odx_blob_next_req_id(sess);
    uint16_t total_len = (uint16_t)(ODX_BLOB_CHUNK_HDR_SIZE + len);
    odx_hdr_t hdr;
    uint8_t *payload = NULL;
    uint16_t frame_len = 0U;
    const odx_session_hdr_spec_t spec = {ODX_MSG_BLOB_CHUNK, ODX_FLAG_NONE, req,        odx_session_current_ms(sess),
                                         blob_type,          total_len,     ODX_CRC32C, false};
    odx_status_t st = odx_session_tx_begin(sess, &hdr, &spec, &payload, &frame_len);
    if (st != ODX_OK) { return st; }
    odx_le_write_u32(&payload[0], offset);
    odx_le_write_u16(&payload[4], len);
    odx_le_write_u16(&payload[6], 0U);
    memcpy(&payload[ODX_BLOB_CHUNK_HDR_SIZE], data, len);

    st = odx_session_tx_finish(sess, &hdr, payload, frame_len);
    if ((st == ODX_OK) && (out_req_id != NULL)) { *out_req_id = req; }
    return st;
}

odx_status_t odx_session_send_blob_finish(odx_session_t *sess, uint16_t blob_type, uint32_t total_size,
                                          uint32_t expected_crc, uint32_t *out_req_id) {
    if ((sess == NULL) || (total_size == 0U)) { return ODX_ERR_INVALID_ARG; }
    uint8_t buf[ODX_BLOB_FINISH_HDR_SIZE];
    odx_le_write_u32(&buf[0], total_size);
    odx_le_write_u32(&buf[4], expected_crc);
    uint32_t req = odx_blob_next_req_id(sess);
    odx_status_t st = odx_session_send_frame(sess, ODX_MSG_BLOB_FINISH, ODX_FLAG_NONE, req,
                                             odx_session_current_ms(sess), blob_type, buf, (uint16_t)sizeof(buf));
    if ((st == ODX_OK) && (out_req_id != NULL)) { *out_req_id = req; }
    return st;
}

odx_status_t odx_session_send_blob_abort(odx_session_t *sess, uint16_t blob_type, odx_status_t reason,
                                         uint32_t *out_req_id) {
    if (sess == NULL) { return ODX_ERR_INVALID_ARG; }
    uint8_t buf[ODX_BLOB_ABORT_HDR_SIZE];
    odx_le_write_i32(buf, (int32_t)reason);
    uint32_t req = odx_blob_next_req_id(sess);
    odx_status_t st = odx_session_send_frame(sess, ODX_MSG_BLOB_ABORT, ODX_FLAG_NONE, req, odx_session_current_ms(sess),
                                             blob_type, buf, (uint16_t)sizeof(buf));
    if ((st == ODX_OK) && (out_req_id != NULL)) { *out_req_id = req; }
    return st;
}

odx_status_t odx_blob_tx_init(odx_blob_tx_t *tx, odx_session_t *sess, uint16_t blob_type, const uint8_t *data,
                              uint32_t total_size, uint16_t chunk_size) {
    if ((tx == NULL) || (sess == NULL) || (data == NULL) || (total_size == 0U) ||
        (sess->effective_max_payload <= ODX_BLOB_CHUNK_HDR_SIZE) ||
        (sess->effective_max_payload > ODX_MAX_PAYLOAD_1B_CRC)) {
        return ODX_ERR_INVALID_ARG;
    }
    if (total_size > (uint32_t)ODX_MAX_BLOB_SIZE) { return ODX_ERR_MTU_EXCEEDED; }
    uint16_t max_chunk = (uint16_t)(sess->effective_max_payload - ODX_BLOB_CHUNK_HDR_SIZE);
    if (chunk_size == 0U) {
        chunk_size = max_chunk;
    } else if (chunk_size > max_chunk) {
        return ODX_ERR_MTU_EXCEEDED;
    }
    memset(tx, 0, sizeof(*tx));
    tx->sess = sess;
    tx->blob_type = blob_type;
    tx->data = data;
    tx->total_size = total_size;
    tx->chunk_size = chunk_size;
    tx->total_crc = odx_pipe_io_crc(sess->cfg.io, ODX_CRC32C, data, total_size);
    return ODX_OK;
}

odx_status_t odx_blob_tx_send_start(odx_blob_tx_t *tx, uint32_t *out_req_id) {
    if (tx == NULL) { return ODX_ERR_INVALID_ARG; }
    tx->offset = 0U;
    tx->finished = false;
    return odx_session_send_blob_start(tx->sess, tx->blob_type, tx->total_size, tx->total_crc, out_req_id);
}

odx_status_t odx_blob_tx_send_next_chunk(odx_blob_tx_t *tx, uint32_t *out_req_id) {
    if (tx == NULL) { return ODX_ERR_INVALID_ARG; }
    if (tx->offset >= tx->total_size) { return ODX_ERR_BLOB_STATE; }
    uint32_t rem = tx->total_size - tx->offset;
    uint16_t len = (rem > (uint32_t)tx->chunk_size) ? tx->chunk_size : (uint16_t)rem;
    odx_status_t st =
        odx_session_send_blob_chunk(tx->sess, tx->blob_type, tx->offset, tx->data + tx->offset, len, out_req_id);
    if (st == ODX_OK) { tx->offset += len; }
    return st;
}

odx_status_t odx_blob_tx_send_finish(odx_blob_tx_t *tx, uint32_t *out_req_id) {
    if (tx == NULL) { return ODX_ERR_INVALID_ARG; }
    if (tx->offset != tx->total_size) { return ODX_ERR_INCOMPLETE; }
    tx->finished = true;
    return odx_session_send_blob_finish(tx->sess, tx->blob_type, tx->total_size, tx->total_crc, out_req_id);
}

static odx_status_t odx_blob_sanitize_abort_reason(int32_t raw) {
    if ((raw >= (int32_t)ODX_ERR_TOO_LARGE) && (raw <= (int32_t)ODX_ERR_INVALID_ARG)) { return (odx_status_t)raw; }
    return ODX_ERR_REJECTED;
}

static odx_nack_reason_t odx_blob_status_to_nack(odx_status_t st) {
    if (st == ODX_ERR_TOO_LARGE) { return ODX_NACK_TOO_LARGE; }
    if (st == ODX_ERR_TX_BUSY) { return ODX_NACK_BUSY; }
    if (st == ODX_ERR_READ_ONLY) { return ODX_NACK_READ_ONLY; }
    if (st == ODX_ERR_OUT_OF_RANGE) { return ODX_NACK_OUT_OF_RANGE; }
    return ODX_NACK_REJECTED;
}

static void odx_blob_abort_internal(odx_session_t *sess, odx_status_t reason) {
    if (sess->blob_rx.active && (sess->cfg.callbacks != NULL) && (sess->cfg.callbacks->on_blob_abort != NULL)) {
        sess->cfg.callbacks->on_blob_abort(sess->cfg.app_ctx, sess->blob_rx.blob_type, reason);
    }
    memset(&sess->blob_rx, 0, sizeof(sess->blob_rx));
}

static odx_status_t odx_blob_nack(odx_session_t *sess, const odx_hdr_t *hdr, odx_nack_reason_t nack_code,
                                  odx_status_t err) {
    (void)odx_session_send_nack(sess, ODX_FLAG_NONE, hdr->seq_or_req_id, hdr->schema_or_cmd, nack_code, err);
    return err;
}

static odx_status_t odx_blob_on_start(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload) {
    if ((hdr->payload_len != ODX_BLOB_START_HDR_SIZE) || (payload == NULL)) {
        return odx_blob_nack(sess, hdr, ODX_NACK_INVALID_PAYLOAD, ODX_ERR_BAD_LENGTH);
    }
    uint32_t total_size = odx_le_read_u32(&payload[0]);
    uint32_t expected_crc = odx_le_read_u32(&payload[4]);
    if (total_size == 0U) { return odx_blob_nack(sess, hdr, ODX_NACK_INVALID_PAYLOAD, ODX_ERR_BAD_LENGTH); }
    if (total_size > (uint32_t)ODX_MAX_BLOB_SIZE) {
        return odx_blob_nack(sess, hdr, ODX_NACK_TOO_LARGE, ODX_ERR_MTU_EXCEEDED);
    }
    odx_blob_abort_internal(sess, ODX_ERR_BLOB_STATE);
    if ((sess->cfg.callbacks != NULL) && (sess->cfg.callbacks->on_blob_start != NULL)) {
        odx_status_t st =
            sess->cfg.callbacks->on_blob_start(sess->cfg.app_ctx, hdr->schema_or_cmd, total_size, expected_crc);
        if (st != ODX_OK) { return odx_blob_nack(sess, hdr, odx_blob_status_to_nack(st), st); }
    }
    sess->blob_rx.active = true;
    sess->blob_rx.deferred_crc = (hdr->flags & ODX_FLAG_DEFERRED_CRC) != 0U;
    sess->blob_rx.blob_type = hdr->schema_or_cmd;
    sess->blob_rx.total_size = total_size;
    sess->blob_rx.expected_crc = expected_crc;
    sess->blob_rx.received = 0U;
    sess->blob_rx.running_crc = odx_crc32c_init();
    return odx_session_send_ack(sess, ODX_FLAG_NONE, hdr->seq_or_req_id, hdr->schema_or_cmd, ODX_OK);
}

static odx_status_t odx_blob_validate_chunk(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload,
                                            uint32_t *out_offset, uint16_t *out_len) {
    if ((hdr->payload_len <= ODX_BLOB_CHUNK_HDR_SIZE) || (payload == NULL)) {
        odx_blob_abort_internal(sess, ODX_ERR_BAD_LENGTH);
        return odx_blob_nack(sess, hdr, ODX_NACK_INVALID_PAYLOAD, ODX_ERR_BAD_LENGTH);
    }
    uint32_t offset = odx_le_read_u32(&payload[0]);
    uint16_t data_len = odx_le_read_u16(&payload[4]);
    if ((data_len == 0U) || (hdr->payload_len != (uint16_t)(ODX_BLOB_CHUNK_HDR_SIZE + data_len))) {
        odx_blob_abort_internal(sess, ODX_ERR_BAD_LENGTH);
        return odx_blob_nack(sess, hdr, ODX_NACK_INVALID_PAYLOAD, ODX_ERR_BAD_LENGTH);
    }
    if ((offset != sess->blob_rx.received) ||
        (((uint64_t)offset + (uint64_t)data_len) > (uint64_t)sess->blob_rx.total_size)) {
        odx_blob_abort_internal(sess, ODX_ERR_BLOB_OFFSET);
        return odx_blob_nack(sess, hdr, ODX_NACK_BLOB_OFFSET, ODX_ERR_BLOB_OFFSET);
    }
    *out_offset = offset;
    *out_len = data_len;
    return ODX_OK;
}

static odx_status_t odx_blob_on_chunk(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload) {
    if (!sess->blob_rx.active || (hdr->schema_or_cmd != sess->blob_rx.blob_type)) {
        return odx_blob_nack(sess, hdr, ODX_NACK_BLOB_STATE, ODX_ERR_BLOB_STATE);
    }
    uint32_t offset = 0U;
    uint16_t data_len = 0U;
    odx_status_t vst = odx_blob_validate_chunk(sess, hdr, payload, &offset, &data_len);
    if (vst != ODX_OK) { return vst; }
    uint32_t next_crc = odx_crc32c_update(sess->blob_rx.running_crc, payload + ODX_BLOB_CHUNK_HDR_SIZE, data_len);
    odx_status_t st = ODX_ERR_NOT_SUPPORTED;
    if ((sess->cfg.callbacks != NULL) && (sess->cfg.callbacks->on_blob_chunk != NULL)) {
        st = sess->cfg.callbacks->on_blob_chunk(sess->cfg.app_ctx, offset, payload + ODX_BLOB_CHUNK_HDR_SIZE, data_len);
    }
    if (st != ODX_OK) {
        odx_blob_abort_internal(sess, st);
        return odx_blob_nack(sess, hdr, odx_blob_status_to_nack(st), st);
    }
    sess->blob_rx.running_crc = next_crc;
    sess->blob_rx.received += data_len;
    return odx_session_send_ack(sess, ODX_FLAG_NONE, hdr->seq_or_req_id, hdr->schema_or_cmd, ODX_OK);
}

static odx_status_t odx_blob_check_finish_payload(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload,
                                                  uint32_t *out_crc) {
    if ((hdr->payload_len != ODX_BLOB_FINISH_HDR_SIZE) || (payload == NULL)) {
        odx_blob_abort_internal(sess, ODX_ERR_BAD_LENGTH);
        return odx_blob_nack(sess, hdr, ODX_NACK_INVALID_PAYLOAD, ODX_ERR_BAD_LENGTH);
    }
    uint32_t fin_size = odx_le_read_u32(&payload[0]);
    uint32_t fin_crc = odx_le_read_u32(&payload[4]);
    uint32_t actual_crc = odx_crc32c_finalize(sess->blob_rx.running_crc);
    uint32_t exp_size = sess->blob_rx.total_size;
    if ((sess->blob_rx.received != exp_size) || (fin_size != exp_size)) {
        odx_blob_abort_internal(sess, ODX_ERR_BLOB_OFFSET);
        return odx_blob_nack(sess, hdr, ODX_NACK_BLOB_OFFSET, ODX_ERR_BLOB_OFFSET);
    }
    if ((actual_crc != fin_crc) || (!sess->blob_rx.deferred_crc && (actual_crc != sess->blob_rx.expected_crc))) {
        odx_blob_abort_internal(sess, ODX_ERR_BLOB_CRC);
        return odx_blob_nack(sess, hdr, ODX_NACK_BLOB_CRC, ODX_ERR_BLOB_CRC);
    }
    *out_crc = actual_crc;
    return ODX_OK;
}

static odx_status_t odx_blob_on_finish(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload) {
    if (!sess->blob_rx.active || (hdr->schema_or_cmd != sess->blob_rx.blob_type)) {
        return odx_blob_nack(sess, hdr, ODX_NACK_BLOB_STATE, ODX_ERR_BLOB_STATE);
    }
    uint32_t actual_crc = 0U;
    odx_status_t vst = odx_blob_check_finish_payload(sess, hdr, payload, &actual_crc);
    if (vst != ODX_OK) { return vst; }
    uint32_t exp_size = sess->blob_rx.total_size;
    memset(&sess->blob_rx, 0, sizeof(sess->blob_rx));
    if ((sess->cfg.callbacks != NULL) && (sess->cfg.callbacks->on_blob_finish != NULL)) {
        odx_status_t st =
            sess->cfg.callbacks->on_blob_finish(sess->cfg.app_ctx, hdr->schema_or_cmd, exp_size, actual_crc);
        if (st != ODX_OK) { return odx_blob_nack(sess, hdr, odx_blob_status_to_nack(st), st); }
    }
    return odx_session_send_ack(sess, ODX_FLAG_NONE, hdr->seq_or_req_id, hdr->schema_or_cmd, ODX_OK);
}

static odx_status_t odx_blob_on_abort(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload) {
    if ((hdr->payload_len != 0U) && ((hdr->payload_len != ODX_BLOB_ABORT_HDR_SIZE) || (payload == NULL))) {
        return odx_blob_nack(sess, hdr, ODX_NACK_INVALID_PAYLOAD, ODX_ERR_BAD_LENGTH);
    }
    if (sess->blob_rx.active && (hdr->schema_or_cmd != sess->blob_rx.blob_type)) {
        return odx_blob_nack(sess, hdr, ODX_NACK_BLOB_STATE, ODX_ERR_BLOB_STATE);
    }
    odx_status_t reason = ODX_ERR_REJECTED;
    if (hdr->payload_len == ODX_BLOB_ABORT_HDR_SIZE) {
        reason = odx_blob_sanitize_abort_reason(odx_le_read_i32(payload));
    }
    odx_blob_abort_internal(sess, reason);
    return odx_session_send_ack(sess, ODX_FLAG_NONE, hdr->seq_or_req_id, hdr->schema_or_cmd, ODX_OK);
}

odx_status_t odx_blob_handle_frame(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload) {
    if ((sess == NULL) || (hdr == NULL)) { return ODX_ERR_INVALID_ARG; }
    switch (hdr->msg_type) {
    case ODX_MSG_BLOB_START:
        return odx_blob_on_start(sess, hdr, payload);
    case ODX_MSG_BLOB_CHUNK:
        return odx_blob_on_chunk(sess, hdr, payload);
    case ODX_MSG_BLOB_FINISH:
        return odx_blob_on_finish(sess, hdr, payload);
    case ODX_MSG_BLOB_ABORT:
        return odx_blob_on_abort(sess, hdr, payload);
    default:
        return ODX_ERR_BAD_MSG_TYPE;
    }
}
