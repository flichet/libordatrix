/* SPDX-License-Identifier: Apache-2.0 */
#include "mock_io.h"

#include <string.h>

static odx_mock_bus_t *g_active_mock_bus = NULL;

static uint32_t odx_mock_hw_crc(odx_crc_profile_t profile, const void *data, size_t len) {
    if (g_active_mock_bus != NULL) { g_active_mock_bus->hw_crc_calls++; }
    return odx_crc_compute(profile, data, len);
}

static uint32_t odx_mock_get_tick_ms(void *io_ctx) {
    const odx_mock_ep_ctx_t *ep = (const odx_mock_ep_ctx_t *)io_ctx;
    if ((ep == NULL) || (ep->bus == NULL)) { return 0U; }
    return ep->bus->now_ms;
}

static int32_t odx_mock_send_dgram(void *io_ctx, const uint8_t *frame, uint16_t len) {
    odx_mock_ep_ctx_t *ep = (odx_mock_ep_ctx_t *)io_ctx;
    if ((ep == NULL) || (ep->bus == NULL) || (frame == NULL)) { return (int32_t)ODX_ERR_INVALID_ARG; }
    odx_mock_dgram_queue_t *q = (ep->dir == 0U) ? &ep->bus->dgram_a_to_b : &ep->bus->dgram_b_to_a;
    if (!odx_mock_dgram_push(q, frame, len)) {
        q->dropped++;
        return (int32_t)ODX_ERR_TX_BUSY;
    }
    return (int32_t)len;
}

static int32_t odx_mock_send_pipe(void *io_ctx, const uint8_t *data, uint16_t len) {
    odx_mock_ep_ctx_t *ep = (odx_mock_ep_ctx_t *)io_ctx;
    if ((ep == NULL) || (ep->bus == NULL) || ((len > 0U) && (data == NULL))) { return (int32_t)ODX_ERR_INVALID_ARG; }
    odx_mock_pipe_t *p = (ep->dir == 0U) ? &ep->bus->pipe_a_to_b : &ep->bus->pipe_b_to_a;
    if (p->force_error < 0) { return p->force_error; }
    if (p->stalled || (len == 0U)) { return 0; }
    uint16_t limit = len;
    if ((p->max_send_chunk > 0U) && (limit > p->max_send_chunk)) { limit = p->max_send_chunk; }
    size_t written = odx_mock_pipe_push_raw(p, data, limit);
    p->bytes_sent += (uint64_t)written;
    return (int32_t)written;
}

static int32_t odx_mock_tr_poll(void *ctx, void *link_ptr, uint32_t now_ms) {
    (void)now_ms;
    odx_mock_ep_ctx_t *ep = (odx_mock_ep_ctx_t *)ctx;
    odx_link_t *link = (odx_link_t *)link_ptr;
    if ((ep == NULL) || (ep->bus == NULL) || (link == NULL)) { return (int32_t)ODX_ERR_INVALID_ARG; }
    odx_mock_dgram_queue_t *dq = (ep->dir == 0U) ? &ep->bus->dgram_b_to_a : &ep->bus->dgram_a_to_b;
    odx_mock_pipe_t *pq = (ep->dir == 0U) ? &ep->bus->pipe_b_to_a : &ep->bus->pipe_a_to_b;
    uint8_t tmp[ODX_MAX_FRAME_SIZE];
    uint16_t dlen = 0U;
    while (odx_mock_dgram_pop(dq, tmp, &dlen)) {
        (void)odx_link_feed_dgram(link, tmp, dlen, ep->bus->now_ms);
    }
    for (int iter = 0; iter < 16; ++iter) {
        size_t got = odx_mock_pipe_pop(pq, tmp, sizeof(tmp));
        if (got == 0U) { break; }
        (void)odx_link_feed_bytes(link, tmp, got);
    }
    return (int32_t)ODX_OK;
}

static bool odx_mock_tr_is_ready(void *ctx) {
    const odx_mock_ep_ctx_t *ep = (const odx_mock_ep_ctx_t *)ctx;
    if ((ep == NULL) || (ep->bus == NULL)) { return false; }
    return (ep->dir == 0U) ? ep->bus->ready_a : ep->bus->ready_b;
}

void odx_mock_bus_init(odx_mock_bus_t *bus, bool use_hw_crc) {
    if (bus == NULL) { return; }
    memset(bus, 0, sizeof(*bus));
    bus->use_hw_crc = use_hw_crc;
    bus->ready_a = true;
    bus->ready_b = true;

    bus->ctx_a.bus = bus;
    bus->ctx_a.dir = 0U;
    bus->ctx_b.bus = bus;
    bus->ctx_b.dir = 1U;

    g_active_mock_bus = bus;

    bus->dgram_io_a.send_dgram = odx_mock_send_dgram;
    bus->dgram_io_a.get_tick_ms = odx_mock_get_tick_ms;
    bus->dgram_io_a.crc = use_hw_crc ? odx_mock_hw_crc : NULL;
    bus->dgram_io_b = bus->dgram_io_a;

    bus->pipe_io_a.send_bytes = odx_mock_send_pipe;
    bus->pipe_io_a.get_tick_ms = odx_mock_get_tick_ms;
    bus->pipe_io_a.crc = use_hw_crc ? odx_mock_hw_crc : NULL;
    bus->pipe_io_b = bus->pipe_io_a;

    bus->transport_a.send_fast = odx_mock_send_dgram;
    bus->transport_a.send_reliable = odx_mock_send_pipe;
    bus->transport_a.poll = odx_mock_tr_poll;
    bus->transport_a.get_tick_ms = odx_mock_get_tick_ms;
    bus->transport_a.crc = use_hw_crc ? odx_mock_hw_crc : NULL;
    bus->transport_a.is_ready = odx_mock_tr_is_ready;
    bus->transport_b = bus->transport_a;
}

void odx_mock_bus_advance_ms(odx_mock_bus_t *bus, uint32_t delta_ms) {
    if (bus != NULL) { bus->now_ms += delta_ms; }
}

bool odx_mock_dgram_push(odx_mock_dgram_queue_t *q, const uint8_t *data, uint16_t len) {
    if ((q == NULL) || (data == NULL) || (len > ODX_MAX_FRAME_SIZE + 16U)) { return false; }
    if (q->count >= ODX_MOCK_DGRAM_Q_CAP) { return false; }
    memcpy(q->items[q->tail].data, data, len);
    q->items[q->tail].len = len;
    q->tail = (q->tail + 1U) % ODX_MOCK_DGRAM_Q_CAP;
    q->count++;
    q->enqueued++;
    return true;
}

bool odx_mock_dgram_pop(odx_mock_dgram_queue_t *q, uint8_t *out, uint16_t *out_len) {
    if ((q == NULL) || (out == NULL) || (out_len == NULL) || (q->count == 0U)) { return false; }
    uint16_t len = q->items[q->head].len;
    memcpy(out, q->items[q->head].data, len);
    *out_len = len;
    q->head = (q->head + 1U) % ODX_MOCK_DGRAM_Q_CAP;
    q->count--;
    return true;
}

size_t odx_mock_pipe_push_raw(odx_mock_pipe_t *pipe, const uint8_t *data, size_t len) {
    if ((pipe == NULL) || (data == NULL) || (len == 0U)) { return 0U; }
    size_t avail = ODX_MOCK_PIPE_BUF_CAP - pipe->count;
    size_t to_write = (len < avail) ? len : avail;
    for (size_t i = 0U; i < to_write; ++i) {
        pipe->buf[pipe->tail] = data[i];
        pipe->tail = (pipe->tail + 1U) % ODX_MOCK_PIPE_BUF_CAP;
    }
    pipe->count += to_write;
    return to_write;
}

size_t odx_mock_pipe_pop(odx_mock_pipe_t *pipe, uint8_t *out, size_t max_len) {
    if ((pipe == NULL) || (out == NULL) || (max_len == 0U) || (pipe->count == 0U)) { return 0U; }
    size_t to_read = (max_len < pipe->count) ? max_len : pipe->count;
    for (size_t i = 0U; i < to_read; ++i) {
        out[i] = pipe->buf[pipe->head];
        pipe->head = (pipe->head + 1U) % ODX_MOCK_PIPE_BUF_CAP;
    }
    pipe->count -= to_read;
    return to_read;
}
