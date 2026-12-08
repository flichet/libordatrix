/* SPDX-License-Identifier: Apache-2.0 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "ordatrix/ordatrix.h"
#include "ordatrix/odx_endian.h"

typedef enum { FUZZ_MODE_IDLE = 1, FUZZ_MODE_ACTIVE = 2 } fuzz_mode_t;
ODX_ENUM(fuzz_mode_t, FUZZ_MODE_IDLE, FUZZ_MODE_ACTIVE);

typedef struct {
    uint32_t now_ms;
    uint8_t tx_mode;
    uint32_t hits;
} fuzz_link_ctx_t;

static uint32_t fuzz_link_tick(void *io_ctx) { return ((const fuzz_link_ctx_t *)io_ctx)->now_ms; }

static int32_t fuzz_link_send_dgram(void *io_ctx, const uint8_t *frame, uint16_t len) {
    (void)frame;
    const fuzz_link_ctx_t *ctx = (const fuzz_link_ctx_t *)io_ctx;
    if ((ctx->tx_mode & 0x03U) == 3U) { return (int32_t)ODX_ERR_IO; }
    return (int32_t)len;
}

static int32_t fuzz_link_send_pipe(void *io_ctx, const uint8_t *data, uint16_t len) {
    (void)data;
    const fuzz_link_ctx_t *ctx = (const fuzz_link_ctx_t *)io_ctx;
    uint8_t m = ctx->tx_mode & 0x03U;
    if (m == 0U) { return (int32_t)len; }
    if (m == 1U) { return (len > 4U) ? 4 : (int32_t)len; }
    if (m == 2U) { return 0; }
    return (int32_t)ODX_ERR_IO;
}

static odx_status_t fuzz_on_param_write(void *ctx, uint16_t id, const odx_link_val_t *v) {
    (void)id;
    (void)v;
    ((fuzz_link_ctx_t *)ctx)->hits++;
    return ODX_OK;
}

static void fuzz_on_stream(void *ctx, uint16_t id, uint32_t t, const odx_link_val_t *v) {
    (void)id;
    (void)t;
    (void)v;
    ((fuzz_link_ctx_t *)ctx)->hits++;
}

static void fuzz_on_log(void *ctx, odx_log_level_t lvl, uint32_t t, const char *s) {
    (void)lvl;
    (void)t;
    (void)s;
    ((fuzz_link_ctx_t *)ctx)->hits++;
}

static void fuzz_on_reboot(void *ctx, uint16_t nid, uint32_t ob, uint32_t nb) {
    (void)nid;
    (void)ob;
    (void)nb;
    ((fuzz_link_ctx_t *)ctx)->hits++;
}

static void fuzz_buf_done(void *ctx, uint16_t id, const uint8_t *d, size_t len, odx_status_t st) {
    (void)id;
    (void)d;
    (void)len;
    (void)st;
    ((fuzz_link_ctx_t *)ctx)->hits++;
}

static void fuzz_blob_abort(void *ctx, uint16_t id, odx_status_t reason) {
    (void)id;
    (void)reason;
    ((fuzz_link_ctx_t *)ctx)->hits++;
}

static odx_status_t fuzz_blob_chunk(void *ctx, uint16_t id, uint32_t off, const uint8_t *d, uint16_t l) {
    (void)id;
    (void)off;
    (void)d;
    (void)l;
    ((fuzz_link_ctx_t *)ctx)->hits++;
    return ODX_OK;
}

static odx_status_t fuzz_blob_commit(void *ctx, uint16_t id, uint32_t total, uint32_t crc) {
    (void)id;
    (void)total;
    (void)crc;
    ((fuzz_link_ctx_t *)ctx)->hits++;
    return ODX_OK;
}

static odx_status_t fuzz_cmd_cb(void *ctx, int64_t arg) {
    (void)arg;
    ((fuzz_link_ctx_t *)ctx)->hits++;
    return ODX_OK;
}

static void fuzz_done_cb(void *ctx, const odx_cmd_result_t *r) {
    (void)r;
    ((fuzz_link_ctx_t *)ctx)->hits++;
}

static void fuzz_pget_cb(void *ctx, odx_status_t st, uint16_t id, const odx_link_val_t *v) {
    (void)st;
    (void)id;
    (void)v;
    ((fuzz_link_ctx_t *)ctx)->hits++;
}

static void fuzz_hello_cb(void *ctx, odx_status_t st, const odx_link_hello_info_t *info) {
    (void)st;
    (void)info;
    ((fuzz_link_ctx_t *)ctx)->hits++;
}

static void fuzz_bitem_cb(void *ctx, const odx_link_remote_item_t *it) {
    (void)it;
    ((fuzz_link_ctx_t *)ctx)->hits++;
}

static void fuzz_bdone_cb(void *ctx, odx_status_t st, uint16_t total, uint16_t next) {
    (void)st;
    (void)total;
    (void)next;
    ((fuzz_link_ctx_t *)ctx)->hits++;
}

static void fuzz_eitem_cb(void *ctx, uint16_t eid, int64_t val, const char *name, size_t nlen) {
    (void)eid;
    (void)val;
    (void)name;
    (void)nlen;
    ((fuzz_link_ctx_t *)ctx)->hits++;
}

static void fuzz_edone_cb(void *ctx, odx_status_t st, uint16_t eid, const char *tn, size_t tlen, uint8_t count) {
    (void)st;
    (void)eid;
    (void)tn;
    (void)tlen;
    (void)count;
    ((fuzz_link_ctx_t *)ctx)->hits++;
}

static void fuzz_feed_synth_link(odx_link_t *link, fuzz_link_ctx_t *ctx, const uint8_t *data, size_t size) {
    static const uint8_t k_types[15] = {
        ODX_MSG_ACK,         ODX_MSG_NACK,       ODX_MSG_SCHEMA_REQ, ODX_MSG_SCHEMA_RESP,     ODX_MSG_CMD_EXEC,
        ODX_MSG_CMD_PREPARE, ODX_MSG_CMD_COMMIT, ODX_MSG_CMD_CANCEL, ODX_MSG_TELEMETRY_BATCH, ODX_MSG_BUF_SINGLE,
        ODX_MSG_HEARTBEAT,   ODX_MSG_BLOB_START, ODX_MSG_BLOB_CHUNK, ODX_MSG_BLOB_FINISH,     ODX_MSG_BLOB_ABORT};
    size_t off = 0U;
    uint32_t seq = 1U;
    while ((off + 5U) <= size) {
        uint8_t msg_type = k_types[data[off] % 15U];
        uint16_t sc = (uint16_t)((uint16_t)data[off + 1U] | ((uint16_t)data[off + 2U] << 8U));
        uint8_t fmeta = data[off + 3U];
        uint16_t flags = (uint16_t)(fmeta & 0x0FU);
        odx_crc_profile_t fprof = (odx_crc_profile_t)((fmeta >> 4U) & 0x03U);
        flags = odx_flags_with_crc_profile(flags, fprof);
        if ((fmeta & 0x40U) != 0U) { flags |= ODX_FLAG_STRICT_HD6; }
        uint16_t plen = (uint16_t)data[off + 4U];
        if ((fmeta & 0x80U) != 0U) { plen = (uint16_t)(((uint32_t)plen << 4U) | ((uint32_t)sc & 0x0FU)); }
        off += 5U;
        if (plen > (size - off)) { plen = (uint16_t)(size - off); }
        if (plen > ODX_MAX_PAYLOAD) { plen = ODX_MAX_PAYLOAD; }
        odx_hdr_t hdr;
        hdr.magic = ODX_FRAME_MAGIC;
        hdr.proto_ver = ODX_PROTO_VERSION;
        hdr.msg_type = msg_type;
        hdr.node_id = 1U;
        hdr.flags = flags;
        hdr.boot_id = 1U + (uint32_t)(seq & 1U);
        hdr.seq_or_req_id = seq++;
        hdr.tick_ms = ctx->now_ms;
        hdr.schema_or_cmd = ((fmeta & 0x08U) != 0U) ? ODX_LINK_SYS_HELLO : sc;
        hdr.payload_len = plen;
        uint8_t wire[ODX_MAX_FRAME_SIZE];
        uint16_t wlen = 0U;
        odx_channel_mode_t tr = (msg_type == ODX_MSG_TELEMETRY_BATCH) ? ODX_CHANNEL_DGRAM : ODX_CHANNEL_PIPE;
        uint16_t max_f = (tr == ODX_CHANNEL_PIPE) ? link->session.effective_max_frame : ODX_MAX_FRAME_SIZE;
        odx_status_t enc_st = ODX_OK;
        if ((fmeta & 0x20U) != 0U) {
            enc_st =
                odx_frame_encode_addressed(tr, max_f, &hdr, (uint16_t)(sc & 0x07U), (plen > 0U) ? (data + off) : NULL,
                                           wire, (uint16_t)sizeof(wire), &wlen, NULL);
        } else {
            enc_st = odx_frame_encode(tr, max_f, &hdr, (plen > 0U) ? (data + off) : NULL, wire, (uint16_t)sizeof(wire),
                                      &wlen, NULL);
        }
        if (enc_st == ODX_OK) {
            if ((tr == ODX_CHANNEL_DGRAM) && !link->unified_mode) {
                (void)odx_link_feed_dgram(link, wire, wlen, ctx->now_ms);
            } else {
                size_t s = (wlen > 19U) ? 19U : wlen;
                (void)odx_link_feed_bytes(link, wire, s);
                if (s < wlen) { (void)odx_link_feed_bytes(link, wire + s, wlen - s); }
            }
        }
        ctx->now_ms += 10U;
        (void)odx_link_poll(link, ctx->now_ms);
        off += plen;
    }
}

static void fuzz_feed_discovery_cbor(odx_link_t *link, bool is_hello, const uint8_t *d, size_t n) {
    if (n < 3U) { return; }
    uint8_t cbor[192], wire[256];
    odx_cbor_enc_t e;
    odx_cbor_enc_init(&e, cbor, sizeof(cbor));
    if (is_hello) {
        (void)odx_cbor_enc_map(&e, 8U);
        (void)odx_cbor_enc_cstr(&e, "node_id");
        (void)odx_cbor_enc_uint(&e, 1U);
        (void)odx_cbor_enc_cstr(&e, "dgram_ep");
        (void)odx_cbor_enc_uint(&e, 0U);
        (void)odx_cbor_enc_cstr(&e, "count");
        (void)odx_cbor_enc_uint(&e, 1U);
        (void)odx_cbor_enc_cstr(&e, "dgram_mtu");
        (void)odx_cbor_enc_uint(&e, ODX_DEFAULT_FRAME_SIZE);
        (void)odx_cbor_enc_cstr(&e, "pipe_mtu");
        (void)odx_cbor_enc_uint(&e, link->session.effective_max_frame);
        (void)odx_cbor_enc_cstr(&e, "crc");
        (void)odx_cbor_enc_uint(&e, (uint64_t)(d[0] & 3U));
        (void)odx_cbor_enc_cstr(&e, "strict_hd6");
        (void)odx_cbor_enc_uint(&e, (uint64_t)((d[0] >> 2U) & 1U));
        (void)odx_cbor_enc_cstr(&e, "hash");
        (void)odx_cbor_enc_uint(&e, 0x9E3779B97F4A7C15ULL ^ d[1]);
    } else {
        (void)odx_cbor_enc_map(&e, 3U);
        (void)odx_cbor_enc_cstr(&e, "total");
        (void)odx_cbor_enc_uint(&e, 1U);
        (void)odx_cbor_enc_cstr(&e, "next");
        (void)odx_cbor_enc_uint(&e, 1U);
        (void)odx_cbor_enc_cstr(&e, "items");
        (void)odx_cbor_enc_array(&e, 1U);
        (void)odx_cbor_enc_map(&e, 12U);
        (void)odx_cbor_enc_cstr(&e, "id");
        (void)odx_cbor_enc_uint(&e, 1U);
        (void)odx_cbor_enc_cstr(&e, "kind");
        (void)odx_cbor_enc_uint(&e, ODX_LINK_KIND_PARAM);
        (void)odx_cbor_enc_cstr(&e, "type");
        (void)odx_cbor_enc_uint(&e, ODX_VAL_F32);
        (void)odx_cbor_enc_cstr(&e, "flags");
        (void)odx_cbor_enc_uint(&e, ODX_ACCESS_RW | ODX_LINK_LIMITS);
        (void)odx_cbor_enc_cstr(&e, "period");
        (void)odx_cbor_enc_uint(&e, 0U);
        (void)odx_cbor_enc_cstr(&e, "name");
        (void)odx_cbor_enc_cstr(&e, "p");
        (void)odx_cbor_enc_cstr(&e, "u");
        (void)odx_cbor_enc_uint(&e, d[1]);
        (void)odx_cbor_enc_cstr(&e, "p");
        (void)odx_cbor_enc_int(&e, (int64_t)(int8_t)d[2]);
        (void)odx_cbor_enc_cstr(&e, "min");
        (void)odx_cbor_enc_f32(&e, -10.0F);
        (void)odx_cbor_enc_cstr(&e, "max");
        (void)odx_cbor_enc_f32(&e, 10.0F);
        (void)odx_cbor_enc_cstr(&e, "val");
        (void)odx_cbor_enc_f32(&e, 2.5F);
        (void)odx_cbor_enc_cstr(&e, "e");
        (void)odx_cbor_enc_uint(&e, (uint64_t)(1U + d[0]));
    }
    uint16_t bflags = ODX_FLAG_IS_RESPONSE;
    if (!is_hello) {
        bflags = odx_flags_with_crc_profile(bflags, link->session.crc_profile);
        if (link->session.strict_hd6) { bflags |= ODX_FLAG_STRICT_HD6; }
    }
    odx_hdr_t h = {ODX_FRAME_MAGIC,
                   ODX_PROTO_VERSION,
                   ODX_MSG_SCHEMA_RESP,
                   1U,
                   bflags,
                   1U,
                   link->session.pending_req.req_id,
                   100U,
                   is_hello ? ODX_LINK_SYS_HELLO : ODX_LINK_SYS_BROWSE_MASK,
                   (uint16_t)odx_cbor_enc_size(&e)};
    uint16_t wl = 0U;
    if (odx_frame_encode(ODX_CHANNEL_PIPE, link->session.effective_max_frame, &h, cbor, wire, (uint16_t)sizeof(wire),
                         &wl, NULL) == ODX_OK) {
        (void)odx_link_feed_bytes(link, wire, wl);
    }
}

static void fuzz_feed_enum_schema_resp(odx_link_t *link, const uint8_t *d, size_t n) {
    if (n < 2U) { return; }
    uint8_t cbor[128], wire[256];
    const uint8_t *pay = cbor;
    uint16_t plen = 0U;
    if ((d[0] & 1U) == 0U) {
        size_t cp = (n - 1U > sizeof(cbor)) ? sizeof(cbor) : (n - 1U);
        if (cp > link->session.effective_max_payload) { cp = link->session.effective_max_payload; }
        memcpy(cbor, d + 1U, cp);
        plen = (uint16_t)cp;
    } else {
        odx_cbor_enc_t e;
        odx_cbor_enc_init(&e, cbor, sizeof(cbor));
        (void)odx_cbor_enc_map(&e, 2U);
        (void)odx_cbor_enc_cstr(&e, "name");
        (void)odx_cbor_enc_cstr(&e, "E");
        (void)odx_cbor_enc_cstr(&e, "items");
        (void)odx_cbor_enc_array(&e, 4U);
        (void)odx_cbor_enc_int(&e, (int64_t)(int8_t)d[1]);
        (void)odx_cbor_enc_cstr(&e, "A");
        (void)odx_cbor_enc_int(&e, (n > 2U) ? (int64_t)(int8_t)d[2] : (int64_t)(int8_t)d[1]);
        (void)odx_cbor_enc_cstr(&e, ((n > 3U) && ((d[3] & 1U) != 0U)) ? "A" : "B");
        plen = (uint16_t)odx_cbor_enc_size(&e);
    }
    uint16_t flags = odx_flags_with_crc_profile(ODX_FLAG_IS_RESPONSE, link->session.crc_profile);
    if (link->session.strict_hd6) { flags |= ODX_FLAG_STRICT_HD6; }
    odx_hdr_t h = {ODX_FRAME_MAGIC,
                   ODX_PROTO_VERSION,
                   ODX_MSG_SCHEMA_RESP,
                   1U,
                   flags,
                   1U,
                   link->session.pending_req.req_id,
                   100U,
                   (uint16_t)(ODX_LINK_SYS_ENUM_BASE | 1U),
                   plen};
    uint16_t wl = 0U;
    if (odx_frame_encode(ODX_CHANNEL_PIPE, link->session.effective_max_frame, &h, pay, wire, (uint16_t)sizeof(wire),
                         &wl, NULL) == ODX_OK) {
        (void)odx_link_feed_bytes(link, wire, wl);
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if ((data == NULL) || (size == 0U)) { return 0; }

    fuzz_link_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.now_ms = 100U;
    ctx.tx_mode = (uint8_t)(data[0] & 0x03U);

    odx_dgram_io_t uio = {fuzz_link_send_dgram, fuzz_link_tick, NULL};
    odx_pipe_io_t tio = {fuzz_link_send_pipe, fuzz_link_tick, NULL};
    odx_link_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_param_write = fuzz_on_param_write;
    cbs.on_stream = fuzz_on_stream;
    cbs.on_log = fuzz_on_log;
    cbs.on_peer_reboot = fuzz_on_reboot;

    uint8_t utx[ODX_MAX_FRAME_SIZE];
    uint8_t trx[2U * ODX_MAX_FRAME_SIZE];
    uint8_t ttx[ODX_MAX_FRAME_SIZE];
    odx_link_entry_t entries[16];
    odx_link_rx_sample_t rx_cache[8];

    static const uint16_t k_caps[4] = {0U, 64U, 256U, ODX_MAX_FRAME_SIZE};
    odx_link_cfg_t cfg;
    odx_link_cfg_init(&cfg, 2U, 0x12345678U);
    uint16_t cap = k_caps[(size >> 1U) & 0x03U];
    if ((data[0] & 0x20U) == 0U) {
        cfg.dgram_io = &uio;
        cfg.dgram_io_ctx = &ctx;
        cfg.dgram_max_frame = cap;
        cfg.pipe_max_frame = cap;
    } else {
        cfg.pipe_max_frame = (cap == 0U) ? 256U : cap;
    }
    cfg.crc_profile = (odx_crc_profile_t)((data[0] >> 4U) & 0x03U);
    cfg.strict_hd6 = ((data[0] & 0x40U) != 0U);
    cfg.pipe_io = &tio;
    cfg.pipe_io_ctx = &ctx;
    cfg.dgram_tx_buf = utx;
    cfg.dgram_tx_buf_cap = (uint16_t)sizeof(utx);
    cfg.pipe_rx_buf = trx;
    cfg.pipe_rx_buf_cap = sizeof(trx);
    cfg.pipe_tx_buf = ttx;
    cfg.pipe_tx_buf_cap = sizeof(ttx);
    cfg.entries = entries;
    cfg.entries_cap = 16U;
    cfg.rx_cache = rx_cache;
    cfg.rx_cache_cap = 8U;
    cfg.callbacks = &cbs;
    cfg.app_ctx = &ctx;
    cfg.pipe_sbo_ttl_ms = 200U;
    cfg.pipe_req_timeout_ms = 250U;

    odx_link_t link;
    if (odx_link_init(&link, &cfg) != ODX_OK) { return 0; }
    float p_f32 = 1.0F;
    int64_t p_i64 = 0;
    float s_rx = 0.0F;
    int32_t s_rx_i32 = 0;
    uint32_t s_rx_u32 = 0U;
    (void)odx_link_param_bind_f32(&link, 1U, "kp", &p_f32, -10.0F, 10.0F, ODX_ACCESS_RW_SBO);
    (void)odx_link_param_bind_i64(&link, 2U, "cnt", &p_i64, -1000, 1000, ODX_ACCESS_RW);
    (void)odx_link_stream_bind_f32(&link, 10U, "temp", &p_f32, 0U);
    (void)odx_link_stream_bind_rx_f32(&link, 11U, "rx", &s_rx);
    (void)odx_link_stream_bind_rx_i32(&link, 12U, "rxi", &s_rx_i32);
    (void)odx_link_stream_bind_rx_u32(&link, 13U, "rxu", &s_rx_u32);
    (void)odx_link_cmd_bind(&link, 20U, "act", fuzz_cmd_cb, &ctx, ODX_ACCESS_RW_SBO);
    uint8_t fuzz_buf_mem[128];
    (void)odx_buf_bind(&link, 30U, "buf", fuzz_buf_mem, sizeof(fuzz_buf_mem), ODX_RW, fuzz_buf_done, &ctx);
    (void)odx_blob_bind_sink(&link, 31U, "blob", ODX_RW, fuzz_blob_chunk, fuzz_blob_commit, fuzz_blob_abort, &ctx);
    uint8_t p_enum = (uint8_t)FUZZ_MODE_IDLE;
    odx_param_opts_t eopts = {0};
    eopts.id = 3U;
    eopts.enum_def = odx_enum_desc_ptr_fuzz_mode_t();
    eopts.bound_size = 1U;
    (void)odx_link_param_add(&link, "mode", ODX_VAL_U32, &p_enum, &eopts);
    (void)odx_link_set_unit(&link, 1U, ODX_UNIT_VOLT, ODX_SI_MILLI);
    (void)odx_link_set_unit(&link, 10U, ODX_UNIT_CELSIUS, ODX_SI_NONE);
    (void)odx_link_catalog_hash(&link);

    uint8_t mode = (uint8_t)((data[0] >> 2U) & 0x07U);
    if (mode == 1U) {
        (void)odx_link_param_get_async(&link, 1U, 200U, fuzz_pget_cb, &ctx);
    } else if (mode == 2U) {
        if (odx_link_hello_req_async(&link, 200U, fuzz_hello_cb, &ctx) == ODX_OK) {
            fuzz_feed_discovery_cbor(&link, true, data + 1U, size - 1U);
        }
    } else if (mode == 3U) {
        if (odx_link_browse_async(&link, 0U, 200U, fuzz_bitem_cb, fuzz_bdone_cb, &ctx) == ODX_OK) {
            fuzz_feed_discovery_cbor(&link, false, data + 1U, size - 1U);
        }
    } else if (mode == 4U) {
        (void)odx_link_param_set_f32(&link, 1U, 2.5F, true, 200U, fuzz_done_cb, &ctx);
    } else if (mode == 5U) {
        (void)odx_link_set_dst_node_id(&link, 1U);
        uint16_t send_n = (uint16_t)((size > 1U) ? ((size - 1U > 96U) ? 96U : (size - 1U)) : 1U);
        (void)odx_send_buf(&link, 30U, (size > 1U) ? (data + 1U) : data, send_n, ODX_QOS_BULK, fuzz_done_cb, &ctx);
    } else if (mode == 6U) {
        if (odx_link_enum_get_async(&link, 1U, 200U, fuzz_eitem_cb, fuzz_edone_cb, &ctx) == ODX_OK) {
            fuzz_feed_enum_schema_resp(&link, data + 1U, size - 1U);
        }
    } else if ((mode == 7U) && (size >= 3U)) {
        /* Fuzz binary 0xFF03 EVENT_PUSH (kind=1 stream 17B / kind=2 log) & 0xFE01 enum req/resp. */
        static const uint8_t k_vts[4] = {ODX_VAL_I32, ODX_VAL_U32, ODX_VAL_I64, ODX_VAL_U64};
        uint8_t epay[24], wire[96];
        uint16_t eplen = 0U;
        epay[0] = ((data[1] & 0x08U) == 0U) ? 1U : 2U;
        odx_le_write_u32(&epay[1], 100U);
        if (epay[0] == 1U) {
            odx_le_write_u16(&epay[5], ((data[1] & 1U) != 0U) ? 12U : 13U);
            epay[7] = k_vts[(data[1] >> 1U) & 0x03U];
            epay[8] = 0U;
            uint64_t rv = ((data[1] & 0x10U) != 0U) ? (uint64_t)(int64_t)(int8_t)data[2] : (uint64_t)data[2];
            if ((size >= 11U) && ((data[1] & 0x20U) != 0U)) { memcpy(&rv, data + 3U, sizeof(rv)); }
            odx_le_write_u64(&epay[9], rv);
            eplen = 17U;
        } else {
            uint8_t tlen = (uint8_t)((size - 3U > 16U) ? 16U : (size - 3U));
            epay[5] = (uint8_t)(data[1] & 0x03U);
            epay[6] = tlen;
            if (tlen > 0U) { memcpy(&epay[7], data + 3U, tlen); }
            eplen = (uint16_t)(7U + tlen);
        }
        uint16_t sflags = odx_flags_with_crc_profile(ODX_FLAG_NONE, link.session.crc_profile);
        if (link.session.strict_hd6) { sflags |= ODX_FLAG_STRICT_HD6; }
        odx_hdr_t sh = {ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_CMD_EXEC, 1U, sflags, 1U, 1U, 100U, 0xFF03U, eplen};
        uint16_t swl = 0U;
        if (odx_frame_encode(ODX_CHANNEL_PIPE, link.session.effective_max_frame, &sh, epay, wire,
                             (uint16_t)sizeof(wire), &swl, NULL) == ODX_OK) {
            (void)odx_link_feed_bytes(&link, wire, swl);
        }
        sh.msg_type = ODX_MSG_SCHEMA_REQ;
        sh.seq_or_req_id = 2U;
        sh.schema_or_cmd = (uint16_t)(ODX_LINK_SYS_ENUM_BASE | 1U);
        sh.payload_len = 0U;
        if (odx_frame_encode(ODX_CHANNEL_PIPE, link.session.effective_max_frame, &sh, NULL, wire,
                             (uint16_t)sizeof(wire), &swl, NULL) == ODX_OK) {
            (void)odx_link_feed_bytes(&link, wire, swl);
        }
        if (odx_link_enum_get_async(&link, 1U, 200U, fuzz_eitem_cb, fuzz_edone_cb, &ctx) == ODX_OK) {
            fuzz_feed_enum_schema_resp(&link, data + 1U, size - 1U);
        }
    }

    if ((data[0] & 0x80U) == 0U) {
        size_t off = 1U;
        while (off < size) {
            uint8_t op = data[off++];
            uint16_t chunk = (uint16_t)(op & 0x3FU) + 1U;
            if (chunk > (size - off)) { chunk = (uint16_t)(size - off); }
            if ((op & 0x40U) != 0U) {
                (void)odx_link_feed_dgram(&link, data + off, chunk, ctx.now_ms);
            } else {
                (void)odx_link_feed_bytes(&link, data + off, chunk);
            }
            ctx.now_ms += 20U;
            (void)odx_link_poll(&link, ctx.now_ms);
            off += chunk;
        }
    } else {
        fuzz_feed_synth_link(&link, &ctx, data + 1U, size - 1U);
    }

    ctx.tx_mode = 0U;
    ctx.now_ms += 300U;
    (void)odx_link_poll(&link, ctx.now_ms);
    return 0;
}
