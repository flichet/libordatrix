/* SPDX-License-Identifier: Apache-2.0 */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <time.h>
#endif

#include "ordatrix/ordatrix.h"

#define BENCH_PIPE_CAP 4096U

static volatile uint64_t g_bench_sink = 0ULL;

static uint64_t bench_now_ns(void) {
#ifdef _WIN32
    static LARGE_INTEGER freq = {0};
    LARGE_INTEGER cnt;
    if (freq.QuadPart == 0) { QueryPerformanceFrequency(&freq); }
    QueryPerformanceCounter(&cnt);
    uint64_t whole = (uint64_t)(cnt.QuadPart / freq.QuadPart);
    uint64_t rem = (uint64_t)(cnt.QuadPart % freq.QuadPart);
    return (whole * 1000000000ULL) + ((rem * 1000000000ULL) / (uint64_t)freq.QuadPart);
#else
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) { return 0ULL; }
    return ((uint64_t)ts.tv_sec * 1000000000ULL) + (uint64_t)ts.tv_nsec;
#endif
}

static void bench_print_row(const char *name, uint64_t iters, uint64_t bpo, uint64_t elapsed_ns) {
    uint64_t dt = (elapsed_ns == 0ULL) ? 1ULL : elapsed_ns;
    double ns_op = (double)dt / (double)iters;
    double mb_s = ((double)iters * (double)bpo * 1000.0) / (double)dt;
    printf("| %-42s | %10llu | %10.1f | %10.2f |\n", name, (unsigned long long)iters, ns_op, mb_s);
}

static bool run_bench_crc32c(size_t buf_len, uint64_t iters, const char *label) {
    uint8_t buf[1408];
    for (size_t i = 0U; i < sizeof(buf); ++i) {
        buf[i] = (uint8_t)((i * 37U + 11U) & 0xFFU);
    }
    if (buf_len > sizeof(buf)) { return false; }
    g_bench_sink ^= odx_crc32c(buf, buf_len);
    uint64_t t0 = bench_now_ns();
    uint32_t acc = 0U;
    for (uint64_t i = 0ULL; i < iters; ++i) {
        buf[0] = (uint8_t)(i & 0xFFU);
        acc ^= odx_crc32c(buf, buf_len);
    }
    uint64_t dt = bench_now_ns() - t0;
    g_bench_sink ^= acc;
    bench_print_row(label, iters, (uint64_t)buf_len, dt);
    return true;
}

static bool run_bench_frame(uint64_t iters) {
    uint8_t payload[64], wire[ODX_DEFAULT_FRAME_SIZE];
    for (size_t i = 0U; i < sizeof(payload); ++i) {
        payload[i] = (uint8_t)(i ^ 0x5AU);
    }
    odx_hdr_t hdr = {ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_TELEMETRY_BATCH,  1U, ODX_FLAG_NONE, 0x11223344U, 1U,
                     1000U,           0x0010U,           (uint16_t)sizeof(payload)};
    odx_hdr_t out_hdr;
    const uint8_t *out_pay = NULL;
    uint64_t t0 = bench_now_ns();
    for (uint64_t i = 0ULL; i < iters; ++i) {
        uint16_t out_len = 0U;
        hdr.seq_or_req_id = (uint32_t)(i + 1ULL);
        if ((odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &hdr, payload, wire, (uint16_t)sizeof(wire), &out_len, NULL) !=
             ODX_OK) ||
            (odx_frame_validate(ODX_CHANNEL_DGRAM, 0U, wire, out_len, &out_hdr, &out_pay, NULL) != ODX_OK)) {
            return false;
        }
        g_bench_sink ^= out_hdr.seq_or_req_id ^ out_pay[0];
    }
    bench_print_row("odx_frame_encode + validate (64 B)", iters, (uint64_t)(ODX_ENVELOPE_OVERHEAD + sizeof(payload)),
                    bench_now_ns() - t0);
    return true;
}

static bool run_bench_cbor(uint64_t iters) {
    uint8_t buf[64];
    size_t enc_sz = 0U;
    uint64_t t0 = bench_now_ns();
    for (uint64_t i = 0ULL; i < iters; ++i) {
        odx_cbor_enc_t enc;
        odx_cbor_enc_init(&enc, buf, sizeof(buf));
        if ((odx_cbor_enc_map(&enc, 2U) != ODX_OK) || (odx_cbor_enc_cstr(&enc, "kp") != ODX_OK) ||
            (odx_cbor_enc_f32(&enc, 1.5F + (float)(i & 15U)) != ODX_OK) || (odx_cbor_enc_cstr(&enc, "sp") != ODX_OK) ||
            (odx_cbor_enc_f64(&enc, 42.25) != ODX_OK)) {
            return false;
        }
        enc_sz = odx_cbor_enc_size(&enc);
        odx_cbor_dec_t dec;
        odx_cbor_dec_init(&dec, buf, enc_sz);
        size_t pairs = 0U, l1 = 0U, l2 = 0U;
        const char *k1 = NULL, *k2 = NULL;
        float f32v = 0.0F;
        double f64v = 0.0;
        if ((odx_cbor_dec_get_map(&dec, &pairs) != ODX_OK) || (pairs != 2U) ||
            (odx_cbor_dec_get_text(&dec, &k1, &l1) != ODX_OK) || (odx_cbor_dec_get_f32(&dec, &f32v) != ODX_OK) ||
            (odx_cbor_dec_get_text(&dec, &k2, &l2) != ODX_OK) || (odx_cbor_dec_get_f64(&dec, &f64v) != ODX_OK)) {
            return false;
        }
        g_bench_sink ^= (uint64_t)enc_sz + (uint64_t)f32v + (uint64_t)f64v;
    }
    bench_print_row("micro-CBOR encode + decode (f32+f64)", iters, (uint64_t)enc_sz, bench_now_ns() - t0);
    return true;
}

typedef struct {
    uint8_t frame[ODX_DEFAULT_FRAME_SIZE];
    uint16_t len;
    uint32_t now_ms;
    uint32_t rx_count;
} bench_dgram_ctx_t;

static int32_t bench_send_dgram(void *io_ctx, const uint8_t *frame, uint16_t len) {
    bench_dgram_ctx_t *ctx = (bench_dgram_ctx_t *)io_ctx;
    memcpy(ctx->frame, frame, len);
    ctx->len = len;
    return (int32_t)len;
}
static uint32_t bench_dgram_tick(void *io_ctx) { return ((const bench_dgram_ctx_t *)io_ctx)->now_ms; }
static void bench_on_telemetry(void *ctx, const odx_hdr_t *h, const uint8_t *r, uint16_t sz) {
    (void)h;
    (void)r;
    (void)sz;
    ((bench_dgram_ctx_t *)ctx)->rx_count++;
}

static bool run_bench_dgram(uint64_t iters) {
    bench_dgram_ctx_t ctx = {0};
    odx_dgram_io_t io = {bench_send_dgram, bench_dgram_tick, NULL};
    odx_app_callbacks_t cbs = {0};
    cbs.on_telemetry = bench_on_telemetry;
    uint8_t tx_buf[ODX_DEFAULT_FRAME_SIZE], rec[16];
    memset(rec, 0x22, sizeof(rec));
    odx_dgram_tx_t tx;
    odx_dgram_rx_t rx;
    odx_dgram_tx_cfg_t tcfg = {&io, &ctx, tx_buf, (uint16_t)sizeof(tx_buf), 1U, 0x1001U, 500U, 0U, 0U};
    odx_dgram_rx_cfg_t rcfg = {&io, &cbs, &ctx, 1U, 0U, NULL, 0U, 0U};
    if ((odx_dgram_tx_init(&tx, &tcfg) != ODX_OK) || (odx_dgram_rx_init(&rx, &rcfg) != ODX_OK)) { return false; }
    uint64_t total_bytes = 0ULL, t0 = bench_now_ns();
    for (uint64_t i = 0ULL; i < iters; ++i) {
        ctx.now_ms += 1U;
        ctx.len = 0U;
        for (uint32_t k = 0U; k < 10U; ++k) {
            if (odx_dgram_push_record(&tx, 1U, ctx.now_ms, rec, (uint16_t)sizeof(rec)) != ODX_OK) { return false; }
        }
        if ((odx_dgram_flush(&tx) != ODX_OK) || (ctx.len == 0U) ||
            (odx_dgram_feed(&rx, ctx.frame, ctx.len, ctx.now_ms) != ODX_OK)) {
            return false;
        }
        total_bytes += (uint64_t)ctx.len;
    }
    uint64_t dt = bench_now_ns() - t0;
    g_bench_sink ^= ctx.rx_count;
    bench_print_row("odx_dgram batch push/flush/feed (x10)", iters, total_bytes / iters, dt);
    return ctx.rx_count == (uint32_t)(iters * 10ULL);
}

typedef struct {
    uint8_t buf[BENCH_PIPE_CAP];
    size_t head, tail, count;
    uint64_t tx_total;
} bench_ring_t;

typedef struct {
    bench_ring_t a_to_b, b_to_a;
    uint32_t now_ms;
    bool done_ok;
} bench_pipe_ctx_t;

typedef struct {
    bench_pipe_ctx_t *bus;
    uint8_t dir;
} bench_ep_t;

static int32_t bench_pipe_send(void *io_ctx, const uint8_t *data, uint16_t len) {
    bench_ep_t *ep = (bench_ep_t *)io_ctx;
    bench_ring_t *r = (ep->dir == 0U) ? &ep->bus->a_to_b : &ep->bus->b_to_a;
    size_t avail = BENCH_PIPE_CAP - r->count;
    size_t n = ((size_t)len < avail) ? (size_t)len : avail;
    for (size_t i = 0U; i < n; ++i) {
        r->buf[r->tail] = data[i];
        r->tail = (r->tail + 1U) % BENCH_PIPE_CAP;
    }
    r->count += n;
    r->tx_total += (uint64_t)n;
    return (int32_t)n;
}

static size_t bench_pipe_pop(bench_ring_t *r, uint8_t *out, size_t max_len) {
    size_t n = (r->count < max_len) ? r->count : max_len;
    for (size_t i = 0U; i < n; ++i) {
        out[i] = r->buf[r->head];
        r->head = (r->head + 1U) % BENCH_PIPE_CAP;
    }
    r->count -= n;
    return n;
}

static uint32_t bench_pipe_tick(void *io_ctx) { return ((const bench_ep_t *)io_ctx)->bus->now_ms; }
static odx_status_t bench_on_prepare(void *c, uint16_t id, const uint8_t *p, uint16_t l) {
    (void)c;
    (void)id;
    (void)p;
    (void)l;
    return ODX_OK;
}
static odx_status_t bench_on_commit(void *c, uint16_t id) {
    (void)c;
    (void)id;
    return ODX_OK;
}
static void bench_on_done(void *ctx, const odx_cmd_result_t *res) {
    ((bench_pipe_ctx_t *)ctx)->done_ok = (res->status == ODX_OK);
}

static bool bench_pump_bus(bench_pipe_ctx_t *bus, void *node, void *host, bool is_link) {
    uint8_t tmp[512];
    for (int s = 0; (s < 8) && !bus->done_ok; ++s) {
        size_t n1 = bench_pipe_pop(&bus->a_to_b, tmp, sizeof(tmp));
        if (n1 > 0U) {
            (void)(is_link ? odx_link_feed_bytes((odx_link_t *)host, tmp, n1)
                           : odx_session_feed((odx_session_t *)host, tmp, n1));
        }
        size_t n2 = bench_pipe_pop(&bus->b_to_a, tmp, sizeof(tmp));
        if (n2 > 0U) {
            (void)(is_link ? odx_link_feed_bytes((odx_link_t *)node, tmp, n2)
                           : odx_session_feed((odx_session_t *)node, tmp, n2));
        }
        if (is_link) {
            (void)odx_link_poll((odx_link_t *)node, bus->now_ms);
            (void)odx_link_poll((odx_link_t *)host, bus->now_ms);
        } else {
            (void)odx_session_poll((odx_session_t *)node, bus->now_ms);
            (void)odx_session_poll((odx_session_t *)host, bus->now_ms);
        }
    }
    return bus->done_ok;
}

static bool run_bench_sbo(uint64_t iters) {
    bench_pipe_ctx_t bus = {0};
    bench_ep_t ep_node = {&bus, 0U}, ep_host = {&bus, 1U};
    odx_pipe_io_t pio = {bench_pipe_send, bench_pipe_tick, NULL};
    odx_app_callbacks_t ncbs = {0}, hcbs = {0};
    ncbs.on_cmd_prepare = bench_on_prepare;
    ncbs.on_cmd_commit = bench_on_commit;
    static uint8_t n_rx[ODX_SESSION_MIN_RX_BUF], n_tx[ODX_SESSION_MIN_TX_BUF];
    static uint8_t h_rx[ODX_SESSION_MIN_RX_BUF], h_tx[ODX_SESSION_MIN_TX_BUF];
    odx_session_t node, host;
    odx_session_cfg_t nc = {&pio, &ep_node, &ncbs, &bus, n_rx, sizeof(n_rx), n_tx,  sizeof(n_tx), 1U, 0x2001U,
                            2U,   2000U,    1000U, 0U,   0U,   0U,           false, NULL,         0U};
    odx_session_cfg_t hc = {&pio, &ep_host, &hcbs, &bus, h_rx, sizeof(h_rx), h_tx,  sizeof(h_tx), 2U, 0x2002U,
                            1U,   2000U,    1000U, 0U,   0U,   0U,           false, NULL,         0U};
    if ((odx_session_init(&node, &nc) != ODX_OK) || (odx_session_init(&host, &hc) != ODX_OK)) { return false; }
    uint8_t cbor[8];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_uint(&enc, 1U);
    uint16_t clen = (uint16_t)odx_cbor_enc_size(&enc);
    uint64_t t0 = bench_now_ns();
    for (uint64_t i = 0ULL; i < iters; ++i) {
        bus.done_ok = false;
        bus.now_ms += 1U;
        if ((odx_session_exec_sbo(&host, 1U, cbor, clen, 1000U, bench_on_done, &bus, NULL) != ODX_OK) ||
            !bench_pump_bus(&bus, &node, &host, false)) {
            return false;
        }
    }
    bench_print_row("odx_session + SBO (Prepare -> Commit)", iters, (bus.a_to_b.tx_total + bus.b_to_a.tx_total) / iters,
                    bench_now_ns() - t0);
    return true;
}

static bool run_bench_link(uint64_t iters) {
    bench_pipe_ctx_t bus = {0};
    bench_ep_t ep_node = {&bus, 0U}, ep_host = {&bus, 1U};
    odx_pipe_io_t pio = {bench_pipe_send, bench_pipe_tick, NULL};
    static uint8_t n_rx[ODX_SESSION_MIN_RX_BUF], n_tx[ODX_SESSION_MIN_TX_BUF], n_dtx[256];
    static uint8_t h_rx[ODX_SESSION_MIN_RX_BUF], h_tx[ODX_SESSION_MIN_TX_BUF];
    static odx_link_entry_t n_ent[4], h_ent[4];
    static odx_link_rx_sample_t h_rxc[4];
    odx_link_cfg_t nc, hc;
    odx_link_cfg_init(&nc, 1U, 0x3001U);
    nc.pipe_io = &pio;
    nc.pipe_io_ctx = &ep_node;
    nc.pipe_rx_buf = n_rx;
    nc.pipe_rx_buf_cap = sizeof(n_rx);
    nc.pipe_tx_buf = n_tx;
    nc.pipe_tx_buf_cap = sizeof(n_tx);
    nc.dgram_tx_buf = n_dtx;
    nc.dgram_tx_buf_cap = (uint16_t)sizeof(n_dtx);
    nc.pipe_max_frame = 256U;
    nc.entries = n_ent;
    nc.entries_cap = 4U;
    odx_link_cfg_init(&hc, 2U, 0x3002U);
    hc.pipe_io = &pio;
    hc.pipe_io_ctx = &ep_host;
    hc.pipe_rx_buf = h_rx;
    hc.pipe_rx_buf_cap = sizeof(h_rx);
    hc.pipe_tx_buf = h_tx;
    hc.pipe_tx_buf_cap = sizeof(h_tx);
    hc.pipe_max_frame = 256U;
    hc.entries = h_ent;
    hc.entries_cap = 4U;
    hc.rx_cache = h_rxc;
    hc.rx_cache_cap = 4U;
    odx_link_t node, host;
    float kp = 1.0F, cur = 0.0F;
    if ((odx_link_init(&node, &nc) != ODX_OK) || (odx_link_init(&host, &hc) != ODX_OK) ||
        (odx_link_param_bind_f32(&node, 1U, "kp", &kp, 0.0F, 100.0F, ODX_ACCESS_RW) != ODX_OK) ||
        (odx_link_stream_bind_f32(&node, 2U, "cur", &cur, 0U) != ODX_OK)) {
        return false;
    }
    uint64_t t0 = bench_now_ns();
    for (uint64_t i = 0ULL; i < iters; ++i) {
        bus.done_ok = false;
        bus.now_ms += 1U;
        if ((odx_link_stream_f32(&node, 2U, 10.0F + (float)(i & 15U), bus.now_ms) != ODX_OK) ||
            (odx_link_stream_flush(&node) != ODX_OK) ||
            (odx_link_param_set_f32(&host, 1U, 2.5F + (float)(i & 7U), false, 1000U, bench_on_done, &bus) != ODX_OK) ||
            !bench_pump_bus(&bus, &node, &host, true)) {
            return false;
        }
    }
    bench_print_row("odx_link stream + param_set", iters, (bus.a_to_b.tx_total + bus.b_to_a.tx_total) / iters,
                    bench_now_ns() - t0);
    return true;
}

int main(int argc, char **argv) {
    bool quick = false;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--quick") == 0) { quick = true; }
    }
    uint64_t crc_it = quick ? 2000ULL : 200000ULL;
    uint64_t codec_it = quick ? 1000ULL : 100000ULL;
    uint64_t link_it = quick ? 250ULL : 20000ULL;

    printf("| Benchmark                                  | Iterations |      ns/op |       MB/s |\n");
    printf("|--------------------------------------------|-----------:|-----------:|-----------:|\n");
    if (!run_bench_crc32c(64U, crc_it, "CRC-32C (64 B)") ||
        !run_bench_crc32c(1400U, crc_it / 2ULL, "CRC-32C (1400 B)") || !run_bench_frame(codec_it) ||
        !run_bench_cbor(codec_it) || !run_bench_dgram(link_it) || !run_bench_sbo(link_it) || !run_bench_link(link_it)) {
        fprintf(stderr, "Benchmark execution failed\n");
        return 1;
    }
    (void)g_bench_sink;
    return 0;
}
