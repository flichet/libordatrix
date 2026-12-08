/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_link_internal.h"

#include <string.h>

#include "ordatrix/odx_endian.h"

#if defined(__GNUC__) || defined(__clang__)
#define ODX_LINK_NOINLINE_ __attribute__((noinline))
#else
#define ODX_LINK_NOINLINE_
#endif

static odx_status_t odx_link_param_get_kv(odx_cbor_dec_t *dec, const char *k, size_t klen, uint8_t *seen,
                                          uint16_t *got_id, odx_link_val_t *out_val) {
    if (odx_link_key_eq(k, klen, "id")) {
        if ((*seen & 1U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        *seen |= 1U;
        return odx_link_dec_u16_key(dec, got_id);
    }
    if (odx_link_key_eq(k, klen, "val")) {
        if ((*seen & 2U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        *seen |= 2U;
        return odx_link_dec_cbor_val(dec, ODX_VAL_NONE, out_val);
    }
    return odx_cbor_dec_skip(dec);
}

static odx_status_t odx_link_decode_param_get_resp(const uint8_t *payload, uint16_t len, uint16_t expect_id,
                                                   odx_link_val_t *out_val) {
    if ((payload == NULL) || (len == 0U)) { return ODX_ERR_BAD_LENGTH; }
    odx_cbor_dec_t dec;
    odx_cbor_dec_init(&dec, payload, len);
    size_t pairs = 0U;
    odx_status_t st = odx_cbor_dec_get_map(&dec, &pairs);
    if (st != ODX_OK) { return st; }
    uint8_t seen = 0U;
    uint16_t got_id = 0U;
    for (size_t i = 0U; i < pairs; ++i) {
        const char *k = NULL;
        size_t klen = 0U;
        st = odx_cbor_dec_get_text(&dec, &k, &klen);
        if (st == ODX_OK) { st = odx_link_param_get_kv(&dec, k, klen, &seen, &got_id, out_val); }
        if (st != ODX_OK) { return st; }
    }
    if (odx_cbor_dec_remaining(&dec) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
    if (seen != 3U) { return ODX_ERR_CBOR_MISSING; }
    return (got_id == expect_id) ? ODX_OK : ODX_ERR_SCHEMA_UNKNOWN;
}

static odx_status_t odx_link_decode_hello_resp(const uint8_t *payload, uint16_t len, uint16_t expect_node_id,
                                               odx_link_hello_info_t *info) {
    return odx_link_decode_hello_fields(payload, len, expect_node_id, info);
}

static ODX_LINK_NOINLINE_ void odx_link_dispatch_hello_resp(odx_link_t *link, const odx_hdr_t *hdr,
                                                            const uint8_t *payload, uint16_t len, bool do_neg,
                                                            odx_link_hello_fn_t hl_cb, void *cb_ctx) {
    odx_link_hello_info_t info;
    memset(&info, 0, sizeof(info));
    odx_status_t st = (hdr->schema_or_cmd == ODX_LINK_SYS_HELLO)
                          ? odx_link_decode_hello_resp(payload, len, hdr->node_id, &info)
                          : ODX_ERR_BAD_MSG_TYPE;
    if (st == ODX_OK) {
        link->remote_dgram_ep = info.dgram_ep;
        if (do_neg && ((info.peer_dgram_max_frame > 0U) || (info.peer_pipe_max_frame > 0U))) {
            st = odx_link_apply_negotiation(link, info.peer_dgram_max_frame, info.peer_pipe_max_frame, info.crc_profile,
                                            info.strict_hd6, true);
        }
    }
    if ((st == ODX_OK) && odx_link_transport_ready(link)) { link->circuit_tripped = false; }
    if (hl_cb != NULL) { hl_cb(cb_ctx, st, (st == ODX_OK) ? &info : NULL); }
}

void odx_link_emit_one_browse_item(odx_cbor_dec_t *dec, odx_link_browse_item_fn_t br_item, void *cb_ctx) {
    odx_link_remote_item_t item;
    if (odx_link_decode_browse_item(dec, &item) == ODX_OK) { br_item(cb_ctx, &item); }
}

static odx_status_t odx_link_check_enum_dup(const uint8_t *items_ptr, size_t items_rem, uint8_t j, int64_t iv,
                                            const char *iname, size_t ilen) {
    odx_cbor_dec_t prev_dec;
    odx_cbor_dec_init(&prev_dec, items_ptr, items_rem);
    for (uint8_t k_idx = 0U; k_idx < j; ++k_idx) {
        int64_t pv = 0;
        const char *pname = NULL;
        size_t plen = 0U;
        (void)odx_cbor_dec_get_int(&prev_dec, &pv);
        (void)odx_cbor_dec_get_text(&prev_dec, &pname, &plen);
        if ((pv == iv) || ((plen == ilen) && (memcmp(pname, iname, ilen) == 0))) { return ODX_ERR_REJECTED; }
    }
    return ODX_OK;
}

static odx_status_t odx_link_parse_one_enum_item(odx_cbor_dec_t *dec, const uint8_t *items_base, size_t items_rem,
                                                 uint8_t idx) {
    int64_t iv = 0;
    const char *iname = NULL;
    size_t ilen = 0U;
    odx_status_t st = odx_cbor_dec_get_int(dec, &iv);
    if (st == ODX_OK) { st = odx_cbor_dec_get_text(dec, &iname, &ilen); }
    if (st != ODX_OK) { return st; }
    if ((ilen == 0U) || (ilen >= (size_t)ODX_LINK_REMOTE_NAME_MAX)) {
        return (ilen >= (size_t)ODX_LINK_REMOTE_NAME_MAX) ? ODX_ERR_BAD_LENGTH : ODX_ERR_CBOR_SYNTAX;
    }
    if (memchr(iname, '\0', ilen) != NULL) { return ODX_ERR_CBOR_SYNTAX; }
    return odx_link_check_enum_dup(items_base, items_rem, idx, iv, iname, ilen);
}

static odx_status_t odx_link_parse_enum_items(odx_cbor_dec_t *dec, const uint8_t *payload, uint16_t len,
                                              size_t *out_items_off, uint8_t *out_count) {
    size_t elems = 0U;
    odx_status_t st = odx_cbor_dec_get_array(dec, &elems);
    if (st != ODX_OK) { return st; }
    if ((elems < 2U) || ((elems % 2U) != 0U) || ((elems / 2U) > (size_t)ODX_ENUM_MAX_ITEMS)) {
        return ODX_ERR_REJECTED;
    }
    *out_items_off = dec->offset;
    *out_count = (uint8_t)(elems / 2U);
    for (uint8_t j = 0U; j < *out_count; ++j) {
        st = odx_link_parse_one_enum_item(dec, payload + *out_items_off, (size_t)len - *out_items_off, j);
        if (st != ODX_OK) { return st; }
    }
    return ODX_OK;
}

static odx_status_t odx_link_parse_enum_name(odx_cbor_dec_t *dec, const char **out_name, size_t *out_nlen) {
    odx_status_t st = odx_cbor_dec_get_text(dec, out_name, out_nlen);
    if (st != ODX_OK) { return st; }
    if (*out_nlen >= (size_t)ODX_ENUM_NAME_MAX) { return ODX_ERR_BAD_LENGTH; }
    if ((*out_nlen == 0U) || (memchr(*out_name, '\0', *out_nlen) != NULL)) { return ODX_ERR_CBOR_SYNTAX; }
    return ODX_OK;
}

typedef struct {
    const char **name;
    size_t *nlen;
    size_t *items_off;
    uint8_t *count;
} odx_enum_parse_out_t;

static odx_status_t odx_link_parse_enum_kv(odx_cbor_dec_t *dec, const uint8_t *payload, uint16_t len, uint8_t *seen,
                                           const odx_enum_parse_out_t *out) {
    const char *k = NULL;
    size_t klen = 0U;
    odx_status_t st = odx_cbor_dec_get_text(dec, &k, &klen);
    if (st != ODX_OK) { return st; }
    if (odx_link_key_eq(k, klen, "name")) {
        if ((*seen & 1U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        *seen |= 1U;
        return odx_link_parse_enum_name(dec, out->name, out->nlen);
    }
    if (odx_link_key_eq(k, klen, "items")) {
        if ((*seen & 2U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        *seen |= 2U;
        return odx_link_parse_enum_items(dec, payload, len, out->items_off, out->count);
    }
    return odx_cbor_dec_skip(dec);
}

static ODX_LINK_NOINLINE_ odx_status_t odx_link_parse_enum_resp(const uint8_t *payload, uint16_t len,
                                                                const char **out_name, size_t *out_nlen,
                                                                size_t *out_items_off, uint8_t *out_count) {
    if ((payload == NULL) || (len == 0U)) { return ODX_ERR_BAD_LENGTH; }
    odx_cbor_dec_t dec;
    odx_cbor_dec_init(&dec, payload, len);
    size_t pairs = 0U;
    odx_status_t st = odx_cbor_dec_get_map(&dec, &pairs);
    if (st != ODX_OK) { return st; }
    uint8_t seen = 0U;
    const odx_enum_parse_out_t out = {out_name, out_nlen, out_items_off, out_count};
    for (size_t i = 0U; i < pairs; ++i) {
        st = odx_link_parse_enum_kv(&dec, payload, len, &seen, &out);
        if (st != ODX_OK) { return st; }
    }
    if (odx_cbor_dec_remaining(&dec) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
    return (seen == 3U) ? ODX_OK : ODX_ERR_CBOR_MISSING;
}

static ODX_LINK_NOINLINE_ void odx_link_dispatch_enum_resp(const odx_hdr_t *hdr, const uint8_t *payload, uint16_t len,
                                                           uint16_t enum_id, odx_link_enum_item_fn_t on_item,
                                                           odx_link_enum_done_fn_t on_done, void *cb_ctx) {
    const char *type_name = NULL;
    size_t type_len = 0U;
    size_t items_off = 0U;
    uint8_t count = 0U;
    odx_status_t st = (hdr->schema_or_cmd == (uint16_t)(ODX_LINK_SYS_ENUM_BASE | enum_id))
                          ? odx_link_parse_enum_resp(payload, len, &type_name, &type_len, &items_off, &count)
                          : ODX_ERR_BAD_MSG_TYPE;
    if ((st == ODX_OK) && (on_item != NULL)) {
        odx_cbor_dec_t dec;
        odx_cbor_dec_init(&dec, payload + items_off, len - items_off);
        for (uint8_t j = 0U; j < count; ++j) {
            int64_t iv = 0;
            const char *iname = NULL;
            size_t ilen = 0U;
            (void)odx_cbor_dec_get_int(&dec, &iv);
            (void)odx_cbor_dec_get_text(&dec, &iname, &ilen);
            on_item(cb_ctx, enum_id, iv, iname, ilen);
        }
    }
    if (on_done != NULL) {
        on_done(cb_ctx, st, enum_id, (st == ODX_OK) ? type_name : NULL, (st == ODX_OK) ? type_len : 0U,
                (st == ODX_OK) ? count : 0U);
    }
}

ODX_LINK_NOINLINE_ void odx_link_dispatch_browse_resp(const odx_hdr_t *hdr, const uint8_t *payload, uint16_t len,
                                                      uint16_t arg, odx_link_browse_item_fn_t br_item,
                                                      odx_link_browse_done_fn_t br_done, void *cb_ctx) {
    uint16_t total = 0U;
    uint16_t next = arg;
    size_t items_off = 0U;
    size_t items_cnt = 0U;
    odx_status_t st = (hdr->schema_or_cmd == (uint16_t)(ODX_LINK_SYS_BROWSE_MASK | arg))
                          ? odx_link_parse_browse_resp(payload, len, arg, &total, &next, &items_off, &items_cnt)
                          : ODX_ERR_BAD_MSG_TYPE;
    if (st == ODX_OK) { odx_link_emit_browse_items(payload, len, items_off, items_cnt, br_item, cb_ctx); }
    if (br_done != NULL) { br_done(cb_ctx, st, total, next); }
}

static void odx_link_clear_pending_schema_state(odx_link_t *link) {
    link->pending_schema_kind = ODX_LINK_PEND_NONE;
    link->pending_schema_req_id = 0U;
    link->on_param_get_done = NULL;
    link->on_hello_done = NULL;
    link->on_browse_item = NULL;
    link->on_browse_done = NULL;
    link->on_enum_item = NULL;
    link->on_enum_done = NULL;
    link->pending_schema_ctx = NULL;
}

static void odx_link_dispatch_param_get_resp(const odx_hdr_t *hdr, const uint8_t *payload, uint16_t len, uint16_t arg,
                                             odx_link_param_get_fn_t pg_cb, void *cb_ctx) {
    odx_link_val_t val;
    memset(&val, 0, sizeof(val));
    odx_status_t st =
        (hdr->schema_or_cmd == arg) ? odx_link_decode_param_get_resp(payload, len, arg, &val) : ODX_ERR_BAD_MSG_TYPE;
    if (pg_cb != NULL) { pg_cb(cb_ctx, st, arg, (st == ODX_OK) ? &val : NULL); }
}

void odx_link_on_schema_resp(void *ctx, const odx_hdr_t *hdr, const uint8_t *payload, uint16_t len) {
    odx_link_t *link = (odx_link_t *)ctx;
    if ((link == NULL) || (hdr == NULL) || ((hdr->flags & ODX_FLAG_IS_RESPONSE) == 0U) ||
        (link->pending_schema_kind == ODX_LINK_PEND_NONE) || (hdr->seq_or_req_id != link->pending_schema_req_id)) {
        return;
    }
    uint8_t kind = link->pending_schema_kind;
    uint16_t arg = link->pending_schema_arg;
    odx_link_param_get_fn_t pg_cb = link->on_param_get_done;
    odx_link_hello_fn_t hl_cb = link->on_hello_done;
    odx_link_browse_item_fn_t br_item = link->on_browse_item;
    odx_link_browse_done_fn_t br_done = link->on_browse_done;
    odx_link_enum_item_fn_t en_item = link->on_enum_item;
    odx_link_enum_done_fn_t en_done = link->on_enum_done;
    void *cb_ctx = link->pending_schema_ctx;
    odx_link_clear_pending_schema_state(link);

    if (kind == ODX_LINK_PEND_PARAM_GET) {
        odx_link_dispatch_param_get_resp(hdr, payload, len, arg, pg_cb, cb_ctx);
        return;
    }
    if (kind == ODX_LINK_PEND_HELLO) {
        bool do_neg = link->connect_pending;
        link->connect_pending = false;
        odx_link_dispatch_hello_resp(link, hdr, payload, len, do_neg, hl_cb, cb_ctx);
        return;
    }
    if (kind == ODX_LINK_PEND_ENUM_GET) {
        odx_link_dispatch_enum_resp(hdr, payload, len, arg, en_item, en_done, cb_ctx);
        return;
    }
    odx_link_dispatch_browse_resp(hdr, payload, len, arg, br_item, br_done, cb_ctx);
}

static odx_status_t odx_link_read_nack_err(const uint8_t *payload, uint16_t len) {
    if ((payload == NULL) || (len != ODX_NACK_PAYLOAD_SIZE)) { return ODX_ERR_REJECTED; }
    int32_t raw_st = odx_le_read_i32(&payload[4]);
    if (raw_st > 0) { return ODX_ERR_INVALID_ARG; }
    return (raw_st < 0) ? (odx_status_t)raw_st : ODX_ERR_REJECTED;
}

void odx_link_on_response(void *ctx, const odx_hdr_t *hdr, const uint8_t *payload, uint16_t len) {
    odx_link_t *link = (odx_link_t *)ctx;
    if ((link == NULL) || (hdr == NULL) || ((hdr->flags & ODX_FLAG_IS_RESPONSE) == 0U)) { return; }
    if (odx_link_event_on_response(link, hdr, payload, len)) { return; }
    if (odx_link_xfer_on_response(link, hdr, payload, len)) { return; }
    if ((link->pending_schema_kind == ODX_LINK_PEND_NONE) || (hdr->seq_or_req_id != link->pending_schema_req_id)) {
        return;
    }
    odx_status_t st = (hdr->msg_type != ODX_MSG_NACK) ? ODX_ERR_BAD_MSG_TYPE : odx_link_read_nack_err(payload, len);
    odx_link_cancel_pending_schema(link, st);
}

odx_status_t odx_link_param_set_val(odx_link_t *link, uint16_t id, const odx_link_val_t *val, bool use_sbo,
                                    uint32_t timeout_ms, odx_cmd_done_fn_t done_cb, void *user_ctx) {
    if ((link == NULL) || !link->has_pipe || (val == NULL) || (id < ODX_LINK_MIN_USER_ID) ||
        (id > ODX_LINK_MAX_USER_ID) || !odx_link_val_type_valid(val->type)) {
        return ODX_ERR_INVALID_ARG;
    }
    if (!odx_link_val_is_finite(val)) { return ODX_ERR_NOT_FINITE; }
    uint8_t cbor[32];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 2U);
    (void)odx_cbor_enc_cstr(&enc, "id");
    (void)odx_cbor_enc_uint(&enc, id);
    (void)odx_cbor_enc_cstr(&enc, "val");
    (void)odx_link_enc_cbor_val(&enc, val);
    uint16_t clen = (uint16_t)odx_cbor_enc_size(&enc);
    return use_sbo ? odx_session_exec_sbo(&link->session, ODX_LINK_SYS_PARAM_WRITE, cbor, clen, timeout_ms, done_cb,
                                          user_ctx, NULL)
                   : odx_session_exec(&link->session, ODX_LINK_SYS_PARAM_WRITE, cbor, clen, timeout_ms, done_cb,
                                      user_ctx, NULL);
}

static void odx_link_assign_schema_req(odx_link_t *link, const odx_link_schema_req_t *req, uint32_t predicted_req,
                                       uint32_t now_ms) {
    link->pending_schema_kind = req->kind;
    link->pending_schema_req_id = predicted_req;
    link->pending_schema_arg = req->arg;
    link->pending_schema_started_ms = now_ms;
    link->pending_schema_timeout_ms = (req->timeout_ms > 0U) ? req->timeout_ms : link->cfg.pipe_req_timeout_ms;
    link->on_param_get_done = req->pg_cb;
    link->on_hello_done = req->hl_cb;
    link->on_browse_item = req->br_item_cb;
    link->on_browse_done = req->br_done_cb;
    link->on_enum_item = req->en_item_cb;
    link->on_enum_done = req->en_done_cb;
    link->pending_schema_ctx = req->cb_ctx;
}

odx_status_t odx_link_start_schema_req(odx_link_t *link, const odx_link_schema_req_t *req) {
    if (!link->has_pipe) { return ODX_ERR_INVALID_ARG; }
    if ((link->pending_schema_kind != ODX_LINK_PEND_NONE) ||
        (link->session.pending_req.active && (link->session.pending_req.msg_type == ODX_MSG_SCHEMA_REQ))) {
        return ODX_ERR_TX_BUSY;
    }
    uint32_t predicted_req = link->session.next_req_id;
    uint32_t now_ms = link->last_now_ms;
    if ((link->session.cfg.io != NULL) && (link->session.cfg.io->get_tick_ms != NULL)) {
        now_ms = link->session.cfg.io->get_tick_ms(link->session.cfg.io_ctx);
    }
    odx_link_assign_schema_req(link, req, predicted_req, now_ms);

    uint32_t actual_req = 0U;
    odx_status_t st = odx_session_send_schema_req(&link->session, req->schema_id, &actual_req);
    if ((st != ODX_OK) && (link->pending_schema_kind != ODX_LINK_PEND_NONE) &&
        (link->pending_schema_req_id == predicted_req)) {
        odx_link_clear_pending_schema_state(link);
    }
    return st;
}

odx_status_t odx_link_param_get_async(odx_link_t *link, uint16_t id, uint32_t timeout_ms, odx_link_param_get_fn_t cb,
                                      void *user_ctx) {
    if ((link == NULL) || (id < ODX_LINK_MIN_USER_ID) || (id > ODX_LINK_MAX_USER_ID)) { return ODX_ERR_INVALID_ARG; }
    const odx_link_schema_req_t req = {
        ODX_LINK_PEND_PARAM_GET, id, id, timeout_ms, cb, NULL, NULL, NULL, NULL, NULL, user_ctx};
    return odx_link_start_schema_req(link, &req);
}

odx_status_t odx_link_cmd_send(odx_link_t *link, uint16_t id, int64_t arg, bool use_sbo, uint32_t timeout_ms,
                               odx_cmd_done_fn_t done_cb, void *user_ctx) {
    if ((link == NULL) || !link->has_pipe || (id < ODX_LINK_MIN_USER_ID) || (id > ODX_LINK_MAX_USER_ID)) {
        return ODX_ERR_INVALID_ARG;
    }
    uint8_t cbor[24];
    uint16_t clen = 0U;
    if (arg != 0) {
        odx_cbor_enc_t enc;
        odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
        (void)odx_cbor_enc_map(&enc, 1U);
        (void)odx_cbor_enc_cstr(&enc, "arg");
        (void)odx_cbor_enc_int(&enc, arg);
        clen = (uint16_t)odx_cbor_enc_size(&enc);
    }
    return use_sbo ? odx_session_exec_sbo(&link->session, id, (clen > 0U) ? cbor : NULL, clen, timeout_ms, done_cb,
                                          user_ctx, NULL)
                   : odx_session_exec(&link->session, id, (clen > 0U) ? cbor : NULL, clen, timeout_ms, done_cb,
                                      user_ctx, NULL);
}

odx_status_t odx_link_send_hello_ep(odx_link_t *link, uint16_t dgram_ep, uint32_t timeout_ms, odx_cmd_done_fn_t done_cb,
                                    void *user_ctx) {
    if ((link == NULL) || !link->has_pipe) { return ODX_ERR_INVALID_ARG; }
    uint8_t cbor[20];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 1U);
    (void)odx_cbor_enc_cstr(&enc, "dgram_ep");
    (void)odx_cbor_enc_uint(&enc, dgram_ep);
    uint16_t clen = (uint16_t)odx_cbor_enc_size(&enc);
    if (done_cb != NULL) {
        return odx_session_exec(&link->session, ODX_LINK_SYS_HELLO, cbor, clen, timeout_ms, done_cb, user_ctx, NULL);
    }
    return odx_session_send_cmd_exec(&link->session, ODX_LINK_SYS_HELLO, cbor, clen, NULL);
}

odx_status_t odx_link_hello_req_async(odx_link_t *link, uint32_t timeout_ms, odx_link_hello_fn_t cb, void *user_ctx) {
    if (link == NULL) { return ODX_ERR_INVALID_ARG; }
    const odx_link_schema_req_t req = {ODX_LINK_PEND_HELLO,
                                       ODX_LINK_SYS_HELLO,
                                       ODX_LINK_SYS_HELLO,
                                       timeout_ms,
                                       NULL,
                                       cb,
                                       NULL,
                                       NULL,
                                       NULL,
                                       NULL,
                                       user_ctx};
    odx_status_t st = odx_link_start_schema_req(link, &req);
    if ((st == ODX_OK) && odx_link_transport_ready(link)) { link->circuit_tripped = false; }
    return st;
}

odx_status_t odx_link_browse_async(odx_link_t *link, uint16_t cursor, uint32_t timeout_ms,
                                   odx_link_browse_item_fn_t on_item, odx_link_browse_done_fn_t on_done,
                                   void *user_ctx) {
    if ((link == NULL) || (cursor > ODX_LINK_MAX_BROWSE_CURSOR)) { return ODX_ERR_INVALID_ARG; }
    const odx_link_schema_req_t req = {ODX_LINK_PEND_BROWSE,
                                       (uint16_t)(ODX_LINK_SYS_BROWSE_MASK | cursor),
                                       cursor,
                                       timeout_ms,
                                       NULL,
                                       NULL,
                                       on_item,
                                       on_done,
                                       NULL,
                                       NULL,
                                       user_ctx};
    return odx_link_start_schema_req(link, &req);
}

odx_status_t odx_link_enum_get_async(odx_link_t *link, uint16_t enum_id, uint32_t timeout_ms,
                                     odx_link_enum_item_fn_t on_item, odx_link_enum_done_fn_t on_done, void *user_ctx) {
    if ((link == NULL) || (enum_id == 0U) || (enum_id > ODX_LINK_MAX_ENUM_TYPES)) { return ODX_ERR_INVALID_ARG; }
    const odx_link_schema_req_t req = {ODX_LINK_PEND_ENUM_GET,
                                       (uint16_t)(ODX_LINK_SYS_ENUM_BASE | enum_id),
                                       enum_id,
                                       timeout_ms,
                                       NULL,
                                       NULL,
                                       NULL,
                                       NULL,
                                       on_item,
                                       on_done,
                                       user_ctx};
    return odx_link_start_schema_req(link, &req);
}
