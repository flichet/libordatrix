/* SPDX-License-Identifier: Apache-2.0 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "ordatrix/ordatrix.h"

typedef struct {
    uint32_t now_ms;
    uint8_t tx_mode;
    uint32_t cb_hits;
} fuzz_pipe_ctx_t;

static uint32_t fuzz_tick(void *io_ctx) { return ((const fuzz_pipe_ctx_t *)io_ctx)->now_ms; }

static int32_t fuzz_send_pipe(void *io_ctx, const uint8_t *data, uint16_t len) {
    (void)data;
    const fuzz_pipe_ctx_t *ctx = (const fuzz_pipe_ctx_t *)io_ctx;
    uint8_t m = ctx->tx_mode & 3U;
    if (m == 0U) { return (int32_t)len; }
    if (m == 1U) { return (len > 3U) ? 3 : (int32_t)len; }
    if (m == 2U) { return 0; }
    return (int32_t)ODX_ERR_IO;
}

static odx_status_t fuzz_on_schema_read(void *ctx, uint16_t sid, uint8_t *out, uint16_t *out_len) {
    (void)ctx;
    (void)sid;
    static const odx_field_desc_t f = {1U, ODX_FIELD_F32, 0U, 0U, 4U, "x"};
    odx_schema_desc_t s = {1U, 4U, 1U, &f};
    size_t n = 0U;
    if (odx_schema_encode_cbor(&s, out, *out_len, &n) != ODX_OK) { return ODX_ERR_SCHEMA_UNKNOWN; }
    *out_len = (uint16_t)n;
    return ODX_OK;
}

static odx_status_t fuzz_on_cmd_exec(void *ctx, uint16_t cmd, const uint8_t *p, uint16_t len) {
    (void)cmd;
    (void)p;
    (void)len;
    ((fuzz_pipe_ctx_t *)ctx)->cb_hits++;
    return ODX_OK;
}

static odx_status_t fuzz_on_cmd_prep(void *ctx, uint16_t cmd, const uint8_t *p, uint16_t len) {
    (void)cmd;
    (void)p;
    (void)len;
    ((fuzz_pipe_ctx_t *)ctx)->cb_hits++;
    return ODX_OK;
}

static odx_status_t fuzz_on_cmd_commit(void *ctx, uint16_t cmd) {
    (void)cmd;
    ((fuzz_pipe_ctx_t *)ctx)->cb_hits++;
    return ODX_OK;
}

static odx_status_t fuzz_on_blob_start(void *ctx, uint16_t bt, uint32_t sz, uint32_t crc) {
    (void)bt;
    (void)sz;
    (void)crc;
    ((fuzz_pipe_ctx_t *)ctx)->cb_hits++;
    return ODX_OK;
}

static odx_status_t fuzz_on_blob_chunk(void *ctx, uint32_t off, const uint8_t *d, uint16_t len) {
    (void)off;
    (void)d;
    (void)len;
    ((fuzz_pipe_ctx_t *)ctx)->cb_hits++;
    return ODX_OK;
}

static odx_status_t fuzz_on_blob_finish(void *ctx, uint16_t bt, uint32_t sz, uint32_t crc) {
    (void)bt;
    (void)sz;
    (void)crc;
    ((fuzz_pipe_ctx_t *)ctx)->cb_hits++;
    return ODX_OK;
}

static odx_status_t fuzz_on_buf_single(void *ctx, const odx_hdr_t *hdr, const uint8_t *d, uint16_t len) {
    (void)hdr;
    (void)d;
    (void)len;
    ((fuzz_pipe_ctx_t *)ctx)->cb_hits++;
    return ODX_OK;
}

static void fuzz_on_cmd_done(void *user_ctx, const odx_cmd_result_t *result) {
    fuzz_pipe_ctx_t *ctx = (fuzz_pipe_ctx_t *)user_ctx;
    if (result != NULL) { ctx->cb_hits += (uint32_t)(result->cmd_id & 1U) + 1U; }
}

static void fuzz_feed_synth_pipe(odx_session_t *sess, const uint8_t *data, size_t size) {
    static const uint8_t k_types[13] = {
        ODX_MSG_HEARTBEAT,  ODX_MSG_ACK,         ODX_MSG_NACK,       ODX_MSG_SCHEMA_REQ, ODX_MSG_SCHEMA_RESP,
        ODX_MSG_CMD_EXEC,   ODX_MSG_CMD_PREPARE, ODX_MSG_CMD_COMMIT, ODX_MSG_CMD_CANCEL, ODX_MSG_BLOB_START,
        ODX_MSG_BLOB_CHUNK, ODX_MSG_BLOB_FINISH, ODX_MSG_BUF_SINGLE};

    size_t off = 0U;
    uint32_t req = 1U;
    while ((off + 4U) <= size) {
        uint8_t msg_type = k_types[data[off] % 13U];
        uint8_t meta = data[off + 1U];
        uint16_t plen = (uint16_t)(((uint32_t)data[off + 2U] << 4U) | ((uint32_t)data[off + 3U] & 0x0FU));
        uint8_t noise = (uint8_t)(data[off + 3U] >> 5U);
        off += 4U;
        if (plen > (size - off)) { plen = (uint16_t)(size - off); }
        if (plen > ODX_MAX_PAYLOAD) { plen = ODX_MAX_PAYLOAD; }

        if (noise > 0U) {
            uint8_t gar[8] = {0x4FU, 0x58U, 0x01U, 0xFFU, 0xAAU, 0x55U, 0x11U, 0x22U};
            (void)odx_session_feed(sess, gar, noise);
        }

        odx_crc_profile_t fprof = (odx_crc_profile_t)(meta & 0x03U);
        uint16_t flags = odx_flags_with_crc_profile(0U, fprof);
        if ((meta & 0x04U) != 0U) { flags |= ODX_FLAG_STRICT_HD6; }
        odx_hdr_t hdr;
        hdr.magic = ODX_FRAME_MAGIC;
        hdr.proto_ver = ODX_PROTO_VERSION;
        hdr.msg_type = msg_type;
        hdr.node_id = 1U;
        hdr.flags = flags;
        hdr.boot_id = 1U + (uint32_t)(req & 1U);
        hdr.seq_or_req_id = req++;
        hdr.tick_ms = 100U;
        hdr.schema_or_cmd = ((meta & 0x08U) != 0U) ? ODX_LINK_SYS_HELLO : 1U;
        hdr.payload_len = plen;

        uint8_t wire[ODX_MAX_FRAME_SIZE];
        uint16_t wlen = 0U;
        if (odx_frame_encode(ODX_CHANNEL_PIPE, sess->effective_max_frame, &hdr, (plen > 0U) ? (data + off) : NULL, wire,
                             (uint16_t)sizeof(wire), &wlen, NULL) == ODX_OK) {
            size_t step = (size_t)((meta >> 4U) & 0x0FU) + 1U;
            for (size_t i = 0U; i < wlen; i += step) {
                size_t chunk = ((wlen - i) < step) ? (wlen - i) : step;
                (void)odx_session_feed(sess, wire + i, chunk);
                (void)odx_session_poll(sess, 100U + (uint32_t)i);
            }
        }
        off += plen;
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if ((data == NULL) || (size == 0U)) { return 0; }

    fuzz_pipe_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.now_ms = 100U;
    ctx.tx_mode = (uint8_t)(data[0] & 0x03U);

    odx_pipe_io_t pipe_io;
    memset(&pipe_io, 0, sizeof(pipe_io));
    pipe_io.send_bytes = fuzz_send_pipe;
    pipe_io.get_tick_ms = fuzz_tick;

    odx_app_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_schema_read = fuzz_on_schema_read;
    cbs.on_cmd_exec = fuzz_on_cmd_exec;
    cbs.on_cmd_prepare = fuzz_on_cmd_prep;
    cbs.on_cmd_commit = fuzz_on_cmd_commit;
    cbs.on_blob_start = fuzz_on_blob_start;
    cbs.on_blob_chunk = fuzz_on_blob_chunk;
    cbs.on_blob_finish = fuzz_on_blob_finish;
    cbs.on_buf_single = fuzz_on_buf_single;

    static const uint16_t k_frame_caps[4] = {0U, 64U, 256U, ODX_MAX_FRAME_SIZE};
    uint16_t max_frame = k_frame_caps[(data[0] >> 2U) & 0x03U];
    bool allow_dgram = ((data[0] & 0x20U) != 0U);
    uint8_t rx_buf[2U * ODX_MAX_FRAME_SIZE];
    uint8_t tx_buf[ODX_MAX_FRAME_SIZE];
    odx_session_t sess;
    odx_session_cfg_t cfg = {
        &pipe_io,        &ctx, &cbs, &ctx, rx_buf, sizeof(rx_buf), tx_buf,      sizeof(tx_buf), 2U, 0x12345678U,
        ODX_NODE_ID_ANY, 100U, 200U, 150U, 250U,   max_frame,      allow_dgram, NULL,           0U};
    if (odx_session_init(&sess, &cfg) != ODX_OK) { return 0; }
    odx_crc_profile_t prof = (odx_crc_profile_t)((data[0] >> 4U) & 0x03U);
    bool strict = ((data[0] & 0x40U) != 0U);
    (void)odx_session_configure_mtu(&sess, max_frame, prof, strict);

    if ((data[0] & 0x40U) != 0U) {
        if ((data[0] & 0x04U) != 0U) {
            (void)odx_session_exec_sbo(&sess, 1U, NULL, 0U, 150U, fuzz_on_cmd_done, &ctx, NULL);
        } else {
            (void)odx_session_exec(&sess, 1U, NULL, 0U, 150U, fuzz_on_cmd_done, &ctx, NULL);
        }
    }

    if ((data[0] & 0x80U) == 0U) {
        size_t chunk = (size_t)((data[0] >> 2U) & 0x1FU) + 1U;
        for (size_t off = 1U; off < size; off += chunk) {
            size_t n = ((size - off) < chunk) ? (size - off) : chunk;
            (void)odx_session_feed(&sess, data + off, n);
            ctx.now_ms += 25U;
            (void)odx_session_poll(&sess, ctx.now_ms);
        }
    } else {
        fuzz_feed_synth_pipe(&sess, data + 1U, size - 1U);
    }

    ctx.tx_mode = 0U;
    ctx.now_ms += 300U;
    (void)odx_session_poll(&sess, ctx.now_ms);
    (void)odx_session_stats(&sess);
    return 0;
}
