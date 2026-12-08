/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_session_internal.h"

#include <string.h>

#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_endian.h"

static uint64_t odx_session_next_token(odx_session_t *sess) {
    sess->token_prng_state += 0x9E3779B97F4A7C15ULL;
    uint64_t z = sess->token_prng_state;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    z ^= (z >> 31U);
    return (z == 0ULL) ? 1ULL : z;
}

static const odx_session_idemp_entry_t *odx_session_idemp_find(const odx_session_t *sess, uint32_t req_id,
                                                               uint8_t req_msg_type, uint16_t cmd_id) {
    for (size_t i = 0U; i < ODX_IDEMP_CACHE_SIZE; ++i) {
        const odx_session_idemp_entry_t *e = &sess->idemp_cache[i];
        if (e->valid && (e->req_id == req_id) && (e->req_msg_type == req_msg_type) && (e->cmd_id == cmd_id)) {
            return e;
        }
    }
    return NULL;
}

static void odx_session_idemp_store(odx_session_t *sess, uint32_t req_id, uint8_t req_msg_type, uint16_t cmd_id,
                                    uint8_t resp_msg_type, const uint8_t *resp_payload, uint8_t resp_len) {
    odx_session_idemp_entry_t *slot = &sess->idemp_cache[sess->idemp_next];
    sess->idemp_next = (sess->idemp_next + 1U) % ODX_IDEMP_CACHE_SIZE;

    slot->valid = true;
    slot->req_id = req_id;
    slot->req_msg_type = req_msg_type;
    slot->cmd_id = cmd_id;
    slot->resp_msg_type = resp_msg_type;
    slot->resp_len = resp_len;
    memcpy(slot->resp_payload, resp_payload, resp_len);
}

static void odx_session_send_cached_idemp(odx_session_t *sess, const odx_session_idemp_entry_t *e, uint32_t now_ms) {
    sess->stats.idempotent_hits++;
    (void)odx_session_send_frame(sess, e->resp_msg_type, (uint16_t)(ODX_FLAG_IS_RESPONSE | ODX_FLAG_IDEMPOTENT_HIT),
                                 e->req_id, now_ms, e->cmd_id, e->resp_payload, e->resp_len);
}

static void odx_session_reply_and_cache(odx_session_t *sess, const odx_hdr_t *req_hdr, odx_status_t status,
                                        odx_nack_reason_t reject_reason) {
    if (status == ODX_OK) {
        uint8_t ack_buf[ODX_ACK_PAYLOAD_SIZE];
        odx_le_write_i32(ack_buf, (int32_t)ODX_OK);
        odx_session_idemp_store(sess, req_hdr->seq_or_req_id, req_hdr->msg_type, req_hdr->schema_or_cmd, ODX_MSG_ACK,
                                ack_buf, (uint8_t)sizeof(ack_buf));
        (void)odx_session_send_ack(sess, ODX_FLAG_NONE, req_hdr->seq_or_req_id, req_hdr->schema_or_cmd, ODX_OK);
    } else {
        uint8_t nack_buf[ODX_NACK_PAYLOAD_SIZE];
        odx_le_write_u16(&nack_buf[0], reject_reason);
        odx_le_write_u16(&nack_buf[2], 0U);
        odx_le_write_i32(&nack_buf[4], (int32_t)status);
        odx_session_idemp_store(sess, req_hdr->seq_or_req_id, req_hdr->msg_type, req_hdr->schema_or_cmd, ODX_MSG_NACK,
                                nack_buf, (uint8_t)sizeof(nack_buf));
        (void)odx_session_send_nack(sess, ODX_FLAG_NONE, req_hdr->seq_or_req_id, req_hdr->schema_or_cmd, reject_reason,
                                    status);
    }
}

static odx_nack_reason_t odx_status_to_nack(odx_status_t st) {
    if (st == ODX_ERR_TOO_LARGE) { return ODX_NACK_TOO_LARGE; }
    if (st == ODX_ERR_READ_ONLY) { return ODX_NACK_READ_ONLY; }
    if (st == ODX_ERR_OUT_OF_RANGE) { return ODX_NACK_OUT_OF_RANGE; }
    if (st == ODX_ERR_TX_BUSY) { return ODX_NACK_BUSY; }
    if (st == ODX_ERR_BLOB_STATE) { return ODX_NACK_BLOB_STATE; }
    if (st == ODX_ERR_SBO_NOT_ARMED) { return ODX_NACK_SBO_NOT_ARMED; }
    return ODX_NACK_REJECTED;
}

void odx_session_handle_buf_single(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload, uint32_t now_ms) {
    const odx_session_idemp_entry_t *hit =
        odx_session_idemp_find(sess, hdr->seq_or_req_id, hdr->msg_type, hdr->schema_or_cmd);
    if (hit != NULL) {
        odx_session_send_cached_idemp(sess, hit, now_ms);
        return;
    }
    odx_status_t st = ODX_ERR_NOT_SUPPORTED;
    if ((sess->cfg.callbacks != NULL) && (sess->cfg.callbacks->on_buf_single != NULL)) {
        st = sess->cfg.callbacks->on_buf_single(sess->cfg.app_ctx, hdr, payload, hdr->payload_len);
    }
    odx_session_reply_and_cache(sess, hdr, st, odx_status_to_nack(st));
}

void odx_session_handle_cmd_exec(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload, uint32_t now_ms) {
    const odx_session_idemp_entry_t *hit =
        odx_session_idemp_find(sess, hdr->seq_or_req_id, hdr->msg_type, hdr->schema_or_cmd);
    if (hit != NULL) {
        odx_session_send_cached_idemp(sess, hit, now_ms);
        return;
    }

    if ((hdr->payload_len > 0U) && (hdr->schema_or_cmd != 0xFF03U)) {
        odx_status_t vst = odx_cbor_validate(payload, hdr->payload_len);
        if (vst != ODX_OK) {
            odx_session_reply_and_cache(sess, hdr, vst, odx_cbor_err_to_nack(vst));
            return;
        }
    }

    odx_status_t st = ODX_ERR_NOT_SUPPORTED;
    if ((sess->cfg.callbacks != NULL) && (sess->cfg.callbacks->on_cmd_exec != NULL)) {
        st = sess->cfg.callbacks->on_cmd_exec(sess->cfg.app_ctx, hdr->schema_or_cmd, payload, hdr->payload_len);
    }
    odx_session_reply_and_cache(sess, hdr, st, odx_status_to_nack(st));
}

void odx_session_handle_cmd_prepare(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload,
                                    uint32_t now_ms) {
    const odx_session_idemp_entry_t *hit =
        odx_session_idemp_find(sess, hdr->seq_or_req_id, hdr->msg_type, hdr->schema_or_cmd);
    if (hit != NULL) {
        odx_session_send_cached_idemp(sess, hit, now_ms);
        return;
    }

    if (hdr->payload_len > 0U) {
        odx_status_t vst = odx_cbor_validate(payload, hdr->payload_len);
        if (vst != ODX_OK) {
            odx_session_reply_and_cache(sess, hdr, vst, odx_cbor_err_to_nack(vst));
            return;
        }
    }

    sess->sbo_armed = false;
    sess->sbo_token = 0ULL;

    odx_status_t st = ODX_ERR_NOT_SUPPORTED;
    if ((sess->cfg.callbacks != NULL) && (sess->cfg.callbacks->on_cmd_prepare != NULL)) {
        st = sess->cfg.callbacks->on_cmd_prepare(sess->cfg.app_ctx, hdr->schema_or_cmd, payload, hdr->payload_len);
    }
    if (st != ODX_OK) {
        sess->stats.sbo_rejected++;
        odx_session_reply_and_cache(sess, hdr, st, odx_status_to_nack(st));
        return;
    }

    uint64_t token = odx_session_next_token(sess);
    sess->sbo_armed = true;
    sess->sbo_cmd_id = hdr->schema_or_cmd;
    sess->sbo_token = token;
    sess->sbo_armed_ms = now_ms;
    sess->stats.sbo_armed_count++;

    uint8_t p_ack[ODX_PREPARE_ACK_PAYLOAD_SZ];
    odx_le_write_u64(&p_ack[0], token);
    odx_le_write_u32(&p_ack[8], sess->sbo_ttl_ms);

    odx_session_idemp_store(sess, hdr->seq_or_req_id, hdr->msg_type, hdr->schema_or_cmd, ODX_MSG_CMD_PREPARE_ACK, p_ack,
                            (uint8_t)sizeof(p_ack));
    (void)odx_session_send_frame(sess, ODX_MSG_CMD_PREPARE_ACK, ODX_FLAG_IS_RESPONSE, hdr->seq_or_req_id, now_ms,
                                 hdr->schema_or_cmd, p_ack, (uint16_t)sizeof(p_ack));
}

static bool odx_session_verify_sbo_commit(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload,
                                          uint32_t now_ms) {
    if ((hdr->payload_len != ODX_COMMIT_PAYLOAD_SIZE) || (payload == NULL)) {
        sess->sbo_armed = false;
        sess->sbo_token = 0ULL;
        sess->stats.sbo_rejected++;
        odx_session_reply_and_cache(sess, hdr, ODX_ERR_BAD_LENGTH, ODX_NACK_INVALID_PAYLOAD);
        return false;
    }
    if (!sess->sbo_armed) {
        sess->stats.sbo_rejected++;
        odx_session_reply_and_cache(sess, hdr, ODX_ERR_SBO_NOT_ARMED, ODX_NACK_SBO_NOT_ARMED);
        return false;
    }
    bool expired = (now_ms - sess->sbo_armed_ms) > sess->sbo_ttl_ms;
    uint16_t armed_cmd = sess->sbo_cmd_id;
    uint64_t armed_tok = sess->sbo_token;
    sess->sbo_armed = false;
    sess->sbo_token = 0ULL;
    if (expired) {
        sess->stats.sbo_expired++;
        sess->stats.sbo_rejected++;
        odx_session_reply_and_cache(sess, hdr, ODX_ERR_SBO_EXPIRED, ODX_NACK_SBO_EXPIRED);
        return false;
    }
    if (armed_cmd != hdr->schema_or_cmd) {
        sess->stats.sbo_rejected++;
        odx_session_reply_and_cache(sess, hdr, ODX_ERR_SBO_CMD_MISMATCH, ODX_NACK_SBO_CMD_MISMATCH);
        return false;
    }
    uint64_t token = odx_le_read_u64(payload);
    if ((token == 0ULL) || (token != armed_tok)) {
        sess->stats.sbo_rejected++;
        odx_session_reply_and_cache(sess, hdr, ODX_ERR_SBO_BAD_TOKEN, ODX_NACK_SBO_BAD_TOKEN);
        return false;
    }
    return true;
}

void odx_session_handle_cmd_commit(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload, uint32_t now_ms) {
    const odx_session_idemp_entry_t *hit =
        odx_session_idemp_find(sess, hdr->seq_or_req_id, hdr->msg_type, hdr->schema_or_cmd);
    if (hit != NULL) {
        odx_session_send_cached_idemp(sess, hit, now_ms);
        return;
    }
    if (!odx_session_verify_sbo_commit(sess, hdr, payload, now_ms)) { return; }

    odx_status_t st = ODX_ERR_NOT_SUPPORTED;
    if ((sess->cfg.callbacks != NULL) && (sess->cfg.callbacks->on_cmd_commit != NULL)) {
        st = sess->cfg.callbacks->on_cmd_commit(sess->cfg.app_ctx, hdr->schema_or_cmd);
    }
    if (st == ODX_OK) {
        sess->stats.sbo_committed++;
    } else {
        sess->stats.sbo_rejected++;
    }
    odx_session_reply_and_cache(sess, hdr, st, ODX_NACK_REJECTED);
}

void odx_session_handle_cmd_cancel(odx_session_t *sess, const odx_hdr_t *hdr, uint32_t now_ms) {
    const odx_session_idemp_entry_t *hit =
        odx_session_idemp_find(sess, hdr->seq_or_req_id, hdr->msg_type, hdr->schema_or_cmd);
    if (hit != NULL) {
        odx_session_send_cached_idemp(sess, hit, now_ms);
        return;
    }
    sess->sbo_armed = false;
    sess->sbo_token = 0ULL;
    if ((sess->cfg.callbacks != NULL) && (sess->cfg.callbacks->on_cmd_cancel != NULL)) {
        sess->cfg.callbacks->on_cmd_cancel(sess->cfg.app_ctx, hdr->schema_or_cmd);
    }
    odx_session_reply_and_cache(sess, hdr, ODX_OK, ODX_NACK_NONE);
}
