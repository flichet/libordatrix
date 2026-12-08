/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_session_internal.h"

#include <string.h>

#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_endian.h"

odx_nack_reason_t odx_cbor_err_to_nack(odx_status_t st) {
    return (st == ODX_ERR_NOT_FINITE) ? ODX_NACK_NOT_FINITE : ODX_NACK_INVALID_PAYLOAD;
}

odx_status_t odx_session_send_ack(odx_session_t *sess, uint16_t flags, uint32_t req_id, uint16_t schema_or_cmd,
                                  int32_t status_code) {
    uint8_t buf[ODX_ACK_PAYLOAD_SIZE];
    odx_le_write_i32(buf, status_code);
    return odx_session_send_frame(sess, ODX_MSG_ACK, (uint16_t)(flags | ODX_FLAG_IS_RESPONSE), req_id,
                                  odx_session_current_ms(sess), schema_or_cmd, buf, (uint16_t)sizeof(buf));
}

odx_status_t odx_session_send_nack(odx_session_t *sess, uint16_t flags, uint32_t req_id, uint16_t schema_or_cmd,
                                   odx_nack_reason_t reason, odx_status_t status_code) {
    uint8_t buf[ODX_NACK_PAYLOAD_SIZE];
    odx_le_write_u16(&buf[0], reason);
    odx_le_write_u16(&buf[2], 0U);
    odx_le_write_i32(&buf[4], (int32_t)status_code);
    return odx_session_send_frame(sess, ODX_MSG_NACK, (uint16_t)(flags | ODX_FLAG_IS_RESPONSE), req_id,
                                  odx_session_current_ms(sess), schema_or_cmd, buf, (uint16_t)sizeof(buf));
}

static void odx_session_on_resp_ack(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload) {
    uint8_t resp_copy[ODX_PREPARE_ACK_PAYLOAD_SZ];
    const uint8_t *txn_pl = payload;
    if ((payload != NULL) && (hdr->payload_len > 0U) && (hdr->payload_len <= ODX_PREPARE_ACK_PAYLOAD_SZ)) {
        memcpy(resp_copy, payload, hdr->payload_len);
        txn_pl = resp_copy;
    }
    if ((sess->cfg.callbacks != NULL) && (sess->cfg.callbacks->on_response != NULL)) {
        sess->cfg.callbacks->on_response(sess->cfg.app_ctx, hdr, payload, hdr->payload_len);
    }
    odx_session_client_txn_on_response(sess, hdr, txn_pl);
}

static void odx_session_send_schema_ok(odx_session_t *sess, const odx_hdr_t *hdr, uint8_t *slot, uint16_t granted,
                                       uint16_t out_len, uint32_t now_ms) {
    odx_status_t vst = odx_cbor_validate(slot + ODX_HDR_SIZE, out_len);
    if (vst == ODX_OK) {
        odx_hdr_t resp;
        const odx_session_hdr_spec_t spec = {ODX_MSG_SCHEMA_RESP, ODX_FLAG_IS_RESPONSE,
                                             hdr->seq_or_req_id,  now_ms,
                                             hdr->schema_or_cmd,  out_len,
                                             ODX_CRC32C,          false};
        odx_session_init_hdr(sess, &resp, &spec);
        (void)odx_session_tx_finish(sess, &resp, slot + ODX_HDR_SIZE, granted);
        return;
    }
    odx_session_tx_cancel(sess);
    (void)odx_session_send_nack(sess, ODX_FLAG_NONE, hdr->seq_or_req_id, hdr->schema_or_cmd, odx_cbor_err_to_nack(vst),
                                vst);
}

typedef struct {
    odx_status_t st;
    uint16_t granted;
    uint16_t out_len;
    uint16_t max_pl;
    uint8_t resp_overhead;
    bool commit_crc;
} odx_schema_err_ctx_t;

static void odx_session_handle_schema_err(odx_session_t *sess, const odx_hdr_t *hdr, const odx_schema_err_ctx_t *ectx) {
    odx_session_tx_cancel(sess);
    bool truncated_tx =
        (ectx->granted < sess->effective_max_frame) &&
        ((ectx->st == ODX_ERR_BUFFER_TOO_SMALL) ||
         ((ectx->st == ODX_OK) && (ectx->out_len > ectx->max_pl) &&
          (((uint32_t)ectx->out_len + (uint32_t)ectx->resp_overhead) <= (uint32_t)sess->effective_max_frame)));
    if (truncated_tx) {
        sess->stats.tx_busy++;
        odx_session_emit_err(sess, ODX_ERR_TX_BUSY, hdr);
        return;
    }
    (void)odx_session_send_nack(sess, ODX_FLAG_NONE, hdr->seq_or_req_id, hdr->schema_or_cmd, ODX_NACK_SCHEMA_UNKNOWN,
                                (ectx->st == ODX_OK) ? ODX_ERR_BAD_LENGTH : ectx->st);
    if (ectx->commit_crc) { odx_session_commit_staged_crc(sess); }
}

static odx_status_t odx_session_read_schema_resp(odx_session_t *sess, const odx_hdr_t *hdr, uint8_t **out_slot,
                                                 uint16_t *out_granted, uint16_t *out_len, uint8_t *out_ovh) {
    bool is_hello_req = (hdr->schema_or_cmd == 0xFF00U);
    odx_crc_profile_t resp_prof = (!sess->crc_negotiated && is_hello_req) ? ODX_CRC32C : sess->crc_profile;
    uint16_t addr_ovh = ((sess->reply_dst_node_id != 0U) || (sess->dst_node_id != 0U)) ? (uint16_t)ODX_ADDR_SIZE : 0U;
    *out_ovh = (uint8_t)(odx_frame_overhead(resp_prof) + addr_ovh);
    if (odx_session_tx_reserve_up_to(sess, sess->effective_max_frame, (uint16_t)(*out_ovh + 1U), out_slot,
                                     out_granted) != ODX_OK) {
        return ODX_ERR_TX_BUSY;
    }
    *out_len = (uint16_t)(*out_granted - *out_ovh);
    return sess->cfg.callbacks->on_schema_read(sess->cfg.app_ctx, hdr->schema_or_cmd, *out_slot + ODX_HDR_SIZE,
                                               out_len);
}

static void odx_session_send_schema_missing(odx_session_t *sess, const odx_hdr_t *hdr, bool is_hello_req) {
    (void)odx_session_send_nack(sess, ODX_FLAG_NONE, hdr->seq_or_req_id, hdr->schema_or_cmd, ODX_NACK_SCHEMA_UNKNOWN,
                                ODX_ERR_SCHEMA_UNKNOWN);
    if (is_hello_req && sess->crc_neg_staged) { odx_session_commit_staged_crc(sess); }
}

static void odx_session_on_schema_req(odx_session_t *sess, const odx_hdr_t *hdr, uint32_t now_ms) {
    bool is_hello_req = (hdr->schema_or_cmd == 0xFF00U);
    if ((sess->cfg.callbacks == NULL) || (sess->cfg.callbacks->on_schema_read == NULL)) {
        odx_session_send_schema_missing(sess, hdr, is_hello_req);
        return;
    }
    uint8_t *slot = NULL;
    uint16_t granted = 0U;
    uint16_t out_len = 0U;
    uint8_t resp_overhead = 0U;
    odx_status_t st = odx_session_read_schema_resp(sess, hdr, &slot, &granted, &out_len, &resp_overhead);
    if (slot == NULL) { return; }
    uint16_t max_pl = (uint16_t)(granted - resp_overhead);
    bool commit_crc = is_hello_req && sess->crc_neg_staged;
    if ((st == ODX_OK) && (out_len > 0U) && (out_len <= max_pl)) {
        odx_session_send_schema_ok(sess, hdr, slot, granted, out_len, now_ms);
        if (commit_crc) { odx_session_commit_staged_crc(sess); }
        return;
    }
    const odx_schema_err_ctx_t ectx = {st, granted, out_len, max_pl, resp_overhead, commit_crc};
    odx_session_handle_schema_err(sess, hdr, &ectx);
}

static void odx_session_on_schema_resp(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload) {
    odx_status_t vst = ((hdr->payload_len > 0U) && (payload != NULL)) ? odx_cbor_validate(payload, hdr->payload_len)
                                                                      : ODX_ERR_CBOR_SYNTAX;
    if (vst != ODX_OK) {
        odx_session_emit_err(sess, vst, hdr);
        return;
    }
    if ((sess->cfg.callbacks != NULL) && (sess->cfg.callbacks->on_schema_resp != NULL)) {
        sess->cfg.callbacks->on_schema_resp(sess->cfg.app_ctx, hdr, payload, hdr->payload_len);
    } else if ((sess->cfg.callbacks != NULL) && (sess->cfg.callbacks->on_response != NULL)) {
        sess->cfg.callbacks->on_response(sess->cfg.app_ctx, hdr, payload, hdr->payload_len);
    }
}

static void odx_session_dispatch_cmd(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload,
                                     uint32_t now_ms) {
    if (hdr->msg_type == ODX_MSG_CMD_EXEC) {
        odx_session_handle_cmd_exec(sess, hdr, payload, now_ms);
    } else if (hdr->msg_type == ODX_MSG_CMD_PREPARE) {
        odx_session_handle_cmd_prepare(sess, hdr, payload, now_ms);
    } else if (hdr->msg_type == ODX_MSG_CMD_COMMIT) {
        odx_session_handle_cmd_commit(sess, hdr, payload, now_ms);
    } else if (hdr->msg_type == ODX_MSG_CMD_CANCEL) {
        odx_session_handle_cmd_cancel(sess, hdr, now_ms);
    }
}

static bool odx_msg_type_is_blob(uint8_t msg_type) {
    return (msg_type == ODX_MSG_BLOB_START) || (msg_type == ODX_MSG_BLOB_CHUNK) || (msg_type == ODX_MSG_BLOB_FINISH) ||
           (msg_type == ODX_MSG_BLOB_ABORT);
}

static bool odx_msg_type_is_resp_ack(uint8_t msg_type) {
    return (msg_type == ODX_MSG_ACK) || (msg_type == ODX_MSG_NACK) || (msg_type == ODX_MSG_CMD_PREPARE_ACK);
}

static void odx_session_dispatch_body(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload,
                                      uint32_t now_ms, odx_crc_profile_t rx_prof) {
    if ((hdr->msg_type == ODX_MSG_HEARTBEAT) && ((hdr->flags & ODX_FLAG_HEARTBEAT_ACK) == 0U)) {
        bool ack_strict = (rx_prof == sess->crc_profile) ? sess->strict_hd6 : false;
        (void)odx_session_send_hb_ack(sess, hdr->seq_or_req_id, now_ms, rx_prof, ack_strict);
    } else if (odx_msg_type_is_resp_ack(hdr->msg_type)) {
        odx_session_on_resp_ack(sess, hdr, payload);
    } else if (hdr->msg_type == ODX_MSG_SCHEMA_REQ) {
        odx_session_on_schema_req(sess, hdr, now_ms);
    } else if (hdr->msg_type == ODX_MSG_SCHEMA_RESP) {
        odx_session_on_schema_resp(sess, hdr, payload);
    } else if (odx_msg_type_is_session_cmd(hdr->msg_type)) {
        odx_session_dispatch_cmd(sess, hdr, payload, now_ms);
    } else if (odx_msg_type_is_blob(hdr->msg_type)) {
        (void)odx_blob_handle_frame(sess, hdr, payload);
    } else if (hdr->msg_type == ODX_MSG_BUF_SINGLE) {
        odx_session_handle_buf_single(sess, hdr, payload, now_ms);
    }
}

void odx_session_dispatch_frame(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload, uint32_t now_ms,
                                odx_crc_profile_t rx_prof) {
    uint16_t prev_reply_dst = sess->reply_dst_node_id;
    sess->reply_dst_node_id = ((hdr->flags & ODX_FLAG_ADDRESSED) != 0U) ? hdr->node_id : 0U;
    if (sess->pending_req.active && ((hdr->flags & ODX_FLAG_IS_RESPONSE) != 0U) &&
        (hdr->seq_or_req_id == sess->pending_req.req_id)) {
        sess->pending_req.active = false;
    }
    odx_session_dispatch_body(sess, hdr, payload, now_ms, rx_prof);
    sess->reply_dst_node_id = prev_reply_dst;
}
