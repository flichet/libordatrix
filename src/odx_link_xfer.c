/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_link_internal.h"
#include "odx_session_internal.h"

#include <string.h>

#include "ordatrix/odx_blob.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"

static uint32_t odx_link_xfer_now_ms(const odx_link_t *link) {
    if ((link->session.cfg.io != NULL) && (link->session.cfg.io->get_tick_ms != NULL)) {
        return link->session.cfg.io->get_tick_ms(link->session.cfg.io_ctx);
    }
    if (link->has_poll_clock) { return link->last_now_ms; }
    return link->session.has_clock ? link->session.last_poll_ms : 0U;
}

static uint32_t odx_link_xfer_timeout_ms(const odx_link_t *link) {
    return (link->session.cfg.req_timeout_ms > 0U) ? link->session.cfg.req_timeout_ms : ODX_DEFAULT_REQ_TIMEOUT_MS;
}

static odx_status_t odx_send_single_buf(odx_link_t *link, uint16_t target_id, const uint8_t *data, uint16_t len,
                                        odx_cmd_done_fn_t on_done, void *user_ctx) {
    int slot = -1;
    if (on_done != NULL) {
        for (int i = 0; i < (int)ODX_LINK_MAX_PENDING_SINGLE; ++i) {
            if (!link->pending_singles[i].active) {
                slot = i;
                break;
            }
        }
        if (slot < 0) { return ODX_ERR_TX_BUSY; }
    }
    uint32_t used_req = odx_session_alloc_req_id(&link->session);
    uint32_t now_ms = odx_link_xfer_now_ms(link);
    if (slot >= 0) {
        link->pending_singles[slot].active = true;
        link->pending_singles[slot].entry_id = target_id;
        link->pending_singles[slot].req_id = used_req;
        link->pending_singles[slot].sent_ms = now_ms;
        link->pending_singles[slot].timeout_ms = odx_link_xfer_timeout_ms(link);
        link->pending_singles[slot].on_done = on_done;
        link->pending_singles[slot].user_ctx = user_ctx;
    }
    odx_status_t st = odx_session_send_frame(&link->session, ODX_MSG_BUF_SINGLE, ODX_FLAG_NONE, used_req, now_ms,
                                             target_id, data, len);
    if ((st != ODX_OK) && (slot >= 0) && link->pending_singles[slot].active &&
        (link->pending_singles[slot].req_id == used_req)) {
        memset(&link->pending_singles[slot], 0, sizeof(link->pending_singles[slot]));
    }
    return st;
}

typedef struct {
    uint16_t target_id;
    const uint8_t *data;
    uint32_t total_len;
    odx_buf_reader_fn_t reader;
    void *reader_ctx;
    odx_cmd_done_fn_t on_done;
    void *user_ctx;
} odx_long_xfer_spec_t;

static odx_status_t odx_start_long_xfer(odx_link_t *link, const odx_long_xfer_spec_t *spec) {
    if (link->tx_xfer.active) { return ODX_ERR_BUSY; }

    uint32_t xfer_id = ++link->next_xfer_id;
    if (xfer_id == 0U) { xfer_id = ++link->next_xfer_id; }
    uint32_t req_id = odx_session_alloc_req_id(&link->session);
    uint32_t now_ms = odx_link_xfer_now_ms(link);
    bool deferred = (spec->reader != NULL);
    uint32_t start_crc = deferred ? 0U : odx_pipe_io_crc(link->session.cfg.io, ODX_CRC32C, spec->data, spec->total_len);

    memset(&link->tx_xfer, 0, sizeof(link->tx_xfer));
    link->tx_xfer.active = true;
    link->tx_xfer.wait_start_ack = true;
    link->tx_xfer.use_reader = deferred;
    link->tx_xfer.entry_id = spec->target_id;
    link->tx_xfer.xfer_id = xfer_id;
    link->tx_xfer.req_id = req_id;
    link->tx_xfer.total_len = spec->total_len;
    link->tx_xfer.total_crc = deferred ? odx_crc32c_init() : start_crc;
    link->tx_xfer.sent_ms = now_ms;
    link->tx_xfer.timeout_ms = odx_link_xfer_timeout_ms(link);
    link->tx_xfer.data = spec->data;
    link->tx_xfer.reader = spec->reader;
    link->tx_xfer.reader_ctx = spec->reader_ctx;
    link->tx_xfer.on_done = spec->on_done;
    link->tx_xfer.user_ctx = spec->user_ctx;

    uint8_t buf[ODX_BLOB_START_HDR_SIZE];
    odx_le_write_u32(&buf[0], spec->total_len);
    odx_le_write_u32(&buf[4], start_crc);
    uint16_t flags = deferred ? ODX_FLAG_DEFERRED_CRC : ODX_FLAG_NONE;
    odx_status_t st = odx_session_send_frame(&link->session, ODX_MSG_BLOB_START, flags, req_id, now_ms, spec->target_id,
                                             buf, (uint16_t)sizeof(buf));
    if ((st != ODX_OK) && link->tx_xfer.active && (link->tx_xfer.xfer_id == xfer_id)) {
        memset(&link->tx_xfer, 0, sizeof(link->tx_xfer));
    }
    return st;
}

odx_status_t odx_send_buf(odx_link_t *link, uint16_t target_id, const uint8_t *data, uint32_t len, uint8_t qos,
                          odx_cmd_done_fn_t on_done, void *user_ctx) {
    (void)qos;
    if ((link == NULL) || !link->has_pipe || ((len > 0U) && (data == NULL)) || (target_id < ODX_LINK_MIN_USER_ID) ||
        (target_id > ODX_LINK_MAX_USER_ID)) {
        return ODX_ERR_INVALID_ARG;
    }
    if (len > (uint32_t)ODX_MAX_BLOB_SIZE) { return ODX_ERR_MTU_EXCEEDED; }
    if (len <= (uint32_t)link->session.effective_max_payload) {
        return odx_send_single_buf(link, target_id, data, (uint16_t)len, on_done, user_ctx);
    }
    const odx_long_xfer_spec_t spec = {target_id, data, len, NULL, NULL, on_done, user_ctx};
    return odx_start_long_xfer(link, &spec);
}

static int odx_alloc_single_slot(const odx_link_t *link) {
    for (int i = 0; i < (int)ODX_LINK_MAX_PENDING_SINGLE; ++i) {
        if (!link->pending_singles[i].active) { return i; }
    }
    return -1;
}

static void odx_stage_pending_single(odx_link_t *link, int slot, const odx_long_xfer_spec_t *spec, uint32_t used_req,
                                     uint32_t now_ms) {
    if (slot < 0) { return; }
    link->pending_singles[slot].active = true;
    link->pending_singles[slot].entry_id = spec->target_id;
    link->pending_singles[slot].req_id = used_req;
    link->pending_singles[slot].sent_ms = now_ms;
    link->pending_singles[slot].timeout_ms = odx_link_xfer_timeout_ms(link);
    link->pending_singles[slot].on_done = spec->on_done;
    link->pending_singles[slot].user_ctx = spec->user_ctx;
}

static odx_status_t odx_read_single_payload(const odx_long_xfer_spec_t *spec, uint8_t *dst, uint16_t plen,
                                            odx_session_t *sess) {
    int32_t got = spec->reader(spec->reader_ctx, 0U, dst, plen);
    if ((got < 0) || ((uint32_t)got != spec->total_len)) {
        odx_session_tx_cancel(sess);
        return (got < 0) ? (odx_status_t)got : ODX_ERR_INCOMPLETE;
    }
    return ODX_OK;
}

static odx_status_t odx_send_single_reader(odx_link_t *link, const odx_long_xfer_spec_t *spec) {
    int slot = -1;
    if (spec->on_done != NULL) {
        slot = odx_alloc_single_slot(link);
        if (slot < 0) { return ODX_ERR_TX_BUSY; }
    }
    uint16_t plen = (uint16_t)spec->total_len;
    uint32_t now_ms = odx_link_xfer_now_ms(link);
    odx_hdr_t hdr;
    uint8_t *dst = NULL;
    uint16_t frame_len = 0U;
    const odx_session_hdr_spec_t hspec = {ODX_MSG_BUF_SINGLE, ODX_FLAG_NONE, 0U,         now_ms,
                                          spec->target_id,    plen,          ODX_CRC32C, false};
    odx_status_t st = odx_session_tx_begin(&link->session, &hdr, &hspec, &dst, &frame_len);
    if (st != ODX_OK) { return st; }
    st = odx_read_single_payload(spec, dst, plen, &link->session);
    if (st != ODX_OK) { return st; }
    uint32_t used_req = odx_session_alloc_req_id(&link->session);
    hdr.seq_or_req_id = used_req;
    odx_stage_pending_single(link, slot, spec, used_req, now_ms);
    st = odx_session_tx_finish(&link->session, &hdr, dst, frame_len);
    if ((st != ODX_OK) && (slot >= 0) && link->pending_singles[slot].active &&
        (link->pending_singles[slot].req_id == used_req)) {
        memset(&link->pending_singles[slot], 0, sizeof(link->pending_singles[slot]));
    }
    return st;
}

odx_status_t odx_send_buf_reader(odx_link_t *link, uint16_t target_id, uint32_t total_len, odx_buf_reader_fn_t reader,
                                 void *reader_ctx, uint8_t qos, odx_cmd_done_fn_t on_done, void *user_ctx) {
    (void)qos;
    if ((link == NULL) || !link->has_pipe || (reader == NULL) || (target_id < ODX_LINK_MIN_USER_ID) ||
        (target_id > ODX_LINK_MAX_USER_ID)) {
        return ODX_ERR_INVALID_ARG;
    }
    if (total_len > (uint32_t)ODX_MAX_BLOB_SIZE) { return ODX_ERR_MTU_EXCEEDED; }
    if (total_len == 0U) { return odx_send_single_buf(link, target_id, NULL, 0U, on_done, user_ctx); }
    const odx_long_xfer_spec_t spec = {target_id, NULL, total_len, reader, reader_ctx, on_done, user_ctx};
    if (total_len <= (uint32_t)link->session.effective_max_payload) { return odx_send_single_reader(link, &spec); }
    return odx_start_long_xfer(link, &spec);
}

static void odx_xfer_finish_tx(odx_link_t *link, odx_status_t st, odx_nack_reason_t nack) {
    odx_cmd_done_fn_t cb = link->tx_xfer.on_done;
    void *ctx = link->tx_xfer.user_ctx;
    odx_cmd_result_t res;
    res.status = st;
    res.nack_reason = nack;
    res.cmd_id = link->tx_xfer.entry_id;
    res.req_id = link->tx_xfer.req_id;
    res.idempotent_hit = false;
    memset(&link->tx_xfer, 0, sizeof(link->tx_xfer));
    if (cb != NULL) { cb(ctx, &res); }
}

void odx_link_xfer_abort_tx(odx_link_t *link, odx_status_t status) {
    if (link == NULL) { return; }
    uint32_t snap_req[ODX_LINK_MAX_PENDING_SINGLE];
    for (size_t i = 0U; i < ODX_LINK_MAX_PENDING_SINGLE; ++i) {
        snap_req[i] = link->pending_singles[i].active ? link->pending_singles[i].req_id : 0U;
    }
    if (link->tx_xfer.active) { odx_xfer_finish_tx(link, status, ODX_NACK_NONE); }
    for (size_t i = 0U; i < ODX_LINK_MAX_PENDING_SINGLE; ++i) {
        if (link->pending_singles[i].active && (snap_req[i] != 0U) &&
            (link->pending_singles[i].req_id == snap_req[i])) {
            odx_cmd_done_fn_t cb = link->pending_singles[i].on_done;
            void *ctx = link->pending_singles[i].user_ctx;
            odx_cmd_result_t res;
            res.status = status;
            res.nack_reason = ODX_NACK_NONE;
            res.cmd_id = link->pending_singles[i].entry_id;
            res.req_id = link->pending_singles[i].req_id;
            res.idempotent_hit = false;
            memset(&link->pending_singles[i], 0, sizeof(link->pending_singles[i]));
            if (cb != NULL) { cb(ctx, &res); }
        }
    }
}

static bool odx_xfer_fill_chunk_payload(odx_link_t *link, uint32_t prev_off, uint16_t clen, uint8_t *frame_pl) {
    if (!link->tx_xfer.use_reader) {
        memcpy(&frame_pl[ODX_BLOB_CHUNK_HDR_SIZE], link->tx_xfer.data + prev_off, clen);
        return true;
    }
    int32_t got = link->tx_xfer.reader(link->tx_xfer.reader_ctx, prev_off, &frame_pl[ODX_BLOB_CHUNK_HDR_SIZE], clen);
    if ((got < 0) || ((uint32_t)got != (uint32_t)clen)) {
        odx_status_t err = (got < 0) ? (odx_status_t)got : ODX_ERR_INCOMPLETE;
        odx_session_tx_cancel(&link->session);
        (void)odx_session_send_blob_abort(&link->session, link->tx_xfer.entry_id, err, NULL);
        odx_xfer_finish_tx(link, err, ODX_NACK_NONE);
        return false;
    }
    link->tx_xfer.total_crc = odx_crc32c_update(link->tx_xfer.total_crc, &frame_pl[ODX_BLOB_CHUNK_HDR_SIZE], clen);
    return true;
}

static void odx_link_xfer_send_chunk(odx_link_t *link, uint32_t now_ms, uint32_t xfer_id) {
    uint16_t chunk_cap = (uint16_t)(link->session.effective_max_payload - ODX_BLOB_CHUNK_HDR_SIZE);
    uint32_t rem = link->tx_xfer.total_len - link->tx_xfer.offset;
    uint16_t clen = (rem > (uint32_t)chunk_cap) ? chunk_cap : (uint16_t)rem;
    uint16_t total_pl = (uint16_t)(ODX_BLOB_CHUNK_HDR_SIZE + clen);
    uint32_t prev_off = link->tx_xfer.offset;
    odx_hdr_t hdr;
    uint8_t *frame_pl = NULL;
    uint16_t frame_len = 0U;
    const odx_session_hdr_spec_t hspec = {ODX_MSG_BLOB_CHUNK,     ODX_FLAG_NONE, 0U,         now_ms,
                                          link->tx_xfer.entry_id, total_pl,      ODX_CRC32C, false};
    odx_status_t st = odx_session_tx_begin(&link->session, &hdr, &hspec, &frame_pl, &frame_len);
    if (st != ODX_OK) {
        if (st != ODX_ERR_TX_BUSY) { odx_xfer_finish_tx(link, st, ODX_NACK_NONE); }
        return;
    }
    odx_le_write_u32(&frame_pl[0], prev_off);
    odx_le_write_u16(&frame_pl[4], clen);
    odx_le_write_u16(&frame_pl[6], 0U);
    uint32_t prev_crc = link->tx_xfer.total_crc;
    if (!odx_xfer_fill_chunk_payload(link, prev_off, clen, frame_pl)) { return; }

    uint32_t req = odx_session_alloc_req_id(&link->session);
    hdr.seq_or_req_id = req;
    link->tx_xfer.req_id = req;
    link->tx_xfer.offset = prev_off + (uint32_t)clen;
    link->tx_xfer.sent_ms = now_ms;
    link->tx_xfer.wait_chunk_ack = true;
    st = odx_session_tx_finish(&link->session, &hdr, frame_pl, frame_len);
    if ((st != ODX_OK) && link->tx_xfer.active && (link->tx_xfer.xfer_id == xfer_id)) {
        link->tx_xfer.wait_chunk_ack = false;
        if (st != ODX_ERR_TX_BUSY) {
            odx_xfer_finish_tx(link, st, ODX_NACK_NONE);
        } else {
            link->tx_xfer.offset = prev_off;
            link->tx_xfer.total_crc = prev_crc;
        }
    }
}

static bool odx_link_xfer_tx_ready(const odx_link_t *link) {
    if (link->tx_xfer.wait_start_ack || link->tx_xfer.wait_chunk_ack || link->tx_xfer.wait_finish_ack) { return false; }
    if ((link->session.tx_count > 0U) || odx_session_txn_busy(&link->session)) { return false; }
    return (link->session.cfg.tx_buf_cap - link->session.tx_count) >= (size_t)link->session.effective_max_frame;
}

static void odx_link_xfer_send_finish(odx_link_t *link, uint32_t now_ms, uint32_t xfer_id) {
    uint32_t fin_crc =
        link->tx_xfer.use_reader ? odx_crc32c_finalize(link->tx_xfer.total_crc) : link->tx_xfer.total_crc;
    uint32_t req = odx_session_alloc_req_id(&link->session);
    uint8_t fin_pl[ODX_BLOB_FINISH_HDR_SIZE];
    odx_le_write_u32(&fin_pl[0], link->tx_xfer.total_len);
    odx_le_write_u32(&fin_pl[4], fin_crc);
    link->tx_xfer.req_id = req;
    link->tx_xfer.sent_ms = now_ms;
    link->tx_xfer.wait_finish_ack = true;
    odx_status_t st = odx_session_send_frame(&link->session, ODX_MSG_BLOB_FINISH, ODX_FLAG_NONE, req, now_ms,
                                             link->tx_xfer.entry_id, fin_pl, (uint16_t)sizeof(fin_pl));
    if ((st != ODX_OK) && link->tx_xfer.active && (link->tx_xfer.xfer_id == xfer_id)) {
        link->tx_xfer.wait_finish_ack = false;
        if (st != ODX_ERR_TX_BUSY) { odx_xfer_finish_tx(link, st, ODX_NACK_NONE); }
    }
}

static void odx_link_xfer_poll_tx(odx_link_t *link, uint32_t now_ms) {
    if (!link->tx_xfer.active) { return; }
    if ((now_ms - link->tx_xfer.sent_ms) >= link->tx_xfer.timeout_ms) {
        uint16_t eid = link->tx_xfer.entry_id;
        uint32_t xid = link->tx_xfer.xfer_id;
        (void)odx_session_send_blob_abort(&link->session, eid, ODX_ERR_TIMEOUT, NULL);
        if (link->tx_xfer.active && (link->tx_xfer.xfer_id == xid)) {
            odx_xfer_finish_tx(link, ODX_ERR_TIMEOUT, ODX_NACK_NONE);
        }
        return;
    }
    if (!odx_link_xfer_tx_ready(link)) { return; }
    uint32_t xfer_id = link->tx_xfer.xfer_id;
    if (link->tx_xfer.offset < link->tx_xfer.total_len) {
        odx_link_xfer_send_chunk(link, now_ms, xfer_id);
        return;
    }
    odx_link_xfer_send_finish(link, now_ms, xfer_id);
}

static void odx_link_xfer_expire_single(odx_link_t *link, size_t i) {
    odx_cmd_done_fn_t cb = link->pending_singles[i].on_done;
    void *ctx = link->pending_singles[i].user_ctx;
    odx_cmd_result_t res;
    res.status = ODX_ERR_TIMEOUT;
    res.nack_reason = ODX_NACK_NONE;
    res.cmd_id = link->pending_singles[i].entry_id;
    res.req_id = link->pending_singles[i].req_id;
    res.idempotent_hit = false;
    memset(&link->pending_singles[i], 0, sizeof(link->pending_singles[i]));
    if (cb != NULL) { cb(ctx, &res); }
}

void odx_link_xfer_poll(odx_link_t *link, uint32_t now_ms) {
    if ((link == NULL) || !link->has_pipe) { return; }
    uint32_t expired_mask = 0U;
    for (size_t i = 0U; i < ODX_LINK_MAX_PENDING_SINGLE; ++i) {
        if (link->pending_singles[i].active &&
            ((now_ms - link->pending_singles[i].sent_ms) >= link->pending_singles[i].timeout_ms)) {
            expired_mask |= (uint32_t)(1U << i);
        }
    }
    for (size_t i = 0U; i < ODX_LINK_MAX_PENDING_SINGLE; ++i) {
        if (((expired_mask & (uint32_t)(1U << i)) != 0U) && link->pending_singles[i].active &&
            ((now_ms - link->pending_singles[i].sent_ms) >= link->pending_singles[i].timeout_ms)) {
            odx_link_xfer_expire_single(link, i);
        }
    }
    odx_link_xfer_poll_tx(link, now_ms);
}

static bool odx_xfer_parse_resp(const odx_hdr_t *hdr, const uint8_t *payload, uint16_t len, odx_status_t *r_st,
                                odx_nack_reason_t *r_nack) {
    *r_st = ODX_OK;
    *r_nack = ODX_NACK_NONE;
    if (hdr->msg_type == ODX_MSG_ACK) {
        if (len != 0U) {
            if ((payload == NULL) || (len != ODX_ACK_PAYLOAD_SIZE)) {
                *r_st = ODX_ERR_BAD_LENGTH;
            } else {
                int32_t raw_st = odx_le_read_i32(payload);
                *r_st = (raw_st > 0) ? ODX_ERR_INVALID_ARG : (odx_status_t)raw_st;
            }
        }
        return true;
    }
    if (hdr->msg_type == ODX_MSG_NACK) {
        *r_st = ODX_ERR_REJECTED;
        if ((payload != NULL) && (len == ODX_NACK_PAYLOAD_SIZE)) {
            *r_nack = odx_le_read_u16(&payload[0]);
            int32_t raw_st = odx_le_read_i32(&payload[4]);
            *r_st = (raw_st < 0) ? (odx_status_t)raw_st : ODX_ERR_REJECTED;
        }
        return true;
    }
    return false;
}

static bool odx_xfer_match_single(odx_link_t *link, const odx_hdr_t *hdr, odx_status_t r_st, odx_nack_reason_t r_nack) {
    for (size_t i = 0U; i < ODX_LINK_MAX_PENDING_SINGLE; ++i) {
        if (!link->pending_singles[i].active || (link->pending_singles[i].req_id != hdr->seq_or_req_id)) { continue; }
        odx_cmd_done_fn_t cb = link->pending_singles[i].on_done;
        void *ctx = link->pending_singles[i].user_ctx;
        odx_cmd_result_t res = {r_st, r_nack, link->pending_singles[i].entry_id, hdr->seq_or_req_id,
                                (hdr->flags & ODX_FLAG_IDEMPOTENT_HIT) != 0U};
        memset(&link->pending_singles[i], 0, sizeof(link->pending_singles[i]));
        if (cb != NULL) { cb(ctx, &res); }
        return true;
    }
    return false;
}

static bool odx_xfer_match_long(odx_link_t *link, const odx_hdr_t *hdr, odx_status_t r_st, odx_nack_reason_t r_nack) {
    if (!link->tx_xfer.active || (link->tx_xfer.req_id != hdr->seq_or_req_id)) { return false; }
    if (hdr->msg_type == ODX_MSG_NACK) {
        odx_xfer_finish_tx(link, r_st, r_nack);
        return true;
    }
    if (link->tx_xfer.wait_start_ack || link->tx_xfer.wait_chunk_ack) {
        link->tx_xfer.wait_start_ack = false;
        link->tx_xfer.wait_chunk_ack = false;
        if (r_st != ODX_OK) {
            odx_xfer_finish_tx(link, r_st, ODX_NACK_NONE);
        } else {
            link->tx_xfer.sent_ms = odx_link_xfer_now_ms(link);
        }
        return true;
    }
    if (link->tx_xfer.wait_finish_ack) {
        odx_xfer_finish_tx(link, r_st, ODX_NACK_NONE);
        return true;
    }
    return false;
}

bool odx_link_xfer_on_response(odx_link_t *link, const odx_hdr_t *hdr, const uint8_t *payload, uint16_t len) {
    if ((link == NULL) || (hdr == NULL) || ((hdr->flags & ODX_FLAG_IS_RESPONSE) == 0U)) { return false; }
    odx_status_t r_st = ODX_OK;
    odx_nack_reason_t r_nack = ODX_NACK_NONE;
    if (!odx_xfer_parse_resp(hdr, payload, len, &r_st, &r_nack)) { return false; }
    if (odx_xfer_match_single(link, hdr, r_st, r_nack)) { return true; }
    return odx_xfer_match_long(link, hdr, r_st, r_nack);
}

static uint16_t odx_link_resolve_xfer_target_id(const odx_link_t *link, const char *name) {
    if ((link == NULL) || (name == NULL) || (name[0] == '\0')) { return 0U; }
    uint16_t buf_id = 0U;
    for (uint16_t i = 0U; i < link->entry_count; ++i) {
        const odx_link_entry_t *e = &link->cfg.entries[i];
        if (strcmp(e->name, name) != 0) { continue; }
        if (e->kind == (uint8_t)ODX_LINK_KIND_BLOB) { return e->id; }
        if (e->kind == (uint8_t)ODX_LINK_KIND_BUF) { buf_id = e->id; }
    }
    return (buf_id != 0U) ? buf_id : odx_link_name_id(name);
}

odx_status_t odx_send(odx_link_t *link, const char *name, const uint8_t *data, uint32_t len, odx_cmd_done_fn_t on_done,
                      void *user_ctx) {
    uint16_t id = odx_link_resolve_xfer_target_id(link, name);
    if (id == 0U) { return ODX_ERR_INVALID_ARG; }
    return odx_send_buf(link, id, data, len, ODX_QOS_BULK, on_done, user_ctx);
}

odx_status_t odx_send_reader(odx_link_t *link, const char *name, uint32_t total_len, odx_buf_reader_fn_t reader,
                             void *reader_ctx, odx_cmd_done_fn_t on_done, void *user_ctx) {
    uint16_t id = odx_link_resolve_xfer_target_id(link, name);
    if (id == 0U) { return ODX_ERR_INVALID_ARG; }
    return odx_send_buf_reader(link, id, total_len, reader, reader_ctx, ODX_QOS_BULK, on_done, user_ctx);
}
