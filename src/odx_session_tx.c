/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_session_internal.h"

#include <string.h>

#include "ordatrix/odx_crc.h"

uint32_t odx_session_current_ms(const odx_session_t *sess) {
    if ((sess->cfg.io != NULL) && (sess->cfg.io->get_tick_ms != NULL)) {
        return sess->cfg.io->get_tick_ms(sess->cfg.io_ctx);
    }
    return sess->last_poll_ms;
}

void odx_session_emit_err(const odx_session_t *sess, odx_status_t err, const odx_hdr_t *hdr) {
    if ((sess->cfg.callbacks != NULL) && (sess->cfg.callbacks->on_comm_error != NULL)) {
        sess->cfg.callbacks->on_comm_error(sess->cfg.app_ctx, err, hdr);
    }
}

const odx_session_stats_t *odx_session_stats(const odx_session_t *sess) { return (sess != NULL) ? &sess->stats : NULL; }

uint32_t odx_session_alloc_req_id(odx_session_t *sess) {
    uint32_t req_id = sess->next_req_id++;
    if (sess->next_req_id == 0U) { sess->next_req_id = 1U; }
    return req_id;
}

static uint16_t odx_session_tx_dst(const odx_session_t *sess, uint16_t flags) {
    if (((flags & ODX_FLAG_IS_RESPONSE) != 0U) && (sess->reply_dst_node_id != 0U)) { return sess->reply_dst_node_id; }
    return sess->dst_node_id;
}

void odx_session_init_hdr_with_profile(const odx_session_t *sess, odx_hdr_t *hdr, const odx_session_hdr_spec_t *spec) {
    hdr->magic = ODX_FRAME_MAGIC;
    hdr->proto_ver = ODX_PROTO_VERSION;
    hdr->msg_type = spec->msg_type;
    hdr->node_id = sess->cfg.node_id;
    hdr->flags = odx_flags_with_crc_profile(spec->flags, spec->profile);
    if (spec->strict_hd6) { hdr->flags |= ODX_FLAG_STRICT_HD6; }
    if (odx_session_tx_dst(sess, spec->flags) != 0U) { hdr->flags |= ODX_FLAG_ADDRESSED; }
    hdr->boot_id = sess->cfg.boot_id;
    hdr->seq_or_req_id = spec->req_id;
    hdr->tick_ms = spec->tick_ms;
    hdr->schema_or_cmd = spec->schema_or_cmd;
    hdr->payload_len = spec->payload_len;
}

static bool odx_session_is_bootstrap_tx(uint8_t msg_type, uint16_t schema_or_cmd) {
    return (schema_or_cmd == 0xFF00U) &&
           ((msg_type == ODX_MSG_CMD_EXEC) || (msg_type == ODX_MSG_ACK) || (msg_type == ODX_MSG_NACK) ||
            (msg_type == ODX_MSG_SCHEMA_REQ) || (msg_type == ODX_MSG_SCHEMA_RESP));
}

void odx_session_init_hdr(const odx_session_t *sess, odx_hdr_t *hdr, const odx_session_hdr_spec_t *spec) {
    odx_session_hdr_spec_t eff = *spec;
    eff.profile = sess->crc_profile;
    eff.strict_hd6 = sess->strict_hd6;
    if (!sess->crc_negotiated && odx_session_is_bootstrap_tx(spec->msg_type, spec->schema_or_cmd)) {
        eff.profile = ODX_CRC32C;
        eff.strict_hd6 = false;
    }
    odx_session_init_hdr_with_profile(sess, hdr, &eff);
}

static odx_status_t odx_session_flush_step(odx_session_t *sess, bool *done) {
    uint16_t chunk = (sess->tx_count > 0xFFFFU) ? 0xFFFFU : (uint16_t)sess->tx_count;
    int32_t sent = sess->cfg.io->send_bytes(sess->cfg.io_ctx, sess->cfg.tx_buf + sess->tx_off, chunk);
    if (sent < 0) {
        sess->tx_flush_stalled = true;
        sess->tx_flush_stalled_ms = odx_session_current_ms(sess);
        sess->tx_flushing = false;
        sess->stats.tx_io_errors++;
        odx_session_emit_err(sess, (odx_status_t)sent, NULL);
        return (odx_status_t)sent;
    }
    if (sent == 0) {
        sess->tx_flush_stalled = true;
        sess->tx_flush_stalled_ms = odx_session_current_ms(sess);
        *done = true;
        return ODX_OK;
    }
    size_t accepted = ((size_t)sent > (size_t)chunk) ? (size_t)chunk : (size_t)sent;
    sess->tx_off += accepted;
    sess->tx_count -= accepted;
    if (sess->tx_count == 0U) { sess->tx_off = 0U; }
    if (accepted < (size_t)chunk) {
        sess->tx_flush_stalled = true;
        sess->tx_flush_stalled_ms = odx_session_current_ms(sess);
        *done = true;
    }
    return ODX_OK;
}

odx_status_t odx_session_flush_tx(odx_session_t *sess) {
    if ((sess->cfg.io == NULL) || (sess->cfg.io->send_bytes == NULL)) {
        return (sess->tx_count > 0U) ? ODX_ERR_IO : ODX_OK;
    }
    if (sess->tx_flushing) { return ODX_OK; }
    sess->tx_flushing = true;
    bool done = false;
    while ((sess->tx_count > 0U) && !done) {
        odx_status_t st = odx_session_flush_step(sess, &done);
        if (st != ODX_OK) { return st; }
    }
    if (sess->tx_count == 0U) { sess->tx_flush_stalled = false; }
    sess->tx_flushing = false;
    return ODX_OK;
}

static odx_status_t odx_session_tx_compact_tail(odx_session_t *sess, uint16_t min_len, uint16_t *grant) {
    size_t tail_free = sess->cfg.tx_buf_cap - (sess->tx_off + sess->tx_count);
    if (tail_free >= (size_t)*grant) { return ODX_OK; }
    if (sess->tx_flushing) {
        if (tail_free < (size_t)min_len) {
            sess->stats.tx_busy++;
            return ODX_ERR_TX_BUSY;
        }
        *grant = (uint16_t)tail_free;
        return ODX_OK;
    }
    if ((sess->tx_count > 0U) && (sess->tx_off > 0U)) {
        memmove(sess->cfg.tx_buf, sess->cfg.tx_buf + sess->tx_off, sess->tx_count);
    }
    sess->tx_off = 0U;
    return ODX_OK;
}

static odx_status_t odx_session_tx_make_room(odx_session_t *sess, uint16_t desired_len, uint16_t min_len,
                                             uint16_t *out_grant) {
    if ((sess->cfg.tx_buf_cap - sess->tx_count) < (size_t)desired_len) {
        if (!sess->tx_flushing) {
            odx_status_t fst = odx_session_flush_tx(sess);
            if (fst != ODX_OK) { return fst; }
        }
        if ((sess->cfg.tx_buf_cap - sess->tx_count) < (size_t)min_len) {
            sess->stats.tx_busy++;
            return ODX_ERR_TX_BUSY;
        }
    }
    size_t avail = sess->cfg.tx_buf_cap - sess->tx_count;
    uint16_t grant = (avail < (size_t)desired_len) ? (uint16_t)avail : desired_len;
    if (!sess->tx_flushing && (sess->tx_count == 0U)) { sess->tx_off = 0U; }
    odx_status_t st = odx_session_tx_compact_tail(sess, min_len, &grant);
    if (st != ODX_OK) { return st; }
    *out_grant = grant;
    return ODX_OK;
}

odx_status_t odx_session_tx_reserve_up_to(odx_session_t *sess, uint16_t desired_len, uint16_t min_len,
                                          uint8_t **out_slot, uint16_t *out_granted) {
    if ((sess == NULL) || (out_slot == NULL) || (out_granted == NULL) || (min_len == 0U) || (desired_len < min_len)) {
        return ODX_ERR_INVALID_ARG;
    }
    if ((size_t)min_len > sess->cfg.tx_buf_cap) { return ODX_ERR_BUFFER_TOO_SMALL; }
    if (sess->tx_building) {
        sess->stats.tx_busy++;
        return ODX_ERR_TX_BUSY;
    }
    uint16_t grant = 0U;
    odx_status_t st = odx_session_tx_make_room(sess, desired_len, min_len, &grant);
    if (st != ODX_OK) { return st; }
    sess->tx_building = true;
    *out_slot = sess->cfg.tx_buf + sess->tx_off + sess->tx_count;
    *out_granted = grant;
    return ODX_OK;
}

void odx_session_tx_cancel(odx_session_t *sess) {
    if (sess != NULL) { sess->tx_building = false; }
}

static odx_status_t odx_session_tx_reserve(odx_session_t *sess, uint16_t frame_len, uint8_t **out_slot) {
    uint16_t granted = 0U;
    return odx_session_tx_reserve_up_to(sess, frame_len, frame_len, out_slot, &granted);
}

static odx_status_t odx_session_tx_commit(odx_session_t *sess, uint16_t frame_len) {
    sess->tx_building = false;
    size_t frame_off = sess->tx_off + sess->tx_count;
    size_t frame_end = frame_off + (size_t)frame_len;
    sess->tx_count += (size_t)frame_len;
    odx_status_t st = odx_session_flush_tx(sess);
    if (st != ODX_OK) {
        size_t end_off = sess->tx_off + sess->tx_count;
        if ((sess->tx_off <= frame_off) && (end_off >= frame_end)) {
            size_t after_len = end_off - frame_end;
            if (after_len > 0U) { memmove(sess->cfg.tx_buf + frame_off, sess->cfg.tx_buf + frame_end, after_len); }
            sess->tx_count -= (size_t)frame_len;
            if (sess->tx_count == 0U) { sess->tx_off = 0U; }
        }
        return st;
    }
    sess->stats.frames_tx_ok++;
    return ODX_OK;
}

static odx_status_t odx_session_tx_begin_hdr(odx_session_t *sess, const odx_hdr_t *hdr, uint8_t **out_payload_dst,
                                             uint16_t *out_frame_len) {
    odx_channel_mode_t mode = sess->cfg.allow_dgram_frames ? ODX_CHANNEL_UNIFIED : ODX_CHANNEL_PIPE;
    odx_status_t st = odx_frame_validate_header(hdr, mode, sess->effective_max_frame);
    if (st != ODX_OK) { return st; }
    uint16_t frame_len = (uint16_t)odx_hdr_total_frame_len(hdr);
    uint8_t *slot = NULL;
    st = odx_session_tx_reserve(sess, frame_len, &slot);
    if (st != ODX_OK) { return st; }
    *out_payload_dst = slot + ODX_HDR_SIZE;
    *out_frame_len = frame_len;
    return ODX_OK;
}

odx_status_t odx_session_tx_begin(odx_session_t *sess, odx_hdr_t *hdr, const odx_session_hdr_spec_t *spec,
                                  uint8_t **out_payload_dst, uint16_t *out_frame_len) {
    odx_session_init_hdr(sess, hdr, spec);
    return odx_session_tx_begin_hdr(sess, hdr, out_payload_dst, out_frame_len);
}

odx_status_t odx_session_tx_finish(odx_session_t *sess, const odx_hdr_t *hdr, uint8_t *payload_dst, uint16_t buf_cap) {
    odx_channel_mode_t mode = sess->cfg.allow_dgram_frames ? ODX_CHANNEL_UNIFIED : ODX_CHANNEL_PIPE;
    uint8_t *slot = payload_dst - ODX_HDR_SIZE;
    uint16_t encoded_len = 0U;
    uint16_t dst_id = ((hdr->flags & ODX_FLAG_ADDRESSED) != 0U) ? odx_session_tx_dst(sess, hdr->flags) : 0U;
    odx_status_t st = odx_frame_seal_addressed(mode, sess->effective_max_frame, hdr, dst_id, slot, buf_cap,
                                               &encoded_len, odx_pipe_io_crc_fn(sess->cfg.io));
    if (st != ODX_OK) {
        odx_session_tx_cancel(sess);
        return st;
    }
    return odx_session_tx_commit(sess, encoded_len);
}

odx_status_t odx_session_send_hb_ack(odx_session_t *sess, uint32_t req_id, uint32_t tick_ms, odx_crc_profile_t profile,
                                     bool strict_hd6) {
    odx_hdr_t hdr;
    const odx_session_hdr_spec_t spec = {
        ODX_MSG_HEARTBEAT, (uint16_t)(ODX_FLAG_IS_RESPONSE | ODX_FLAG_HEARTBEAT_ACK), req_id, tick_ms, 0U, 0U, profile,
        strict_hd6};
    odx_session_init_hdr_with_profile(sess, &hdr, &spec);
    uint8_t *dst = NULL;
    uint16_t frame_len = 0U;
    odx_status_t st = odx_session_tx_begin_hdr(sess, &hdr, &dst, &frame_len);
    if (st != ODX_OK) { return st; }
    return odx_session_tx_finish(sess, &hdr, dst, frame_len);
}

odx_status_t odx_session_send_frame(odx_session_t *sess, uint8_t msg_type, uint16_t flags, uint32_t req_id,
                                    uint32_t tick_ms, uint16_t schema_or_cmd, const uint8_t *payload,
                                    uint16_t payload_len) {
    if ((sess == NULL) || ((payload_len > 0U) && (payload == NULL))) { return ODX_ERR_INVALID_ARG; }
    odx_hdr_t hdr;
    uint8_t *dst = NULL;
    uint16_t frame_len = 0U;
    const odx_session_hdr_spec_t spec = {msg_type,      flags,       req_id,     tick_ms,
                                         schema_or_cmd, payload_len, ODX_CRC32C, false};
    odx_status_t st = odx_session_tx_begin(sess, &hdr, &spec, &dst, &frame_len);
    if (st != ODX_OK) { return st; }
    if (payload_len > 0U) { memcpy(dst, payload, payload_len); }
    return odx_session_tx_finish(sess, &hdr, dst, frame_len);
}

static odx_status_t odx_session_validate_raw_frame(const odx_session_t *sess, const uint8_t *frame, uint16_t frame_len,
                                                   odx_hdr_t *hdr) {
    if (frame_len < (ODX_HDR_SIZE + 1U)) { return ODX_ERR_BAD_LENGTH; }
    if (frame_len > sess->effective_max_frame) { return ODX_ERR_MTU_EXCEEDED; }
    odx_status_t st = odx_hdr_decode(frame, hdr);
    if (st != ODX_OK) { return st; }
    uint8_t prof_overhead = odx_frame_overhead(odx_flags_get_crc_profile(hdr->flags));
    if ((prof_overhead > 0U) && ((uint32_t)frame_len < (uint32_t)prof_overhead)) { return ODX_ERR_BAD_LENGTH; }
    odx_channel_mode_t mode = sess->cfg.allow_dgram_frames ? ODX_CHANNEL_UNIFIED : ODX_CHANNEL_PIPE;
    st = odx_frame_validate_header(hdr, mode, sess->effective_max_frame);
    if (st != ODX_OK) { return st; }
    return (odx_hdr_total_frame_len(hdr) == (uint32_t)frame_len) ? ODX_OK : ODX_ERR_BAD_LENGTH;
}

odx_status_t odx_session_send_raw_frame(odx_session_t *sess, const uint8_t *frame, uint16_t frame_len) {
    if ((sess == NULL) || (frame == NULL)) { return ODX_ERR_INVALID_ARG; }
    odx_hdr_t hdr;
    odx_status_t st = odx_session_validate_raw_frame(sess, frame, frame_len, &hdr);
    if (st != ODX_OK) { return st; }
    uint8_t *slot = NULL;
    st = odx_session_tx_reserve(sess, frame_len, &slot);
    if (st == ODX_OK) {
        memcpy(slot, frame, frame_len);
        st = odx_session_tx_commit(sess, frame_len);
    }
    return st;
}
