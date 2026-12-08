/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_link_internal.h"

#include <float.h>
#include <limits.h>
#include <string.h>

#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"

static odx_status_t odx_link_deliver_buf_single(odx_link_entry_t *e, const uint8_t *data, uint16_t len) {
    if (e->kind == (uint8_t)ODX_LINK_KIND_BUF) {
        if ((size_t)len > e->rx_cap) { return ODX_ERR_TOO_LARGE; }
        if (len > 0U) { memcpy(e->rx_buf, data, len); }
        if (e->on_buf_ready != NULL) { e->on_buf_ready(e->xfer_ctx, e->id, e->rx_buf, (size_t)len, ODX_OK); }
        return ODX_OK;
    }
    if (e->kind == (uint8_t)ODX_LINK_KIND_BLOB) {
        uint32_t crc = odx_crc32c(data, len);
        odx_status_t st = (len > 0U) ? e->on_blob_chunk(e->xfer_ctx, e->id, 0U, data, len) : ODX_OK;
        if ((st == ODX_OK) && (e->on_blob_commit != NULL)) { st = e->on_blob_commit(e->xfer_ctx, e->id, len, crc); }
        return st;
    }
    return ODX_ERR_NOT_SUPPORTED;
}

odx_status_t odx_link_on_buf_single(void *ctx, const odx_hdr_t *hdr, const uint8_t *data, uint16_t len) {
    odx_link_t *link = (odx_link_t *)ctx;
    if ((link == NULL) || (hdr == NULL)) { return ODX_ERR_INVALID_ARG; }
    if ((link->rx_xfer.active && (link->rx_xfer.entry_id == hdr->schema_or_cmd)) ||
        (link->session.blob_rx.active && (link->session.blob_rx.blob_type == hdr->schema_or_cmd))) {
        return ODX_ERR_BLOB_STATE;
    }
    odx_link_entry_t *e = odx_link_find_pub_entry_mut(link, hdr->schema_or_cmd);
    if (e == NULL) { return ODX_ERR_SCHEMA_UNKNOWN; }
    if ((e->flags & ODX_LINK_WRITE) == 0U) { return ODX_ERR_READ_ONLY; }
    return odx_link_deliver_buf_single(e, data, len);
}

odx_status_t odx_link_on_blob_start(void *ctx, uint16_t blob_type, uint32_t total_size, uint32_t expected_crc) {
    (void)expected_crc;
    odx_link_t *link = (odx_link_t *)ctx;
    if (link == NULL) { return ODX_ERR_INVALID_ARG; }
    const odx_link_entry_t *e = odx_link_find_pub_entry_mut(link, blob_type);
    if (e == NULL) { return ODX_ERR_SCHEMA_UNKNOWN; }
    if ((e->flags & ODX_LINK_WRITE) == 0U) { return ODX_ERR_READ_ONLY; }
    bool is_sink = (e->kind == (uint8_t)ODX_LINK_KIND_BLOB);
    if (e->kind == (uint8_t)ODX_LINK_KIND_BUF) {
        if ((uint64_t)total_size > (uint64_t)e->rx_cap) { return ODX_ERR_TOO_LARGE; }
    } else if (!is_sink) {
        return ODX_ERR_NOT_SUPPORTED;
    }
    link->rx_xfer.active = true;
    link->rx_xfer.is_blob_sink = is_sink;
    link->rx_xfer.entry_id = blob_type;
    link->rx_xfer.total_len = total_size;
    link->rx_xfer.received = 0U;
    return ODX_OK;
}

odx_status_t odx_link_on_blob_chunk(void *ctx, uint32_t offset, const uint8_t *data, uint16_t len) {
    odx_link_t *link = (odx_link_t *)ctx;
    if ((link == NULL) || !link->rx_xfer.active) { return ODX_ERR_BLOB_STATE; }
    odx_link_entry_t *e = odx_link_find_pub_entry_mut(link, link->rx_xfer.entry_id);
    if (e == NULL) { return ODX_ERR_BLOB_STATE; }
    if (link->rx_xfer.is_blob_sink) {
        odx_status_t st = e->on_blob_chunk(e->xfer_ctx, e->id, offset, data, len);
        if (st == ODX_OK) { link->rx_xfer.received += (uint32_t)len; }
        return st;
    }
    if (((uint64_t)offset + (uint64_t)len) > (uint64_t)e->rx_cap) { return ODX_ERR_TOO_LARGE; }
    memcpy(e->rx_buf + offset, data, len);
    link->rx_xfer.received += (uint32_t)len;
    return ODX_OK;
}

odx_status_t odx_link_on_blob_finish(void *ctx, uint16_t blob_type, uint32_t total_size, uint32_t actual_crc) {
    odx_link_t *link = (odx_link_t *)ctx;
    if (link == NULL) { return ODX_ERR_INVALID_ARG; }
    bool is_sink = link->rx_xfer.is_blob_sink;
    memset(&link->rx_xfer, 0, sizeof(link->rx_xfer));
    const odx_link_entry_t *e = odx_link_find_pub_entry_mut(link, blob_type);
    if (e == NULL) { return ODX_ERR_BLOB_STATE; }
    if (is_sink) {
        return (e->on_blob_commit != NULL) ? e->on_blob_commit(e->xfer_ctx, e->id, total_size, actual_crc) : ODX_OK;
    }
    if (e->on_buf_ready != NULL) { e->on_buf_ready(e->xfer_ctx, e->id, e->rx_buf, (size_t)total_size, ODX_OK); }
    return ODX_OK;
}

void odx_link_on_blob_abort(void *ctx, uint16_t blob_type, odx_status_t reason) {
    odx_link_t *link = (odx_link_t *)ctx;
    if (link == NULL) { return; }
    bool was_active = link->rx_xfer.active;
    bool was_sink = link->rx_xfer.is_blob_sink;
    memset(&link->rx_xfer, 0, sizeof(link->rx_xfer));
    if (!was_active) { return; }
    const odx_link_entry_t *e = odx_link_find_pub_entry_mut(link, blob_type);
    if (e == NULL) { return; }
    if (was_sink) {
        if (e->on_blob_abort != NULL) { e->on_blob_abort(e->xfer_ctx, e->id, reason); }
    } else if (e->on_buf_ready != NULL) {
        e->on_buf_ready(e->xfer_ctx, e->id, NULL, 0U, reason);
    }
}

odx_status_t odx_link_enc_cbor_val(odx_cbor_enc_t *enc, const odx_link_val_t *val) {
    switch (val->type) {
    case ODX_VAL_BOOL:
        return odx_cbor_enc_bool(enc, val->v.b);
    case ODX_VAL_I32:
        return odx_cbor_enc_int(enc, (int64_t)val->v.i32);
    case ODX_VAL_U32:
        return odx_cbor_enc_uint(enc, (uint64_t)val->v.u32);
    case ODX_VAL_I64:
        return odx_cbor_enc_int(enc, val->v.i64);
    case ODX_VAL_U64:
        return odx_cbor_enc_uint(enc, val->v.u64);
    case ODX_VAL_F32:
        return odx_cbor_enc_f32(enc, val->v.f32);
    case ODX_VAL_F64:
        return odx_cbor_enc_f64(enc, val->v.f64);
    default:
        return ODX_ERR_INVALID_ARG;
    }
}

static odx_status_t odx_link_copy_log_text(const uint8_t *src, uint8_t tlen, char *dst) {
    for (uint8_t i = 0U; i < tlen; ++i) {
        if (src[i] == 0U) { return ODX_ERR_INVALID_ARG; }
        dst[i] = (char)src[i];
    }
    dst[tlen] = '\0';
    return ODX_OK;
}

odx_status_t odx_link_handle_log_rec_ex(odx_link_t *link, uint32_t tick_ms, const uint8_t *rec, uint16_t rec_sz,
                                        bool from_reliable) {
    (void)from_reliable;
    if ((link == NULL) || (rec == NULL) || (rec_sz < 2U) || (rec_sz > (2U + ODX_LINK_LOG_MAX_TEXT))) {
        return ODX_ERR_BAD_LENGTH;
    }
    uint8_t lvl = rec[0];
    uint8_t tlen = rec[1];
    if ((lvl > (uint8_t)ODX_LOG_ERROR) || ((uint16_t)tlen != (uint16_t)(rec_sz - 2U))) { return ODX_ERR_BAD_LENGTH; }
    char msg[ODX_LINK_LOG_MAX_TEXT + 1U];
    odx_status_t st = odx_link_copy_log_text(&rec[2], tlen, msg);
    if (st != ODX_OK) { return st; }

    if ((link->cfg.callbacks != NULL) && (link->cfg.callbacks->on_log != NULL)) {
        link->cfg.callbacks->on_log(link->cfg.app_ctx, (odx_log_level_t)lvl, tick_ms, msg);
    }
    return ODX_OK;
}

odx_status_t odx_link_stream_last_val(const odx_link_t *link, uint16_t id, odx_link_val_t *out_val,
                                      uint32_t *out_tick_ms) {
    if ((link == NULL) || (out_val == NULL) || (id < ODX_LINK_MIN_USER_ID) || (id > ODX_LINK_MAX_USER_ID)) {
        return ODX_ERR_INVALID_ARG;
    }
    for (uint16_t i = 0U; i < link->rx_cache_count; ++i) {
        const odx_link_rx_sample_t *s = &link->cfg.rx_cache[i];
        if (s->id == id) {
            *out_val = s->value;
            if (out_tick_ms != NULL) { *out_tick_ms = s->tick_ms; }
            return ODX_OK;
        }
    }
    return ODX_ERR_SCHEMA_UNKNOWN;
}

static odx_status_t odx_link_copy_val_bytes(const odx_link_val_t *v, uint8_t target_type, void *out_val,
                                            uint32_t out_size) {
    if (target_type == (uint8_t)ODX_VAL_BOOL) {
        if (out_size != (uint32_t)sizeof(bool)) { return ODX_ERR_INVALID_ARG; }
        bool b = v->v.b;
        memcpy(out_val, &b, sizeof(b));
        return ODX_OK;
    }
    uint32_t expected = ((target_type == (uint8_t)ODX_VAL_I32) || (target_type == (uint8_t)ODX_VAL_U32) ||
                         (target_type == (uint8_t)ODX_VAL_F32))
                            ? 4U
                            : 8U;
    if (out_size != expected) { return ODX_ERR_INVALID_ARG; }
    memcpy(out_val, &v->v, expected);
    return ODX_OK;
}

odx_status_t odx_link_stream_last_as(const odx_link_t *link, uint16_t id, uint8_t target_type, void *out_val,
                                     uint32_t out_size, uint32_t *out_tick_ms) {
    if ((out_val == NULL) || !odx_link_val_type_valid(target_type)) { return ODX_ERR_INVALID_ARG; }
    odx_link_val_t v;
    odx_status_t st = odx_link_stream_last_val(link, id, &v, out_tick_ms);
    if (st != ODX_OK) { return st; }
    if (v.type != target_type) { return ODX_ERR_CBOR_TYPE; }
    return odx_link_copy_val_bytes(&v, target_type, out_val, out_size);
}

odx_status_t odx_set_unit_name(odx_link_t *link, const char *name, uint16_t unit_code, int8_t si_prefix) {
    if ((link == NULL) || (name == NULL) || (name[0] == '\0')) { return ODX_ERR_INVALID_ARG; }
    for (uint16_t i = 0U; i < link->entry_count; ++i) {
        const odx_link_entry_t *e = &link->cfg.entries[i];
        if (((e->flags & ODX_LINK_RX_BIND) == 0U) && (strcmp(e->name, name) == 0)) {
            return odx_link_set_kind_unit(link, e->id, (odx_link_kind_t)e->kind, unit_code, si_prefix);
        }
    }
    return ODX_ERR_SCHEMA_UNKNOWN;
}

odx_status_t odx_link_start_static_abi(odx_link_t *link, const odx_link_static_buffers_t *bufs, uint16_t node_id,
                                       uint32_t boot_id, const odx_dgram_io_t *dgram_io, void *dgram_ctx,
                                       const odx_pipe_io_t *pipe_io, void *pipe_ctx,
                                       const odx_link_callbacks_t *callbacks, void *app_ctx, uint64_t abi_stamp) {
    if ((link == NULL) || (bufs == NULL)) { return ODX_ERR_INVALID_ARG; }
    odx_link_cfg_t cfg;
    odx_link_cfg_init(&cfg, node_id, boot_id);
    cfg.dgram_io = dgram_io;
    cfg.dgram_io_ctx = dgram_ctx;
    cfg.pipe_io = pipe_io;
    cfg.pipe_io_ctx = pipe_ctx;
    cfg.dgram_tx_buf = bufs->dgram_tx_buf;
    cfg.dgram_tx_buf_cap = bufs->dgram_tx_buf_cap;
    cfg.pipe_rx_buf = bufs->pipe_rx_buf;
    cfg.pipe_rx_buf_cap = bufs->pipe_rx_buf_cap;
    cfg.pipe_tx_buf = bufs->pipe_tx_buf;
    cfg.pipe_tx_buf_cap = bufs->pipe_tx_buf_cap;
    cfg.entries = bufs->entries;
    cfg.entries_cap = bufs->entries_cap;
    cfg.rx_cache = bufs->rx_cache;
    cfg.rx_cache_cap = bufs->rx_cache_cap;
    cfg.pipe_max_frame = bufs->frame_max;
    cfg.dgram_max_frame = (dgram_io != NULL) ? bufs->frame_max : 0U;
    cfg.callbacks = callbacks;
    cfg.app_ctx = app_ctx;
    return odx_link_init_abi(link, &cfg, abi_stamp);
}

odx_status_t odx_link_start_static(odx_link_t *link, const odx_link_static_buffers_t *bufs, uint16_t node_id,
                                   uint32_t boot_id, const odx_dgram_io_t *dgram_io, void *dgram_ctx,
                                   const odx_pipe_io_t *pipe_io, void *pipe_ctx, const odx_link_callbacks_t *callbacks,
                                   void *app_ctx) {
    return odx_link_start_static_abi(link, bufs, node_id, boot_id, dgram_io, dgram_ctx, pipe_io, pipe_ctx, callbacks,
                                     app_ctx, ODX_ABI_STAMP);
}

static odx_status_t odx_link_dec_cbor_auto(odx_cbor_dec_t *dec, odx_link_val_t *out) {
    odx_cbor_type_t ct = ODX_CBOR_TYPE_NULL;
    odx_status_t pst = odx_cbor_dec_peek_type(dec, &ct);
    if (pst != ODX_OK) { return pst; }
    switch (ct) {
    case ODX_CBOR_TYPE_BOOL:
        out->type = (uint8_t)ODX_VAL_BOOL;
        return odx_cbor_dec_get_bool(dec, &out->v.b);
    case ODX_CBOR_TYPE_UINT:
        out->type = (uint8_t)ODX_VAL_U64;
        return odx_cbor_dec_get_uint(dec, &out->v.u64);
    case ODX_CBOR_TYPE_NEGINT:
        out->type = (uint8_t)ODX_VAL_I64;
        return odx_cbor_dec_get_int(dec, &out->v.i64);
    case ODX_CBOR_TYPE_FLOAT:
        out->type = (uint8_t)ODX_VAL_F64;
        return odx_cbor_dec_get_f64(dec, &out->v.f64);
    default:
        return ODX_ERR_CBOR_TYPE;
    }
}

static odx_status_t odx_link_dec_cbor_i32(odx_cbor_dec_t *dec, int32_t *out) {
    int64_t v = 0;
    odx_status_t st = odx_cbor_dec_get_int(dec, &v);
    if (st != ODX_OK) { return st; }
    if ((v < (int64_t)INT32_MIN) || (v > (int64_t)INT32_MAX)) { return ODX_ERR_REJECTED; }
    *out = (int32_t)v;
    return ODX_OK;
}

static odx_status_t odx_link_dec_cbor_u32(odx_cbor_dec_t *dec, uint32_t *out) {
    uint64_t u = 0ULL;
    odx_status_t st = odx_cbor_dec_get_uint(dec, &u);
    if (st != ODX_OK) { return st; }
    if (u > (uint64_t)UINT32_MAX) { return ODX_ERR_REJECTED; }
    *out = (uint32_t)u;
    return ODX_OK;
}

static odx_status_t odx_link_dec_cbor_f32(odx_cbor_dec_t *dec, float *out) {
    odx_status_t st = odx_cbor_dec_get_f32(dec, out);
    if (st != ODX_ERR_CBOR_TYPE) { return st; }
    double d = 0.0;
    odx_status_t dst = odx_cbor_dec_get_f64(dec, &d);
    if (dst != ODX_OK) { return dst; }
    if (!odx_is_finite_f64(d) || (d < -(double)FLT_MAX) || (d > (double)FLT_MAX)) { return ODX_ERR_NOT_FINITE; }
    *out = (float)d;
    return ODX_OK;
}

odx_status_t odx_link_dec_cbor_val(odx_cbor_dec_t *dec, uint8_t target_type, odx_link_val_t *out) {
    memset(out, 0, sizeof(*out));
    if (target_type == (uint8_t)ODX_VAL_NONE) { return odx_link_dec_cbor_auto(dec, out); }
    out->type = target_type;
    switch (target_type) {
    case ODX_VAL_BOOL:
        return odx_cbor_dec_get_bool(dec, &out->v.b);
    case ODX_VAL_I32:
        return odx_link_dec_cbor_i32(dec, &out->v.i32);
    case ODX_VAL_U32:
        return odx_link_dec_cbor_u32(dec, &out->v.u32);
    case ODX_VAL_I64:
        return odx_cbor_dec_get_int(dec, &out->v.i64);
    case ODX_VAL_U64:
        return odx_cbor_dec_get_uint(dec, &out->v.u64);
    case ODX_VAL_F32:
        return odx_link_dec_cbor_f32(dec, &out->v.f32);
    case ODX_VAL_F64:
        return odx_cbor_dec_get_f64(dec, &out->v.f64);
    default:
        return ODX_ERR_INVALID_ARG;
    }
}
