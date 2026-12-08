/* SPDX-License-Identifier: Apache-2.0 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ordatrix/ordatrix.h"

#define DEMO_PIPE_CAP 8192U
#define DEMO_DGRAM_CAP 16U

typedef struct {
    uint8_t data[ODX_DEFAULT_FRAME_SIZE];
    uint16_t len;
} demo_dgram_slot_t;

typedef struct {
    uint8_t pipe_buf[DEMO_PIPE_CAP];
    size_t head;
    size_t tail;
    size_t count;
} demo_pipe_t;

typedef struct {
    uint32_t now_ms;
    demo_dgram_slot_t dgram_q[DEMO_DGRAM_CAP];
    size_t dgram_head;
    size_t dgram_tail;
    size_t dgram_count;
    demo_pipe_t a_to_b;
    demo_pipe_t b_to_a;
} demo_bus_t;

typedef struct {
    demo_bus_t *bus;
    uint8_t dir;
} demo_ep_t;

static uint32_t demo_get_tick(void *io_ctx) {
    const demo_ep_t *ep = (const demo_ep_t *)io_ctx;
    return ep->bus->now_ms;
}

static int32_t demo_send_dgram(void *io_ctx, const uint8_t *frame, uint16_t len) {
    demo_ep_t *ep = (demo_ep_t *)io_ctx;
    demo_bus_t *b = ep->bus;
    if ((ep->dir != 0U) || (b->dgram_count >= DEMO_DGRAM_CAP) || (len > ODX_DEFAULT_FRAME_SIZE)) {
        return (int32_t)ODX_ERR_TX_BUSY;
    }
    memcpy(b->dgram_q[b->dgram_tail].data, frame, len);
    b->dgram_q[b->dgram_tail].len = len;
    b->dgram_tail = (b->dgram_tail + 1U) % DEMO_DGRAM_CAP;
    b->dgram_count++;
    return (int32_t)len;
}

static int32_t demo_send_pipe(void *io_ctx, const uint8_t *data, uint16_t len) {
    demo_ep_t *ep = (demo_ep_t *)io_ctx;
    demo_pipe_t *p = (ep->dir == 0U) ? &ep->bus->a_to_b : &ep->bus->b_to_a;
    size_t avail = DEMO_PIPE_CAP - p->count;
    size_t n = ((size_t)len < avail) ? (size_t)len : avail;
    for (size_t i = 0U; i < n; ++i) {
        p->pipe_buf[p->tail] = data[i];
        p->tail = (p->tail + 1U) % DEMO_PIPE_CAP;
    }
    p->count += n;
    return (int32_t)n;
}

static size_t demo_pop_pipe(demo_pipe_t *p, uint8_t *out, size_t max_len) {
    size_t n = (p->count < max_len) ? p->count : max_len;
    for (size_t i = 0U; i < n; ++i) {
        out[i] = p->pipe_buf[p->head];
        p->head = (p->head + 1U) % DEMO_PIPE_CAP;
    }
    p->count -= n;
    return n;
}

#pragma pack(push, 1)
typedef struct {
    uint32_t sample_seq;
    float channel_a;
} demo_sample_t;
#pragma pack(pop)

ODX_FIELD_ASSERT(demo_sample_t, sample_seq, ODX_FIELD_U32);
ODX_FIELD_ASSERT(demo_sample_t, channel_a, ODX_FIELD_F32);

typedef struct {
    odx_schema_desc_t schema;
    bool armed;
    double pending_gain;
    double active_gain;
    uint8_t blob_buf[4096];
    uint32_t blob_crc;
    bool blob_ok;
} demo_node_app_t;

typedef struct {
    odx_schema_desc_t schema;
    odx_field_desc_t fields[ODX_SCHEMA_MAX_FIELDS];
    bool has_schema;
    uint32_t decoded_samples;
    bool sbo_acked;
    odx_status_t sbo_status;
    bool blob_acked;
} demo_host_app_t;

static odx_status_t on_node_schema_read(void *ctx, uint16_t sid, uint8_t *out, uint16_t *out_len) {
    const demo_node_app_t *app = (const demo_node_app_t *)ctx;
    if (sid != app->schema.schema_id) { return ODX_ERR_SCHEMA_UNKNOWN; }
    size_t written = 0U;
    odx_status_t st = odx_schema_encode_cbor(&app->schema, out, *out_len, &written);
    if (st == ODX_OK) { *out_len = (uint16_t)written; }
    return st;
}

static odx_status_t on_node_cmd_prepare(void *ctx, uint16_t cmd_id, const uint8_t *p, uint16_t len) {
    (void)cmd_id;
    demo_node_app_t *app = (demo_node_app_t *)ctx;
    odx_cbor_dec_t dec;
    odx_cbor_dec_init(&dec, p, len);
    size_t pairs = 0U;
    if ((odx_cbor_dec_get_map(&dec, &pairs) != ODX_OK) || (pairs != 1U)) { return ODX_ERR_CBOR_TYPE; }
    const char *key = NULL;
    size_t klen = 0U;
    double gain = 0.0;
    if ((odx_cbor_dec_get_text(&dec, &key, &klen) != ODX_OK) || (odx_cbor_dec_get_f64(&dec, &gain) != ODX_OK)) {
        return ODX_ERR_CBOR_TYPE;
    }
    app->armed = true;
    app->pending_gain = gain;
    return ODX_OK;
}

static odx_status_t on_node_cmd_commit(void *ctx, uint16_t cmd_id) {
    (void)cmd_id;
    demo_node_app_t *app = (demo_node_app_t *)ctx;
    if (!app->armed) { return ODX_ERR_SBO_NOT_ARMED; }
    app->active_gain = app->pending_gain;
    app->armed = false;
    return ODX_OK;
}

static odx_status_t on_node_blob_chunk(void *ctx, uint32_t offset, const uint8_t *d, uint16_t len) {
    demo_node_app_t *app = (demo_node_app_t *)ctx;
    if (((uint64_t)offset + (uint64_t)len) > (uint64_t)sizeof(app->blob_buf)) { return ODX_ERR_BUFFER_TOO_SMALL; }
    memcpy(&app->blob_buf[offset], d, len);
    return ODX_OK;
}

static odx_status_t on_node_blob_finish(void *ctx, uint16_t bt, uint32_t sz, uint32_t crc) {
    (void)bt;
    (void)sz;
    demo_node_app_t *app = (demo_node_app_t *)ctx;
    app->blob_crc = crc;
    app->blob_ok = true;
    return ODX_OK;
}

static void on_host_schema_resp(void *ctx, const odx_hdr_t *hdr, const uint8_t *p, uint16_t len) {
    (void)hdr;
    demo_host_app_t *app = (demo_host_app_t *)ctx;
    if (odx_schema_decode_cbor(p, len, app->fields, ODX_SCHEMA_MAX_FIELDS, &app->schema) == ODX_OK) {
        app->has_schema = true;
    }
}

static void on_host_telemetry(void *ctx, const odx_hdr_t *hdr, const uint8_t *rec, uint16_t rec_sz) {
    demo_host_app_t *app = (demo_host_app_t *)ctx;
    if (!app->has_schema || (hdr->schema_or_cmd != app->schema.schema_id)) { return; }
    odx_field_val_t seq_v, val_v;
    if ((odx_schema_read_field(&app->schema, 0U, rec, rec_sz, &seq_v) == ODX_OK) &&
        (odx_schema_read_field(&app->schema, 1U, rec, rec_sz, &val_v) == ODX_OK)) {
        app->decoded_samples++;
        printf("  [DGRAM] tick=%u seq=%llu val=%.2f\n", (unsigned)hdr->tick_ms, (unsigned long long)seq_v.v.u64,
               (double)val_v.v.f32);
    }
}

static void on_host_response(void *ctx, const odx_hdr_t *hdr, const uint8_t *p, uint16_t len) {
    (void)p;
    (void)len;
    demo_host_app_t *app = (demo_host_app_t *)ctx;
    if ((hdr->msg_type == ODX_MSG_ACK) && (hdr->schema_or_cmd == 0x0001U)) { app->blob_acked = true; }
}

static void on_host_sbo_done(void *ctx, const odx_cmd_result_t *res) {
    demo_host_app_t *app = (demo_host_app_t *)ctx;
    app->sbo_status = res->status;
    app->sbo_acked = (res->status == ODX_OK);
}

static void pump_demo(demo_bus_t *b, odx_session_t *node, odx_session_t *host) {
    uint8_t tmp[1024];
    for (int i = 0; i < 8; ++i) {
        size_t n1 = demo_pop_pipe(&b->a_to_b, tmp, sizeof(tmp));
        if (n1 > 0U) { (void)odx_session_feed(host, tmp, n1); }
        size_t n2 = demo_pop_pipe(&b->b_to_a, tmp, sizeof(tmp));
        if (n2 > 0U) { (void)odx_session_feed(node, tmp, n2); }
        (void)odx_session_poll(node, b->now_ms);
        (void)odx_session_poll(host, b->now_ms);
    }
}

int main(void) {
    demo_bus_t bus;
    memset(&bus, 0, sizeof(bus));
    demo_ep_t ep_node = {&bus, 0U};
    demo_ep_t ep_host = {&bus, 1U};
    odx_dgram_io_t dgram_io = {demo_send_dgram, demo_get_tick, NULL};
    odx_pipe_io_t pipe_io = {demo_send_pipe, demo_get_tick, NULL};

    static const odx_field_desc_t fields[2] = {
        ODX_FIELD(demo_sample_t, sample_seq, 1U, ODX_FIELD_U32),
        ODX_FIELD(demo_sample_t, channel_a, 2U, ODX_FIELD_F32),
    };
    demo_node_app_t node_app;
    memset(&node_app, 0, sizeof(node_app));
    if (ODX_SCHEMA_INIT_FOR(&node_app.schema, demo_sample_t, fields) != ODX_OK) { return 1; }

    demo_host_app_t host_app;
    memset(&host_app, 0, sizeof(host_app));

    odx_app_callbacks_t n_cbs = {0};
    n_cbs.on_schema_read = on_node_schema_read;
    n_cbs.on_cmd_prepare = on_node_cmd_prepare;
    n_cbs.on_cmd_commit = on_node_cmd_commit;
    n_cbs.on_blob_chunk = on_node_blob_chunk;
    n_cbs.on_blob_finish = on_node_blob_finish;

    odx_app_callbacks_t h_cbs = {0};
    h_cbs.on_schema_resp = on_host_schema_resp;
    h_cbs.on_telemetry = on_host_telemetry;
    h_cbs.on_response = on_host_response;

    uint8_t n_rx[ODX_SESSION_MIN_RX_BUF], n_tx[ODX_SESSION_MIN_TX_BUF * 2U];
    uint8_t h_rx[ODX_SESSION_MIN_RX_BUF], h_tx[ODX_SESSION_MIN_TX_BUF * 2U];
    odx_session_t node_pipe, host_pipe;
    odx_session_cfg_t nc = {&pipe_io,     &ep_node, &n_cbs,      &node_app, n_rx,  sizeof(n_rx), n_tx,
                            sizeof(n_tx), 1U,       0x10203040U, 2U,        1000U, 0U,           0U,
                            0U,           0U,       false,       NULL,      0U};
    odx_session_cfg_t hc = {&pipe_io,     &ep_host, &h_cbs,      &host_app, h_rx,  sizeof(h_rx), h_tx,
                            sizeof(h_tx), 2U,       0x50607080U, 1U,        1000U, 0U,           0U,
                            0U,           0U,       false,       NULL,      0U};
    if ((odx_session_init(&node_pipe, &nc) != ODX_OK) || (odx_session_init(&host_pipe, &hc) != ODX_OK)) { return 1; }

    printf("Ordatrix loopback demo (lib v%s)\n", odx_version_string());
    if (odx_session_send_schema_req(&host_pipe, node_app.schema.schema_id, NULL) != ODX_OK) { return 1; }
    pump_demo(&bus, &node_pipe, &host_pipe);
    printf("[1] Host fetched schema 0x%04X (%u fields)\n", host_app.schema.schema_id, host_app.schema.field_count);

    uint8_t dgram_tx_buf[ODX_DEFAULT_FRAME_SIZE];
    odx_dgram_tx_t dgram_tx;
    odx_dgram_rx_t dgram_rx;
    odx_dgram_tx_cfg_t utc = {&dgram_io, &ep_node, dgram_tx_buf, sizeof(dgram_tx_buf), 1U, 0x10203040U, 500U, 0U, 0U};
    odx_dgram_rx_cfg_t urc = {&dgram_io, &h_cbs, &host_app, 1U, 0U, NULL, 0U, 0U};
    if ((odx_dgram_tx_init(&dgram_tx, &utc) != ODX_OK) || (odx_dgram_rx_init(&dgram_rx, &urc) != ODX_OK)) { return 1; }

    for (uint32_t s = 1U; s <= 3U; ++s) {
        demo_sample_t sample;
        sample.sample_seq = s;
        sample.channel_a = 12.5F * (float)s;
        (void)ODX_DGRAM_PUSH_STRUCT(&dgram_tx, node_app.schema.schema_id, 100U + s * 10U, &sample);
    }
    (void)odx_dgram_flush(&dgram_tx);
    while (bus.dgram_count > 0U) {
        const demo_dgram_slot_t *slot = &bus.dgram_q[bus.dgram_head];
        (void)odx_dgram_feed(&dgram_rx, slot->data, slot->len, 150U);
        bus.dgram_head = (bus.dgram_head + 1U) % DEMO_DGRAM_CAP;
        bus.dgram_count--;
    }
    printf("[2] Decoded %u datagram telemetry samples dynamically\n", (unsigned)host_app.decoded_samples);

    uint8_t cbor[32];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 1U);
    (void)odx_cbor_enc_cstr(&enc, "gain");
    (void)odx_cbor_enc_f64(&enc, 1.25);
    (void)odx_session_exec_sbo(&host_pipe, 0x0010U, cbor, (uint16_t)odx_cbor_enc_size(&enc), 1000U, on_host_sbo_done,
                               &host_app, NULL);
    pump_demo(&bus, &node_pipe, &host_pipe);
    printf("[3] SBO Prepare->Commit ok=%d status=%d gain=%.2f\n", host_app.sbo_acked ? 1 : 0, (int)host_app.sbo_status,
           node_app.active_gain);

    uint8_t image[2560];
    for (size_t i = 0U; i < sizeof(image); ++i) {
        image[i] = (uint8_t)((i * 19U) & 0xFFU);
    }
    odx_blob_tx_t btx;
    (void)odx_blob_tx_init(&btx, &host_pipe, 0x0001U, image, (uint32_t)sizeof(image), ODX_BLOB_MAX_CHUNK_DATA);
    (void)odx_blob_tx_send_start(&btx, NULL);
    pump_demo(&bus, &node_pipe, &host_pipe);
    while (btx.offset < btx.total_size) {
        (void)odx_blob_tx_send_next_chunk(&btx, NULL);
        pump_demo(&bus, &node_pipe, &host_pipe);
    }
    (void)odx_blob_tx_send_finish(&btx, NULL);
    pump_demo(&bus, &node_pipe, &host_pipe);
    printf("[4] BLOB 2560 B verified CRC=0x%08X ok=%d\n", (unsigned)node_app.blob_crc,
           (node_app.blob_ok && host_app.blob_acked) ? 1 : 0);

    return (host_app.has_schema && (host_app.decoded_samples == 3U) && host_app.sbo_acked && node_app.blob_ok &&
            (node_app.blob_crc == odx_crc32c(image, sizeof(image))))
               ? 0
               : 1;
}
