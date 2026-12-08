/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_link_internal.h"

#include <string.h>

static uint8_t odx_crc_profile_rank(odx_crc_profile_t profile) {
    switch (profile) {
    case ODX_CRC8_FAST:
        return 0U;
    case ODX_CRC16_K4:
        return 1U;
    case ODX_CRC32C:
        return 2U;
    case ODX_CRC32_K6:
        return 3U;
    default:
        return 0U;
    }
}

static odx_crc_profile_t odx_negotiate_crc_profile(odx_crc_profile_t a, odx_crc_profile_t b) {
    return (odx_crc_profile_rank(b) > odx_crc_profile_rank(a)) ? b : a;
}

static uint16_t odx_link_clamp_u16(uint16_t val, uint16_t cap) { return ((cap > 0U) && (val > cap)) ? cap : val; }

void odx_link_local_caps(const odx_link_t *link, uint16_t *out_dgram_mtu, uint16_t *out_pipe_mtu) {
    odx_channel_mode_t dmode = link->unified_mode ? ODX_CHANNEL_UNIFIED : ODX_CHANNEL_DGRAM;
    uint16_t d_req = link->unified_mode ? link->cfg.pipe_max_frame : link->cfg.dgram_max_frame;
    uint16_t d_mtu = odx_channel_effective_max_frame(dmode, d_req);
    if (odx_link_dgram_tx_configured(link)) { d_mtu = odx_link_clamp_u16(d_mtu, link->cfg.dgram_tx_buf_cap); }
    uint16_t hd_cap = odx_crc_profile_max_frame(link->cfg.crc_profile, link->cfg.strict_hd6);
    d_mtu = odx_link_clamp_u16(d_mtu, hd_cap);
    uint16_t p_mtu = link->has_pipe ? odx_channel_effective_max_frame(ODX_CHANNEL_PIPE, link->cfg.pipe_max_frame) : 0U;
    p_mtu = odx_link_clamp_u16(p_mtu, hd_cap);
    if (link->unified_mode) { d_mtu = odx_link_clamp_u16(d_mtu, p_mtu); }
    *out_dgram_mtu = d_mtu;
    *out_pipe_mtu = p_mtu;
}

static odx_status_t odx_link_apply_pipe_mtu(odx_link_t *link, uint16_t eff_p, odx_crc_profile_t prof, bool strict,
                                            bool commit_now) {
    if (commit_now) {
        odx_status_t st = odx_session_configure_mtu(&link->session, eff_p, prof, strict);
        if (st != ODX_OK) { return st; }
        link->session.crc_negotiated = true;
        link->session.crc_neg_staged = false;
        link->negotiated_pipe_mtu = link->session.effective_max_frame;
        return ODX_OK;
    }
    uint16_t cur_hd = odx_crc_profile_max_frame(link->session.crc_profile, link->session.strict_hd6);
    uint16_t pre_p = (eff_p > cur_hd) ? cur_hd : eff_p;
    odx_status_t st =
        odx_session_configure_mtu(&link->session, pre_p, link->session.crc_profile, link->session.strict_hd6);
    if (st != ODX_OK) { return st; }
    link->session.crc_neg_profile = (uint8_t)prof;
    link->session.crc_neg_strict = strict;
    link->session.crc_neg_staged = true;
    link->negotiated_pipe_mtu = eff_p;
    return ODX_OK;
}

static odx_status_t odx_link_negotiate_dgram(odx_link_t *link, uint16_t peer_dgram_mtu, uint16_t local_d,
                                             uint16_t hd_cap, odx_crc_profile_t prof, bool strict) {
    uint16_t eff_d = odx_link_clamp_u16(local_d, peer_dgram_mtu);
    if (link->unified_mode && link->has_pipe) { eff_d = odx_link_clamp_u16(eff_d, link->session.effective_max_frame); }
    eff_d = odx_link_clamp_u16(eff_d, hd_cap);
    if (odx_link_dgram_tx_configured(link)) {
        odx_status_t st = odx_dgram_tx_configure_mtu(&link->dgram_tx, eff_d, prof, strict);
        if (st != ODX_OK) { return st; }
    }
    odx_status_t rst = odx_dgram_rx_configure_mtu(&link->dgram_rx, eff_d, prof, strict);
    if (rst != ODX_OK) { return rst; }
    link->negotiated_dgram_mtu = link->dgram_rx.effective_max_frame;
    link->active_crc_profile = prof;
    link->active_strict_hd6 = strict;
    return ODX_OK;
}

static bool odx_link_neg_mtu_valid(const odx_link_t *link, uint16_t hd_cap, uint16_t peer_dgram_mtu,
                                   uint16_t peer_pipe_mtu) {
    if ((hd_cap == 0U) || ((peer_dgram_mtu > 0U) && (peer_dgram_mtu < ODX_MIN_FRAME_SIZE))) { return false; }
    return !link->has_pipe || (peer_pipe_mtu == 0U) || (peer_pipe_mtu >= ODX_MIN_FRAME_SIZE);
}

odx_status_t odx_link_apply_negotiation(odx_link_t *link, uint16_t peer_dgram_mtu, uint16_t peer_pipe_mtu,
                                        odx_crc_profile_t peer_crc, bool peer_strict_hd6, bool commit_now) {
    if (link == NULL) { return ODX_ERR_INVALID_ARG; }
    odx_crc_profile_t prof = odx_negotiate_crc_profile(link->cfg.crc_profile, peer_crc);
    bool strict = link->cfg.strict_hd6 || peer_strict_hd6;
    uint16_t hd_cap = odx_crc_profile_max_frame(prof, strict);
    if (!odx_link_neg_mtu_valid(link, hd_cap, peer_dgram_mtu, peer_pipe_mtu)) { return ODX_ERR_INVALID_ARG; }
    uint16_t local_d = 0U;
    uint16_t local_p = 0U;
    odx_link_local_caps(link, &local_d, &local_p);
    if (link->has_pipe) {
        uint16_t eff_p = odx_link_clamp_u16(odx_link_clamp_u16(local_p, peer_pipe_mtu), hd_cap);
        odx_status_t pst = odx_link_apply_pipe_mtu(link, eff_p, prof, strict, commit_now);
        if (pst != ODX_OK) { return pst; }
    }
    return odx_link_negotiate_dgram(link, peer_dgram_mtu, local_d, hd_cap, prof, strict);
}

static odx_status_t odx_link_send_hello_cmd(odx_link_t *link, uint32_t timeout_ms) {
    uint16_t local_d = 0U;
    uint16_t local_p = 0U;
    odx_link_local_caps(link, &local_d, &local_p);
    uint8_t cbor[96];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 5U);
    (void)odx_cbor_enc_cstr(&enc, "dgram_ep");
    (void)odx_cbor_enc_uint(&enc, link->cfg.local_dgram_ep);
    (void)odx_cbor_enc_cstr(&enc, "dgram_mtu");
    (void)odx_cbor_enc_uint(&enc, local_d);
    (void)odx_cbor_enc_cstr(&enc, "pipe_mtu");
    (void)odx_cbor_enc_uint(&enc, local_p);
    (void)odx_cbor_enc_cstr(&enc, "crc");
    (void)odx_cbor_enc_uint(&enc, (uint64_t)link->cfg.crc_profile);
    (void)odx_cbor_enc_cstr(&enc, "strict_hd6");
    (void)odx_cbor_enc_uint(&enc, link->cfg.strict_hd6 ? 1ULL : 0ULL);
    uint16_t clen = (uint16_t)odx_cbor_enc_size(&enc);
    uint8_t hello_overhead =
        (uint8_t)(odx_frame_overhead(link->session.crc_negotiated ? link->session.crc_profile : ODX_CRC32C) +
                  ((link->session.dst_node_id != 0U) ? ODX_ADDR_SIZE : 0U));
    uint16_t hello_budget = (link->session.effective_max_frame > (uint16_t)hello_overhead)
                                ? (uint16_t)(link->session.effective_max_frame - hello_overhead)
                                : 0U;
    if (clen <= hello_budget) {
        return odx_session_send_cmd_exec(&link->session, ODX_LINK_SYS_HELLO, cbor, clen, NULL);
    }
    if (link->cfg.local_dgram_ep != 0U) {
        return odx_link_send_hello_ep(link, link->cfg.local_dgram_ep, timeout_ms, NULL, NULL);
    }
    return ODX_OK;
}

odx_status_t odx_link_connect_async(odx_link_t *link, uint32_t timeout_ms, odx_link_hello_fn_t cb, void *user_ctx) {
    if ((link == NULL) || !link->has_pipe) { return ODX_ERR_INVALID_ARG; }
    odx_status_t st = odx_link_send_hello_cmd(link, timeout_ms);
    if (st != ODX_OK) { return st; }
    link->connect_pending = true;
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
    st = odx_link_start_schema_req(link, &req);
    if (st != ODX_OK) {
        link->connect_pending = false;
    } else if (odx_link_transport_ready(link)) {
        link->circuit_tripped = false;
    }
    return st;
}

static odx_status_t odx_hello_dec_crc(odx_cbor_dec_t *dec, uint8_t *seen, uint8_t bit, odx_crc_profile_t *out) {
    if ((*seen & bit) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
    *seen |= bit;
    uint64_t u = 0ULL;
    odx_status_t st = odx_cbor_dec_get_uint(dec, &u);
    if ((st == ODX_OK) && (u > (uint64_t)ODX_CRC32_K6)) { return ODX_ERR_REJECTED; }
    *out = (odx_crc_profile_t)u;
    return st;
}

static odx_status_t odx_hello_dec_bool(odx_cbor_dec_t *dec, uint8_t *seen, uint8_t bit, bool *out) {
    if ((*seen & bit) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
    *seen |= bit;
    uint64_t u = 0ULL;
    odx_status_t st = odx_cbor_dec_get_uint(dec, &u);
    *out = (u != 0ULL);
    return st;
}

static odx_status_t odx_hello_dec_u16_seen(odx_cbor_dec_t *dec, uint8_t *seen, uint8_t bit, uint16_t *out) {
    if ((*seen & bit) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
    *seen |= bit;
    return odx_link_dec_u16_key(dec, out);
}

typedef struct {
    uint8_t seen;
    uint16_t ep;
    uint16_t peer_d;
    uint16_t peer_p;
    odx_crc_profile_t peer_crc;
    bool peer_strict;
} odx_hello_cmd_acc_t;

static odx_status_t odx_hello_cmd_kv(odx_cbor_dec_t *dec, const char *k, size_t klen, odx_hello_cmd_acc_t *acc) {
    if (odx_link_key_eq(k, klen, "dgram_ep")) { return odx_hello_dec_u16_seen(dec, &acc->seen, 1U, &acc->ep); }
    if (odx_link_key_eq(k, klen, "dgram_mtu")) { return odx_hello_dec_u16_seen(dec, &acc->seen, 2U, &acc->peer_d); }
    if (odx_link_key_eq(k, klen, "pipe_mtu")) { return odx_hello_dec_u16_seen(dec, &acc->seen, 4U, &acc->peer_p); }
    if (odx_link_key_eq(k, klen, "crc")) { return odx_hello_dec_crc(dec, &acc->seen, 8U, &acc->peer_crc); }
    if (odx_link_key_eq(k, klen, "strict_hd6")) { return odx_hello_dec_bool(dec, &acc->seen, 16U, &acc->peer_strict); }
    return odx_cbor_dec_skip(dec);
}

static odx_status_t odx_link_decode_hello_cmd_map(const uint8_t *payload, uint16_t len, odx_hello_cmd_acc_t *acc) {
    if ((payload == NULL) || (len == 0U)) { return ODX_ERR_INVALID_ARG; }
    odx_cbor_dec_t dec;
    odx_cbor_dec_init(&dec, payload, len);
    size_t pairs = 0U;
    odx_status_t st = odx_cbor_dec_get_map(&dec, &pairs);
    if (st != ODX_OK) { return st; }
    for (size_t i = 0U; i < pairs; ++i) {
        const char *k = NULL;
        size_t klen = 0U;
        st = odx_cbor_dec_get_text(&dec, &k, &klen);
        if (st == ODX_OK) { st = odx_hello_cmd_kv(&dec, k, klen, acc); }
        if (st != ODX_OK) { return st; }
    }
    if (odx_cbor_dec_remaining(&dec) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
    return ((acc->seen & 1U) != 0U) ? ODX_OK : ODX_ERR_CBOR_MISSING;
}

odx_status_t odx_link_handle_hello_cmd(odx_link_t *link, const uint8_t *payload, uint16_t len) {
    odx_hello_cmd_acc_t acc = {0U, 0U, 0U, 0U, link->cfg.crc_profile, link->cfg.strict_hd6};
    odx_status_t st = odx_link_decode_hello_cmd_map(payload, len, &acc);
    if (st != ODX_OK) { return st; }
    if ((acc.seen & 30U) != 0U) {
        st = odx_link_apply_negotiation(link, acc.peer_d, acc.peer_p, acc.peer_crc, acc.peer_strict,
                                        link->session.crc_negotiated);
        if (st != ODX_OK) { return st; }
    }
    link->remote_dgram_ep = acc.ep;
    if ((link->cfg.callbacks != NULL) && (link->cfg.callbacks->on_hello_ep != NULL)) {
        link->cfg.callbacks->on_hello_ep(link->cfg.app_ctx, acc.ep);
    }
    return ODX_OK;
}

static odx_status_t odx_hello_fields_u16_kv(odx_cbor_dec_t *dec, const char *k, size_t klen, uint8_t *mask,
                                            odx_link_hello_info_t *info, bool *handled) {
    *handled = true;
    if (odx_link_key_eq(k, klen, "node_id")) { return odx_hello_dec_u16_seen(dec, mask, 1U, &info->node_id); }
    if (odx_link_key_eq(k, klen, "dgram_ep")) { return odx_hello_dec_u16_seen(dec, mask, 2U, &info->dgram_ep); }
    if (odx_link_key_eq(k, klen, "count")) { return odx_hello_dec_u16_seen(dec, mask, 4U, &info->catalog_count); }
    if (odx_link_key_eq(k, klen, "dgram_mtu")) {
        return odx_hello_dec_u16_seen(dec, mask, 8U, &info->peer_dgram_max_frame);
    }
    if (odx_link_key_eq(k, klen, "pipe_mtu")) {
        return odx_hello_dec_u16_seen(dec, mask, 16U, &info->peer_pipe_max_frame);
    }
    *handled = false;
    return ODX_OK;
}

static odx_status_t odx_hello_fields_kv(odx_cbor_dec_t *dec, const char *k, size_t klen, uint8_t *mask,
                                        odx_link_hello_info_t *info) {
    bool handled = false;
    odx_status_t ust = odx_hello_fields_u16_kv(dec, k, klen, mask, info, &handled);
    if (handled) { return ust; }
    if (odx_link_key_eq(k, klen, "crc")) { return odx_hello_dec_crc(dec, mask, 32U, &info->crc_profile); }
    if (odx_link_key_eq(k, klen, "strict_hd6")) { return odx_hello_dec_bool(dec, mask, 64U, &info->strict_hd6); }
    if (odx_link_key_eq(k, klen, "hash")) {
        if ((*mask & 128U) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
        *mask |= 128U;
        return odx_cbor_dec_get_uint(dec, &info->catalog_hash);
    }
    return odx_cbor_dec_skip(dec);
}

static odx_status_t odx_link_decode_hello_fields_map(const uint8_t *payload, uint16_t len, uint8_t *mask,
                                                     odx_link_hello_info_t *info) {
    odx_cbor_dec_t dec;
    odx_cbor_dec_init(&dec, payload, len);
    size_t pairs = 0U;
    odx_status_t st = odx_cbor_dec_get_map(&dec, &pairs);
    if (st != ODX_OK) { return st; }
    for (size_t i = 0U; i < pairs; ++i) {
        const char *k = NULL;
        size_t klen = 0U;
        st = odx_cbor_dec_get_text(&dec, &k, &klen);
        if (st == ODX_OK) { st = odx_hello_fields_kv(&dec, k, klen, mask, info); }
        if (st != ODX_OK) { return st; }
    }
    if (odx_cbor_dec_remaining(&dec) != 0U) { return ODX_ERR_CBOR_SYNTAX; }
    return ((*mask & 7U) == 7U) ? ODX_OK : ODX_ERR_CBOR_MISSING;
}

odx_status_t odx_link_decode_hello_fields(const uint8_t *payload, uint16_t len, uint16_t expect_node_id,
                                          odx_link_hello_info_t *info) {
    if ((payload == NULL) || (len == 0U)) { return ODX_ERR_BAD_LENGTH; }
    memset(info, 0, sizeof(*info));
    uint8_t mask = 0U;
    odx_status_t st = odx_link_decode_hello_fields_map(payload, len, &mask, info);
    if (st != ODX_OK) { return st; }
    if ((info->node_id == ODX_NODE_ID_ANY) || (info->node_id != expect_node_id) ||
        (info->catalog_count > ODX_LINK_MAX_USER_ID)) {
        return ODX_ERR_REJECTED;
    }
    return ODX_OK;
}
