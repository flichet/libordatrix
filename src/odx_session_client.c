/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_session_internal.h"

#include <string.h>

#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_endian.h"

static odx_status_t odx_session_send_tracked(odx_session_t *sess, uint8_t msg_type, uint16_t schema_or_cmd,
                                             const uint8_t *payload, uint16_t len, uint32_t *out_req_id) {
    if (sess == NULL) { return ODX_ERR_INVALID_ARG; }
    uint32_t req_id = odx_session_alloc_req_id(sess);
    uint32_t now_ms = odx_session_current_ms(sess);

    odx_session_pending_req_t prev_pending = sess->pending_req;
    bool armed_pending = false;
    if (msg_type != ODX_MSG_HEARTBEAT) {
        bool schema_busy = sess->pending_req.active && (sess->pending_req.msg_type == ODX_MSG_SCHEMA_REQ);
        bool txn_busy = sess->client_txn.state != (uint8_t)ODX_TXN_IDLE;
        if (!schema_busy && !(txn_busy && (msg_type != ODX_MSG_SCHEMA_REQ))) {
            /* Stage before send_frame for synchronous loopback reentrancy. */
            sess->pending_req.active = true;
            sess->pending_req.req_id = req_id;
            sess->pending_req.msg_type = msg_type;
            sess->pending_req.cmd_id = schema_or_cmd;
            sess->pending_req.sent_ms = now_ms;
            armed_pending = true;
        }
    }

    odx_status_t st =
        odx_session_send_frame(sess, msg_type, ODX_FLAG_NONE, req_id, now_ms, schema_or_cmd, payload, len);
    if (st != ODX_OK) {
        if (armed_pending) { sess->pending_req = prev_pending; }
        return st;
    }
    if (out_req_id != NULL) { *out_req_id = req_id; }
    return ODX_OK;
}

odx_status_t odx_session_send_heartbeat(odx_session_t *sess, uint32_t *out_req_id) {
    return odx_session_send_tracked(sess, ODX_MSG_HEARTBEAT, 0U, NULL, 0U, out_req_id);
}

odx_status_t odx_session_send_schema_req(odx_session_t *sess, uint16_t schema_id, uint32_t *out_req_id) {
    return odx_session_send_tracked(sess, ODX_MSG_SCHEMA_REQ, schema_id, NULL, 0U, out_req_id);
}

static odx_status_t odx_session_send_validated_cmd(odx_session_t *sess, uint8_t msg_type, uint16_t cmd_id,
                                                   const uint8_t *cbor_payload, uint16_t len, uint32_t *out_req_id) {
    if (len > 0U) {
        if (cbor_payload == NULL) { return ODX_ERR_INVALID_ARG; }
        odx_status_t st = odx_cbor_validate(cbor_payload, len);
        if (st != ODX_OK) { return st; }
    }
    return odx_session_send_tracked(sess, msg_type, cmd_id, cbor_payload, len, out_req_id);
}

odx_status_t odx_session_send_cmd_exec(odx_session_t *sess, uint16_t cmd_id, const uint8_t *cbor_payload, uint16_t len,
                                       uint32_t *out_req_id) {
    return odx_session_send_validated_cmd(sess, ODX_MSG_CMD_EXEC, cmd_id, cbor_payload, len, out_req_id);
}

odx_status_t odx_session_send_cmd_prepare(odx_session_t *sess, uint16_t cmd_id, const uint8_t *cbor_payload,
                                          uint16_t len, uint32_t *out_req_id) {
    return odx_session_send_validated_cmd(sess, ODX_MSG_CMD_PREPARE, cmd_id, cbor_payload, len, out_req_id);
}

odx_status_t odx_session_send_cmd_commit(odx_session_t *sess, uint16_t cmd_id, uint64_t prepare_token,
                                         uint32_t *out_req_id) {
    if (prepare_token == 0ULL) { return ODX_ERR_SBO_BAD_TOKEN; }
    uint8_t buf[ODX_COMMIT_PAYLOAD_SIZE];
    odx_le_write_u64(buf, prepare_token);
    return odx_session_send_tracked(sess, ODX_MSG_CMD_COMMIT, cmd_id, buf, (uint16_t)sizeof(buf), out_req_id);
}

odx_status_t odx_session_send_cmd_cancel(odx_session_t *sess, uint16_t cmd_id, uint32_t *out_req_id) {
    if (sess == NULL) { return ODX_ERR_INVALID_ARG; }
    odx_session_client_txn_t prev_txn = sess->client_txn;
    bool cancelled_txn = false;
    if ((sess->client_txn.state != (uint8_t)ODX_TXN_IDLE) && (sess->client_txn.cmd_id == cmd_id)) {
        memset(&sess->client_txn, 0, sizeof(sess->client_txn));
        cancelled_txn = true;
    }
    odx_status_t st = odx_session_send_tracked(sess, ODX_MSG_CMD_CANCEL, cmd_id, NULL, 0U, out_req_id);
    if ((st != ODX_OK) && cancelled_txn) { sess->client_txn = prev_txn; }
    return st;
}

static void odx_session_client_txn_finish(odx_session_t *sess, odx_status_t status, odx_nack_reason_t nack_reason,
                                          bool idempotent_hit) {
    odx_cmd_done_fn_t cb = sess->client_txn.on_done;
    void *user_ctx = sess->client_txn.user_ctx;
    uint16_t cmd_id = sess->client_txn.cmd_id;
    uint32_t initial_req_id = sess->client_txn.initial_req_id;
    uint32_t active_req_id = sess->client_txn.active_req_id;

    if (sess->pending_req.active && (active_req_id != 0U) && (sess->pending_req.req_id == active_req_id)) {
        sess->pending_req.active = false;
    }
    memset(&sess->client_txn, 0, sizeof(sess->client_txn));

    if (cb != NULL) {
        odx_cmd_result_t res;
        res.status = status;
        res.nack_reason = nack_reason;
        res.cmd_id = cmd_id;
        res.req_id = initial_req_id;
        res.idempotent_hit = idempotent_hit;
        cb(user_ctx, &res);
    }
}

static odx_status_t odx_session_wire_to_status(int32_t raw, odx_status_t zero_map) {
    if (raw == 0) { return zero_map; }
    if (raw > 0) { return ODX_ERR_INVALID_ARG; }
    return (odx_status_t)raw;
}

static void odx_session_parse_nack(const uint8_t *payload, uint16_t len, odx_nack_reason_t *out_reason,
                                   odx_status_t *out_status) {
    odx_nack_reason_t reason = ODX_NACK_INVALID_PAYLOAD;
    odx_status_t st = ODX_ERR_REJECTED;
    if ((payload != NULL) && (len == ODX_NACK_PAYLOAD_SIZE)) {
        reason = odx_le_read_u16(&payload[0]);
        st = odx_session_wire_to_status(odx_le_read_i32(&payload[4]), ODX_ERR_REJECTED);
    }
    *out_reason = reason;
    *out_status = st;
}

static odx_status_t odx_session_parse_ack(const uint8_t *payload, uint16_t len) {
    if (len == 0U) { return ODX_OK; }
    if ((payload == NULL) || (len != ODX_ACK_PAYLOAD_SIZE)) { return ODX_ERR_BAD_LENGTH; }
    return odx_session_wire_to_status(odx_le_read_i32(payload), ODX_OK);
}

static void odx_session_client_clamp_sbo_deadline(odx_session_t *sess, uint32_t now_ms, uint32_t sbo_ttl_ms) {
    if (sbo_ttl_ms == 0U) { return; }
    uint32_t elapsed = now_ms - sess->client_txn.started_ms;
    if (sess->client_txn.timeout_ms == 0U) {
        sess->client_txn.started_ms = now_ms;
        sess->client_txn.timeout_ms = sbo_ttl_ms;
    } else if (elapsed >= sess->client_txn.timeout_ms) {
        sess->client_txn.timeout_ms = elapsed;
    } else {
        uint32_t remaining = sess->client_txn.timeout_ms - elapsed;
        if (sbo_ttl_ms < remaining) {
            sess->client_txn.started_ms = now_ms;
            sess->client_txn.timeout_ms = sbo_ttl_ms;
        }
    }
}

static odx_status_t odx_session_client_try_send_commit(odx_session_t *sess, uint64_t token, uint32_t sbo_ttl_ms) {
    uint8_t buf[ODX_COMMIT_PAYLOAD_SIZE];
    odx_le_write_u64(buf, token);
    uint32_t commit_req_id = odx_session_alloc_req_id(sess);
    uint32_t now_ms = odx_session_current_ms(sess);

    /* Stage state before send_frame so synchronous loopback feeds see WAIT_COMMIT_ACK. */
    sess->client_txn.state = (uint8_t)ODX_TXN_WAIT_COMMIT_ACK;
    sess->client_txn.active_req_id = commit_req_id;
    sess->client_txn.pending_token = 0ULL;

    odx_status_t st = odx_session_send_frame(sess, ODX_MSG_CMD_COMMIT, ODX_FLAG_NONE, commit_req_id, now_ms,
                                             sess->client_txn.cmd_id, buf, (uint16_t)sizeof(buf));
    if (st == ODX_ERR_TX_BUSY) {
        sess->client_txn.state = (uint8_t)ODX_TXN_PENDING_COMMIT;
        sess->client_txn.active_req_id = 0U;
        sess->client_txn.pending_token = token;
        odx_session_client_clamp_sbo_deadline(sess, now_ms, sbo_ttl_ms);
        return ODX_ERR_TX_BUSY;
    }
    if (st != ODX_OK) {
        odx_session_client_txn_finish(sess, st, ODX_NACK_NONE, false);
        return st;
    }
    return ODX_OK;
}

typedef struct {
    bool sbo;
    uint16_t cmd_id;
    uint32_t req_id;
    uint32_t now_ms;
    uint32_t timeout_ms;
    odx_cmd_done_fn_t on_done;
    void *user_ctx;
} odx_session_txn_stage_t;

static void odx_session_stage_client_txn(odx_session_t *sess, const odx_session_txn_stage_t *st_cfg) {
    /* Stage transaction before commit/send so synchronous loopback transports correlate replies. */
    sess->client_txn.state = (uint8_t)(st_cfg->sbo ? ODX_TXN_WAIT_PREPARE_ACK : ODX_TXN_WAIT_EXEC_ACK);
    sess->client_txn.cmd_id = st_cfg->cmd_id;
    sess->client_txn.initial_req_id = st_cfg->req_id;
    sess->client_txn.active_req_id = st_cfg->req_id;
    sess->client_txn.started_ms = st_cfg->now_ms;
    sess->client_txn.timeout_ms = (st_cfg->timeout_ms > 0U) ? st_cfg->timeout_ms : sess->cfg.req_timeout_ms;
    sess->client_txn.pending_token = 0ULL;
    sess->client_txn.on_done = st_cfg->on_done;
    sess->client_txn.user_ctx = st_cfg->user_ctx;
}

typedef struct {
    bool sbo;
    uint16_t cmd_id;
    const uint8_t *cbor_payload;
    uint16_t len;
    uint32_t timeout_ms;
    odx_cmd_done_fn_t on_done;
    void *user_ctx;
} odx_session_txn_start_t;

static odx_status_t odx_session_start_client_txn(odx_session_t *sess, const odx_session_txn_start_t *cfg,
                                                 uint32_t *out_req_id) {
    if ((sess == NULL) || ((cfg->len > 0U) && (cfg->cbor_payload == NULL))) { return ODX_ERR_INVALID_ARG; }
    if (odx_session_txn_busy(sess)) { return ODX_ERR_TX_BUSY; }
    if (cfg->len > 0U) {
        odx_status_t vst = odx_cbor_validate(cfg->cbor_payload, cfg->len);
        if (vst != ODX_OK) { return vst; }
    }
    uint32_t req_id = odx_session_alloc_req_id(sess);
    uint32_t now_ms = odx_session_current_ms(sess);
    const odx_session_txn_stage_t stage = {cfg->sbo,        cfg->cmd_id,  req_id,       now_ms,
                                           cfg->timeout_ms, cfg->on_done, cfg->user_ctx};
    odx_session_stage_client_txn(sess, &stage);

    odx_status_t st = odx_session_send_frame(sess, cfg->sbo ? ODX_MSG_CMD_PREPARE : ODX_MSG_CMD_EXEC, ODX_FLAG_NONE,
                                             req_id, now_ms, cfg->cmd_id, cfg->cbor_payload, cfg->len);
    if (st != ODX_OK) {
        memset(&sess->client_txn, 0, sizeof(sess->client_txn));
        return st;
    }
    if (out_req_id != NULL) { *out_req_id = req_id; }
    return ODX_OK;
}

static odx_status_t odx_session_handle_fill_err(odx_session_t *sess, odx_status_t st, uint16_t cbor_len, uint16_t cap,
                                                uint16_t granted) {
    if ((st == ODX_ERR_BUFFER_TOO_SMALL) || ((st == ODX_OK) && (cbor_len > cap))) {
        odx_session_tx_cancel(sess);
        if (granted < sess->effective_max_frame) {
            sess->stats.tx_busy++;
            return ODX_ERR_TX_BUSY;
        }
        return ODX_ERR_MTU_EXCEEDED;
    }
    return st;
}

static odx_status_t odx_session_exec_fill_body(odx_session_t *sess, odx_hdr_t *hdr, odx_cbor_fill_fn_t fill,
                                               void *fill_ctx, uint8_t **out_dst, uint16_t *out_granted) {
    uint8_t raw_overhead = odx_frame_overhead(odx_flags_get_crc_profile(hdr->flags));
    uint16_t overhead = (uint16_t)odx_hdr_total_frame_len(hdr);
    if ((raw_overhead == 0U) || (overhead == 0U) || (sess->effective_max_frame < overhead)) {
        return ODX_ERR_INVALID_ARG;
    }
    uint8_t *slot = NULL;
    uint16_t granted = 0U;
    odx_status_t st = odx_session_tx_reserve_up_to(sess, sess->effective_max_frame, overhead, &slot, &granted);
    if (st != ODX_OK) { return st; }

    uint16_t cap = (uint16_t)(granted - overhead);
    if (cap > sess->effective_max_payload) { cap = sess->effective_max_payload; }
    uint8_t *dst = slot + ODX_HDR_SIZE;
    uint16_t cbor_len = 0U;
    st = fill(fill_ctx, dst, cap, &cbor_len);
    st = odx_session_handle_fill_err(sess, st, cbor_len, cap, granted);
    if ((st == ODX_OK) && (cbor_len > 0U)) { st = odx_cbor_validate(dst, cbor_len); }
    if (st != ODX_OK) {
        odx_session_tx_cancel(sess);
        return st;
    }
    hdr->payload_len = cbor_len;
    *out_dst = dst;
    *out_granted = granted;
    return ODX_OK;
}

odx_status_t odx_session_exec_fill(odx_session_t *sess, bool sbo, uint16_t cmd_id, odx_cbor_fill_fn_t fill,
                                   void *fill_ctx, uint32_t timeout_ms, odx_cmd_done_fn_t on_done, void *user_ctx,
                                   uint32_t *out_req_id) {
    if ((sess == NULL) || (fill == NULL)) { return ODX_ERR_INVALID_ARG; }
    if (odx_session_txn_busy(sess)) { return ODX_ERR_TX_BUSY; }
    uint32_t now_ms = odx_session_current_ms(sess);
    uint8_t msg_type = sbo ? ODX_MSG_CMD_PREPARE : ODX_MSG_CMD_EXEC;

    odx_hdr_t hdr;
    const odx_session_hdr_spec_t spec = {msg_type, ODX_FLAG_NONE, 0U, now_ms, cmd_id, 0U, ODX_CRC32C, false};
    odx_session_init_hdr(sess, &hdr, &spec);
    uint8_t *dst = NULL;
    uint16_t granted = 0U;
    odx_status_t st = odx_session_exec_fill_body(sess, &hdr, fill, fill_ctx, &dst, &granted);
    if (st != ODX_OK) { return st; }

    uint32_t req_id = odx_session_alloc_req_id(sess);
    hdr.seq_or_req_id = req_id;
    const odx_session_txn_stage_t stage = {sbo, cmd_id, req_id, now_ms, timeout_ms, on_done, user_ctx};
    odx_session_stage_client_txn(sess, &stage);
    st = odx_session_tx_finish(sess, &hdr, dst, granted);
    if (st != ODX_OK) {
        memset(&sess->client_txn, 0, sizeof(sess->client_txn));
        return st;
    }
    if (out_req_id != NULL) { *out_req_id = req_id; }
    return ODX_OK;
}

bool odx_session_txn_busy(const odx_session_t *sess) {
    return (sess != NULL) && (sess->client_txn.state != (uint8_t)ODX_TXN_IDLE);
}

void odx_session_cancel_txn(odx_session_t *sess) {
    if (sess == NULL) { return; }
    if (sess->pending_req.active &&
        (((sess->client_txn.active_req_id != 0U) && (sess->pending_req.req_id == sess->client_txn.active_req_id)) ||
         ((sess->client_txn.initial_req_id != 0U) && (sess->pending_req.req_id == sess->client_txn.initial_req_id)))) {
        sess->pending_req.active = false;
    }
    memset(&sess->client_txn, 0, sizeof(sess->client_txn));
}

void odx_session_abort_txn(odx_session_t *sess, odx_status_t status) {
    if ((sess == NULL) || (sess->client_txn.state == (uint8_t)ODX_TXN_IDLE)) { return; }
    odx_session_client_txn_finish(sess, (status == ODX_OK) ? ODX_ERR_IO : status, ODX_NACK_NONE, false);
}

odx_status_t odx_session_exec(odx_session_t *sess, uint16_t cmd_id, const uint8_t *cbor_payload, uint16_t len,
                              uint32_t timeout_ms, odx_cmd_done_fn_t on_done, void *user_ctx, uint32_t *out_req_id) {
    const odx_session_txn_start_t cfg = {false, cmd_id, cbor_payload, len, timeout_ms, on_done, user_ctx};
    return odx_session_start_client_txn(sess, &cfg, out_req_id);
}

odx_status_t odx_session_exec_sbo(odx_session_t *sess, uint16_t cmd_id, const uint8_t *cbor_payload, uint16_t len,
                                  uint32_t timeout_ms, odx_cmd_done_fn_t on_done, void *user_ctx,
                                  uint32_t *out_req_id) {
    const odx_session_txn_start_t cfg = {true, cmd_id, cbor_payload, len, timeout_ms, on_done, user_ctx};
    return odx_session_start_client_txn(sess, &cfg, out_req_id);
}

static void odx_session_txn_finish_nack(odx_session_t *sess, const uint8_t *payload, uint16_t len, bool idemp) {
    odx_nack_reason_t reason = ODX_NACK_NONE;
    odx_status_t st = ODX_ERR_REJECTED;
    odx_session_parse_nack(payload, len, &reason, &st);
    odx_session_client_txn_finish(sess, st, reason, idemp);
}

static void odx_session_txn_on_prepare_resp(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload,
                                            bool idemp) {
    if (hdr->msg_type == ODX_MSG_CMD_PREPARE_ACK) {
        if (hdr->schema_or_cmd != sess->client_txn.cmd_id) {
            odx_session_client_txn_finish(sess, ODX_ERR_SBO_CMD_MISMATCH, ODX_NACK_SBO_CMD_MISMATCH, idemp);
            return;
        }
        if ((payload == NULL) || (hdr->payload_len != ODX_PREPARE_ACK_PAYLOAD_SZ)) {
            odx_session_client_txn_finish(sess, ODX_ERR_BAD_LENGTH, ODX_NACK_INVALID_PAYLOAD, idemp);
            return;
        }
        uint64_t token = odx_le_read_u64(payload);
        uint32_t sbo_ttl_ms = odx_le_read_u32(&payload[8]);
        if (token == 0ULL) {
            odx_session_client_txn_finish(sess, ODX_ERR_SBO_BAD_TOKEN, ODX_NACK_SBO_BAD_TOKEN, idemp);
            return;
        }
        (void)odx_session_client_try_send_commit(sess, token, sbo_ttl_ms);
        return;
    }
    if (hdr->msg_type == ODX_MSG_NACK) {
        if (hdr->schema_or_cmd != sess->client_txn.cmd_id) {
            odx_session_client_txn_finish(sess, ODX_ERR_SBO_CMD_MISMATCH, ODX_NACK_SBO_CMD_MISMATCH, idemp);
            return;
        }
        odx_session_txn_finish_nack(sess, payload, hdr->payload_len, idemp);
        return;
    }
    odx_session_client_txn_finish(sess, ODX_ERR_BAD_MSG_TYPE, ODX_NACK_NONE, idemp);
}

static bool odx_session_txn_matches_resp(const odx_session_t *sess, const odx_hdr_t *hdr) {
    return (sess->client_txn.state != (uint8_t)ODX_TXN_IDLE) &&
           (sess->client_txn.state != (uint8_t)ODX_TXN_PENDING_COMMIT) && (sess->client_txn.active_req_id != 0U) &&
           ((hdr->flags & ODX_FLAG_IS_RESPONSE) != 0U) && (hdr->seq_or_req_id == sess->client_txn.active_req_id);
}

void odx_session_client_txn_on_response(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload) {
    if ((sess == NULL) || (hdr == NULL) || !odx_session_txn_matches_resp(sess, hdr)) { return; }
    bool idemp = (hdr->flags & ODX_FLAG_IDEMPOTENT_HIT) != 0U;
    if (sess->client_txn.state == (uint8_t)ODX_TXN_WAIT_PREPARE_ACK) {
        odx_session_txn_on_prepare_resp(sess, hdr, payload, idemp);
        return;
    }
    if ((hdr->msg_type != ODX_MSG_ACK) && (hdr->msg_type != ODX_MSG_NACK)) {
        odx_session_client_txn_finish(sess, ODX_ERR_BAD_MSG_TYPE, ODX_NACK_NONE, idemp);
        return;
    }
    if (hdr->schema_or_cmd != sess->client_txn.cmd_id) {
        odx_session_client_txn_finish(sess, ODX_ERR_SBO_CMD_MISMATCH, ODX_NACK_SBO_CMD_MISMATCH, idemp);
        return;
    }
    if (hdr->msg_type == ODX_MSG_ACK) {
        odx_session_client_txn_finish(sess, odx_session_parse_ack(payload, hdr->payload_len), ODX_NACK_NONE, idemp);
    } else {
        odx_session_txn_finish_nack(sess, payload, hdr->payload_len, idemp);
    }
}

odx_status_t odx_session_client_txn_poll(odx_session_t *sess, uint32_t now_ms) {
    if ((sess == NULL) || (sess->client_txn.state == (uint8_t)ODX_TXN_IDLE)) { return ODX_OK; }
    if ((sess->client_txn.timeout_ms > 0U) && ((now_ms - sess->client_txn.started_ms) >= sess->client_txn.timeout_ms)) {
        sess->stats.req_timeouts++;
        odx_session_client_txn_finish(sess, ODX_ERR_TIMEOUT, ODX_NACK_NONE, false);
        return ODX_ERR_TIMEOUT;
    }
    if (sess->client_txn.state == (uint8_t)ODX_TXN_PENDING_COMMIT) {
        odx_status_t st = odx_session_client_try_send_commit(sess, sess->client_txn.pending_token, 0U);
        if (st == ODX_ERR_TX_BUSY) { return ODX_OK; }
        return st;
    }
    return ODX_OK;
}

void odx_session_client_txn_on_reboot(odx_session_t *sess) {
    if ((sess != NULL) && (sess->client_txn.state != (uint8_t)ODX_TXN_IDLE)) {
        odx_session_client_txn_finish(sess, ODX_ERR_BAD_BOOT_ID, ODX_NACK_NONE, false);
    }
}
