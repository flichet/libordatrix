/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_session_internal.h"

#include <string.h>

#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"

void odx_session_rx_drop(odx_session_t *sess, size_t n) {
    if (n >= sess->rx_count) {
        sess->rx_count = 0U;
        sess->rx_off = 0U;
    } else {
        sess->rx_count -= n;
        sess->rx_off += n;
        if (sess->rx_off >= sess->cfg.rx_buf_cap) { sess->rx_off -= sess->cfg.rx_buf_cap; }
    }
}

static void odx_buf_reverse(uint8_t *buf, size_t n) {
    for (size_t i = 0U, j = n; i + 1U < j; ++i) {
        --j;
        uint8_t tmp = buf[i];
        buf[i] = buf[j];
        buf[j] = tmp;
    }
}

static void odx_session_rx_linearize(odx_session_t *sess, size_t seg_a) {
    size_t cap = sess->cfg.rx_buf_cap;
    uint8_t *buf = sess->cfg.rx_buf;
    size_t seg_b = sess->rx_count - seg_a;
    if (sess->rx_count <= sess->rx_off) {
        for (size_t i = seg_b; i > 0U; --i) {
            buf[seg_a + i - 1U] = buf[i - 1U];
        }
        memcpy(buf, buf + sess->rx_off, seg_a);
        sess->rx_off = 0U;
        return;
    }
    odx_buf_reverse(buf, sess->rx_off);
    odx_buf_reverse(buf + sess->rx_off, seg_a);
    odx_buf_reverse(buf, cap);
    sess->rx_off = 0U;
}

static uint16_t odx_session_rx_read_u16(const odx_session_t *sess, size_t wire_off) {
    size_t cap = sess->cfg.rx_buf_cap;
    size_t p0 = sess->rx_off + wire_off;
    if (p0 >= cap) { p0 -= cap; }
    size_t p1 = p0 + 1U;
    if (p1 >= cap) { p1 = 0U; }
    return (uint16_t)((uint16_t)sess->cfg.rx_buf[p0] | ((uint16_t)sess->cfg.rx_buf[p1] << 8U));
}

static uint32_t odx_session_rx_read_crc(const uint8_t *rx_buf, size_t cap, size_t tail_pos, uint8_t crc_sz) {
    uint32_t wire_crc = 0U;
    for (uint8_t i = 0U; i < crc_sz; ++i) {
        wire_crc |= ((uint32_t)rx_buf[tail_pos] << (8U * (uint8_t)(i & 3U)));
        if (++tail_pos >= cap) { tail_pos = 0U; }
    }
    return wire_crc;
}

static bool odx_session_rx_check_crc(odx_session_t *sess, const odx_hdr_t *hdr, odx_crc_profile_t prof,
                                     size_t *seg_a_io) {
    size_t cap = sess->cfg.rx_buf_cap;
    size_t body_len = (size_t)ODX_HDR_SIZE + (size_t)hdr->payload_len + (size_t)odx_hdr_addr_size(hdr->flags);
    odx_crc_fn_t crc_fn = odx_pipe_io_crc_fn(sess->cfg.io);
    if ((crc_fn != NULL) && (*seg_a_io < body_len)) {
        odx_session_rx_linearize(sess, *seg_a_io);
        *seg_a_io = sess->rx_count;
    }
    const uint8_t *rx_buf = sess->cfg.rx_buf;
    uint8_t crc_sz = odx_crc_profile_size(prof);
    uint32_t calc_crc =
        (body_len <= *seg_a_io)
            ? ((crc_fn != NULL) ? crc_fn(prof, rx_buf + sess->rx_off, body_len)
                                : odx_crc_compute(prof, rx_buf + sess->rx_off, body_len))
            : odx_crc_compute_2seg(prof, rx_buf + sess->rx_off, *seg_a_io, rx_buf, body_len - *seg_a_io);
    size_t tail_pos = sess->rx_off + body_len;
    if (tail_pos >= cap) { tail_pos -= cap; }
    uint32_t wire_crc = odx_session_rx_read_crc(rx_buf, cap, tail_pos, crc_sz);
    uint32_t mask = (crc_sz == 1U) ? 0xFFU : ((crc_sz == 2U) ? 0xFFFFU : 0xFFFFFFFFU);
    return (crc_sz != 0U) && ((calc_crc & mask) == (wire_crc & mask));
}

static void odx_session_handle_peer_boot(odx_session_t *sess, const odx_hdr_t *hdr) {
    if (!sess->has_peer) {
        sess->has_peer = true;
        sess->peer_node_id = hdr->node_id;
        sess->peer_boot_id = hdr->boot_id;
        return;
    }
    if (hdr->boot_id == sess->peer_boot_id) { return; }
    uint32_t old_boot = sess->peer_boot_id;
    sess->peer_boot_id = hdr->boot_id;
    sess->peer_node_id = hdr->node_id;
    sess->crc_negotiated = false;
    sess->crc_neg_staged = false;
    sess->crc_neg_profile = (uint8_t)sess->crc_profile;
    sess->crc_neg_strict = sess->strict_hd6;
    sess->peer_epoch_locked = false;
    sess->sbo_armed = false;
    sess->sbo_token = 0ULL;
    sess->pending_req.active = false;
    memset(sess->idemp_cache, 0, sizeof(sess->idemp_cache));
    odx_session_client_txn_on_reboot(sess);
    bool had_blob = sess->blob_rx.active;
    uint16_t btype = sess->blob_rx.blob_type;
    memset(&sess->blob_rx, 0, sizeof(sess->blob_rx));
    if (had_blob && (sess->cfg.callbacks != NULL) && (sess->cfg.callbacks->on_blob_abort != NULL)) {
        sess->cfg.callbacks->on_blob_abort(sess->cfg.app_ctx, btype, ODX_ERR_BAD_BOOT_ID);
    }
    sess->stats.peer_reboots++;
    if ((sess->cfg.callbacks != NULL) && (sess->cfg.callbacks->on_peer_reboot != NULL)) {
        sess->cfg.callbacks->on_peer_reboot(sess->cfg.app_ctx, hdr->node_id, old_boot, hdr->boot_id);
    }
}

static bool odx_hdr_is_bootstrap(const odx_hdr_t *hdr) {
    if ((hdr->msg_type == ODX_MSG_CMD_EXEC) || (hdr->msg_type == ODX_MSG_SCHEMA_REQ) ||
        (hdr->msg_type == ODX_MSG_SCHEMA_RESP) || (hdr->msg_type == ODX_MSG_ACK) || (hdr->msg_type == ODX_MSG_NACK)) {
        return hdr->schema_or_cmd == 0xFF00U;
    }
    return hdr->msg_type == ODX_MSG_HEARTBEAT;
}

static int odx_session_rx_decode_next(odx_session_t *sess, odx_channel_mode_t mode, odx_hdr_t *hdr,
                                      uint16_t *out_total_len, size_t *out_seg_a) {
    size_t cap = sess->cfg.rx_buf_cap;
    uint8_t *rx_buf = sess->cfg.rx_buf;
    size_t seg_a = (sess->rx_off + sess->rx_count <= cap) ? sess->rx_count : (cap - sess->rx_off);
    uint8_t b0 = rx_buf[sess->rx_off];
    uint8_t b1 = rx_buf[((sess->rx_off + 1U) < cap) ? (sess->rx_off + 1U) : 0U];
    if ((b0 != 0x4FU) || (b1 != 0x58U)) {
        odx_session_rx_drop(sess, 1U);
        sess->stats.resync_bytes++;
        return 1;
    }
    if (sess->rx_count < ODX_HDR_SIZE) { return -1; }
    const uint8_t *hdr_ptr = rx_buf + sess->rx_off;
    uint8_t hdr_raw[ODX_HDR_SIZE];
    if (seg_a < ODX_HDR_SIZE) {
        memcpy(hdr_raw, hdr_ptr, seg_a);
        memcpy(hdr_raw + seg_a, rx_buf, ODX_HDR_SIZE - seg_a);
        hdr_ptr = hdr_raw;
    }
    if ((odx_hdr_decode(hdr_ptr, hdr) != ODX_OK) ||
        (odx_frame_validate_header(hdr, mode, sess->effective_max_frame) != ODX_OK)) {
        sess->stats.frames_bad_header++;
        sess->stats.resync_bytes++;
        odx_session_rx_drop(sess, 1U);
        return 1;
    }
    *out_total_len = (uint16_t)odx_hdr_total_frame_len(hdr);
    *out_seg_a = seg_a;
    return (sess->rx_count < (size_t)*out_total_len) ? -1 : 0;
}

static bool odx_session_rx_check_addr(odx_session_t *sess, const odx_hdr_t *hdr, uint16_t total_len, bool *abort_rx) {
    if ((hdr->flags & ODX_FLAG_ADDRESSED) == 0U) { return true; }
    uint16_t dst_node_id = odx_session_rx_read_u16(sess, (size_t)ODX_HDR_SIZE + (size_t)hdr->payload_len);
    if (dst_node_id == 0U) {
        sess->stats.frames_bad_node++;
        odx_session_rx_drop(sess, total_len);
        odx_session_emit_err(sess, ODX_ERR_BAD_NODE_ID, hdr);
        if (!sess->rx_parsing) { *abort_rx = true; }
        return false;
    }
    if ((dst_node_id != ODX_NODE_ID_BROADCAST) && (dst_node_id != sess->cfg.node_id)) {
        odx_session_rx_drop(sess, total_len);
        return false;
    }
    return true;
}

static bool odx_session_rx_fallback_crc_ok(const odx_session_t *sess, const odx_hdr_t *hdr, uint16_t total_len,
                                           bool is_hb, bool is_boot) {
    bool is_new_boot = (!sess->has_peer || (hdr->boot_id != sess->peer_boot_id));
    bool hb_ok = (sess->crc_negotiated || sess->peer_epoch_locked) ? (is_new_boot && (is_hb || is_boot))
                                                                   : ((is_hb && is_new_boot) || is_boot);
    return (total_len <= 659U) && hb_ok;
}

static bool odx_session_rx_check_prof(odx_session_t *sess, const odx_hdr_t *hdr, uint16_t total_len,
                                      odx_crc_profile_t frame_prof, bool is_hb, bool is_boot) {
    if (frame_prof == sess->crc_profile) { return true; }
    if ((frame_prof == ODX_CRC32C) && odx_session_rx_fallback_crc_ok(sess, hdr, total_len, is_hb, is_boot)) {
        return true;
    }
    sess->stats.frames_bad_crc++;
    sess->stats.resync_bytes++;
    odx_session_rx_drop(sess, 1U);
    odx_session_emit_err(sess, ODX_ERR_BAD_CRC, hdr);
    return false;
}

static void odx_session_rx_extract_pl(odx_session_t *sess, const odx_hdr_t *hdr, size_t seg_a, uint16_t total_len,
                                      bool is_dgram, const uint8_t **raw_frame, const uint8_t **payload) {
    uint8_t *rx_buf = sess->cfg.rx_buf;
    if (seg_a >= (size_t)total_len) {
        *raw_frame = rx_buf + sess->rx_off;
        *payload = (hdr->payload_len > 0U) ? (*raw_frame + ODX_HDR_SIZE) : NULL;
    } else if (!is_dgram && (hdr->payload_len == 0U)) {
        *payload = NULL;
    } else if (!is_dgram && (seg_a >= ((size_t)ODX_HDR_SIZE + (size_t)hdr->payload_len))) {
        *payload = rx_buf + sess->rx_off + ODX_HDR_SIZE;
    } else if (!is_dgram && (seg_a <= ODX_HDR_SIZE)) {
        *payload = rx_buf + (ODX_HDR_SIZE - seg_a);
    } else {
        odx_session_rx_linearize(sess, seg_a);
        *raw_frame = rx_buf;
        *payload = (hdr->payload_len > 0U) ? (rx_buf + ODX_HDR_SIZE) : NULL;
    }
}

static bool odx_session_rx_node_ok(const odx_session_t *sess, const odx_hdr_t *hdr) {
    bool exp_ok = (sess->cfg.expected_node_id == ODX_NODE_ID_ANY) || (hdr->node_id == sess->cfg.expected_node_id);
    return exp_ok && (!sess->has_peer || (hdr->node_id == sess->peer_node_id));
}

static void odx_session_rx_maybe_commit_crc(odx_session_t *sess, odx_crc_profile_t frame_prof, bool node_ok,
                                            bool is_hb_or_boot, bool is_dgram) {
    if (sess->crc_neg_staged && node_ok && !is_hb_or_boot && (!is_dgram || (frame_prof == sess->crc_neg_profile))) {
        odx_session_commit_staged_crc(sess);
    }
}

static bool odx_session_rx_accept_node_prof(odx_session_t *sess, const odx_hdr_t *hdr, uint16_t total_len,
                                            odx_crc_profile_t frame_prof, int *out_rc) {
    bool is_hb = (hdr->msg_type == ODX_MSG_HEARTBEAT);
    bool is_boot = !is_hb && odx_hdr_is_bootstrap(hdr);
    bool is_dgram = odx_msg_type_is_dgram(hdr->msg_type);
    bool node_ok = odx_session_rx_node_ok(sess, hdr);
    odx_session_rx_maybe_commit_crc(sess, frame_prof, node_ok, is_hb || is_boot, is_dgram);
    if (!odx_session_rx_check_prof(sess, hdr, total_len, frame_prof, is_hb, is_boot)) {
        *out_rc = sess->rx_parsing ? 1 : -2;
        return false;
    }
    if (!node_ok) {
        sess->stats.frames_bad_node++;
        odx_session_rx_drop(sess, total_len);
        odx_session_emit_err(sess, ODX_ERR_BAD_NODE_ID, hdr);
        *out_rc = sess->rx_parsing ? 1 : -2;
        return false;
    }
    return true;
}

static void odx_session_rx_lock_epoch(odx_session_t *sess, const odx_hdr_t *hdr, bool is_dgram) {
    if (!odx_hdr_is_bootstrap(hdr) && !is_dgram) { sess->peer_epoch_locked = true; }
}

static bool odx_session_rx_verify_crc(odx_session_t *sess, const odx_hdr_t *hdr, odx_crc_profile_t frame_prof,
                                      size_t *seg_a, int *out_rc) {
    if (odx_session_rx_check_crc(sess, hdr, frame_prof, seg_a)) { return true; }
    sess->stats.frames_bad_crc++;
    sess->stats.resync_bytes++;
    odx_session_rx_drop(sess, 1U);
    odx_session_emit_err(sess, ODX_ERR_BAD_CRC, NULL);
    *out_rc = sess->rx_parsing ? 1 : -2;
    return false;
}

static int odx_session_rx_step(odx_session_t *sess, odx_channel_mode_t mode, uint32_t now_ms) {
    odx_hdr_t hdr;
    uint16_t total_len = 0U;
    size_t seg_a = 0U;
    int dec_rc = odx_session_rx_decode_next(sess, mode, &hdr, &total_len, &seg_a);
    if (dec_rc != 0) { return dec_rc; }

    odx_crc_profile_t frame_prof = odx_flags_get_crc_profile(hdr.flags);
    int rej_rc = 1;
    if (!odx_session_rx_verify_crc(sess, &hdr, frame_prof, &seg_a, &rej_rc)) { return rej_rc; }
    bool abort_rx = false;
    if (!odx_session_rx_check_addr(sess, &hdr, total_len, &abort_rx)) { return abort_rx ? -2 : 1; }
    if (!odx_session_rx_accept_node_prof(sess, &hdr, total_len, frame_prof, &rej_rc)) { return rej_rc; }
    sess->last_rx_ms = now_ms;
    sess->hb_waiting_ack = false;
    sess->stats.frames_rx_ok++;
    odx_session_handle_peer_boot(sess, &hdr);
    if (!sess->rx_parsing) { return -2; }

    bool is_dgram = odx_msg_type_is_dgram(hdr.msg_type);
    odx_session_rx_lock_epoch(sess, &hdr, is_dgram);
    const uint8_t *raw_frame = NULL;
    const uint8_t *payload = NULL;
    odx_session_rx_extract_pl(sess, &hdr, seg_a, total_len, is_dgram, &raw_frame, &payload);
    if (is_dgram) {
        if (sess->cfg.on_dgram_frame != NULL) {
            sess->cfg.on_dgram_frame(sess->cfg.app_ctx, raw_frame, total_len, now_ms);
        }
    } else {
        odx_session_dispatch_frame(sess, &hdr, payload, now_ms, frame_prof);
    }
    if (!sess->rx_parsing) { return -2; }
    odx_session_rx_drop(sess, total_len);
    return 1;
}

bool odx_session_parse_rx(odx_session_t *sess, uint32_t now_ms) {
    if (sess->rx_parsing) { return true; }
    sess->rx_parsing = true;
    odx_channel_mode_t mode = sess->cfg.allow_dgram_frames ? ODX_CHANNEL_UNIFIED : ODX_CHANNEL_PIPE;
    while (sess->rx_count >= 2U) {
        int rc = odx_session_rx_step(sess, mode, now_ms);
        if (rc == -2) { return false; }
        if (rc < 0) { break; }
    }
    if (sess->rx_count == 0U) { sess->rx_off = 0U; }
    sess->rx_parsing = false;
    return true;
}
