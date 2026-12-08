/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_amp_shm.h"

#include <string.h>

#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
static inline void odx_amp_msvc_fence(void) {
    long fence = 0L;
    (void)_InterlockedOr(&fence, 0L);
}
static inline void odx_amp_acquire(void) { odx_amp_msvc_fence(); }
static inline void odx_amp_release(void) { odx_amp_msvc_fence(); }
static inline uint32_t odx_amp_load_u32(const volatile uint32_t *p) {
    uint32_t v = *p;
    odx_amp_msvc_fence();
    return v;
}
static inline void odx_amp_store_u32(volatile uint32_t *p, uint32_t v) {
    odx_amp_msvc_fence();
    *p = v;
}
#elif defined(__GNUC__) || defined(__clang__)
static inline void odx_amp_acquire(void) { __atomic_thread_fence(__ATOMIC_ACQUIRE); }
static inline void odx_amp_release(void) { __atomic_thread_fence(__ATOMIC_RELEASE); }
static inline uint32_t odx_amp_load_u32(const volatile uint32_t *p) {
#if defined(__GCC_HAVE_SYNC_COMPARE_AND_SWAP_4)
    return __atomic_load_n(p, __ATOMIC_ACQUIRE);
#else
    uint32_t v = *p;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    return v;
#endif
}
static inline void odx_amp_store_u32(volatile uint32_t *p, uint32_t v) {
#if defined(__GCC_HAVE_SYNC_COMPARE_AND_SWAP_4)
    __atomic_store_n(p, v, __ATOMIC_RELEASE);
#else
    __atomic_thread_fence(__ATOMIC_RELEASE);
    *p = v;
#endif
}
#elif !defined(__STDC_NO_ATOMICS__)
#include <stdatomic.h>
static inline void odx_amp_acquire(void) { atomic_thread_fence(memory_order_acquire); }
static inline void odx_amp_release(void) { atomic_thread_fence(memory_order_release); }
static inline uint32_t odx_amp_load_u32(const volatile uint32_t *p) {
    uint32_t v = *p;
    atomic_thread_fence(memory_order_acquire);
    return v;
}
static inline void odx_amp_store_u32(volatile uint32_t *p, uint32_t v) {
    atomic_thread_fence(memory_order_release);
    *p = v;
}
#else
static inline void odx_amp_acquire(void) {}
static inline void odx_amp_release(void) {}
static inline uint32_t odx_amp_load_u32(const volatile uint32_t *p) { return *p; }
static inline void odx_amp_store_u32(volatile uint32_t *p, uint32_t v) { *p = v; }
#endif

static bool odx_amp_is_aligned64(const void *p) {
    return (p != NULL) && (((uintptr_t)p & (uintptr_t)(ODX_AMP_CACHE_LINE - 1U)) == 0U);
}

static uint32_t odx_amp_ring_stride(uint32_t shm_bytes) {
    uint32_t half = shm_bytes / 2U;
    return half & ~(uint32_t)(ODX_AMP_CACHE_LINE - 1U);
}

static void odx_amp_cache_clean_aligned(const odx_amp_shm_ops_t *ops, const void *addr, uint32_t len) {
    if ((ops == NULL) || (ops->cache_clean == NULL) || (addr == NULL) || (len == 0U)) { return; }
    uintptr_t mask = (uintptr_t)(ODX_AMP_CACHE_LINE - 1U);
    uintptr_t start = (uintptr_t)addr & ~mask;
    uintptr_t end = ((uintptr_t)addr + (uintptr_t)len + mask) & ~mask;
    ops->cache_clean(ops->user_ctx, (const void *)start, (uint32_t)(end - start));
}

static void odx_amp_cache_inv_aligned(const odx_amp_shm_ops_t *ops, void *addr, uint32_t len) {
    if ((ops == NULL) || (ops->cache_invalidate == NULL) || (addr == NULL) || (len == 0U)) { return; }
    uintptr_t mask = (uintptr_t)(ODX_AMP_CACHE_LINE - 1U);
    uintptr_t start = (uintptr_t)addr & ~mask;
    uintptr_t end = ((uintptr_t)addr + (uintptr_t)len + mask) & ~mask;
    ops->cache_invalidate(ops->user_ctx, (void *)start, (uint32_t)(end - start));
}

odx_status_t odx_amp_shm_format_ex(void *shm_base, uint32_t shm_bytes, const odx_amp_shm_ops_t *ops) {
    if (!odx_amp_is_aligned64(shm_base)) { return ODX_ERR_INVALID_ARG; }
    uint32_t stride = odx_amp_ring_stride(shm_bytes);
    if (stride < (ODX_AMP_RING_HDR_SIZE + ODX_AMP_RING_MIN_CAP)) { return ODX_ERR_BUFFER_TOO_SMALL; }

    uint32_t cap = stride - ODX_AMP_RING_HDR_SIZE;
    odx_amp_shm_ring_hdr_t *r0 = (odx_amp_shm_ring_hdr_t *)shm_base;
    odx_amp_shm_ring_hdr_t *r1 = (odx_amp_shm_ring_hdr_t *)((uintptr_t)shm_base + (uintptr_t)stride);

    memset(r0, 0, sizeof(*r0));
    r0->magic = ODX_AMP_SHM_MAGIC;
    r0->version = ODX_AMP_SHM_VERSION;
    r0->capacity = cap;

    memset(r1, 0, sizeof(*r1));
    r1->magic = ODX_AMP_SHM_MAGIC;
    r1->version = ODX_AMP_SHM_VERSION;
    r1->capacity = cap;

    odx_amp_release();
    odx_amp_cache_clean_aligned(ops, r0, ODX_AMP_RING_HDR_SIZE);
    odx_amp_cache_clean_aligned(ops, r1, ODX_AMP_RING_HDR_SIZE);
    return ODX_OK;
}

odx_status_t odx_amp_shm_format(void *shm_base, uint32_t shm_bytes) {
    return odx_amp_shm_format_ex(shm_base, shm_bytes, NULL);
}

static odx_status_t odx_amp_validate_ring(odx_amp_shm_ring_hdr_t *ring, uint32_t expected_cap,
                                          const odx_amp_shm_ops_t *ops) {
    odx_amp_cache_inv_aligned(ops, ring, ODX_AMP_RING_HDR_SIZE);
    odx_amp_acquire();
    if (ring->magic != ODX_AMP_SHM_MAGIC) { return ODX_ERR_BAD_MAGIC; }
    if (ring->version != ODX_AMP_SHM_VERSION) { return ODX_ERR_BAD_VERSION; }
    if ((ring->capacity < ODX_AMP_RING_MIN_CAP) || (ring->capacity != expected_cap)) { return ODX_ERR_BAD_LENGTH; }
    return ODX_OK;
}

odx_status_t odx_amp_shm_attach(odx_amp_shm_ep_t *ep, void *shm_base, uint32_t shm_bytes, odx_amp_role_t role,
                                const odx_amp_shm_ops_t *ops) {
    if ((ep == NULL) || !odx_amp_is_aligned64(shm_base) ||
        ((role != ODX_AMP_ROLE_CORE0) && (role != ODX_AMP_ROLE_CORE1))) {
        return ODX_ERR_INVALID_ARG;
    }
    uint32_t stride = odx_amp_ring_stride(shm_bytes);
    if (stride < (ODX_AMP_RING_HDR_SIZE + ODX_AMP_RING_MIN_CAP)) { return ODX_ERR_BUFFER_TOO_SMALL; }

    uint32_t cap = stride - ODX_AMP_RING_HDR_SIZE;
    odx_amp_shm_ring_hdr_t *r0 = (odx_amp_shm_ring_hdr_t *)shm_base;
    odx_amp_shm_ring_hdr_t *r1 = (odx_amp_shm_ring_hdr_t *)((uintptr_t)shm_base + (uintptr_t)stride);

    odx_status_t st = odx_amp_validate_ring(r0, cap, ops);
    if (st != ODX_OK) { return st; }
    st = odx_amp_validate_ring(r1, cap, ops);
    if (st != ODX_OK) { return st; }

    memset(ep, 0, sizeof(*ep));
    if (ops != NULL) { ep->ops = *ops; }
    ep->capacity = cap;
    ep->role = role;
    if (role == ODX_AMP_ROLE_CORE0) {
        ep->tx_ring = r0;
        ep->rx_ring = r1;
    } else {
        ep->tx_ring = r1;
        ep->rx_ring = r0;
    }
    ep->tx_data = ((uint8_t *)ep->tx_ring) + (size_t)ODX_AMP_RING_HDR_SIZE;
    ep->rx_data = ((uint8_t *)ep->rx_ring) + (size_t)ODX_AMP_RING_HDR_SIZE;
    return ODX_OK;
}

void odx_amp_shm_detach(odx_amp_shm_ep_t *ep) {
    if (ep != NULL) { memset(ep, 0, sizeof(*ep)); }
}

static bool odx_amp_shm_ring_valid(const odx_amp_shm_ring_hdr_t *hdr, uint32_t cap, uint32_t *out_r, uint32_t *out_w) {
    uint32_t ring_cap = odx_amp_load_u32(&hdr->capacity);
    uint32_t r = odx_amp_load_u32(&hdr->read_idx);
    uint32_t w = odx_amp_load_u32(&hdr->write_idx);
    if ((cap < ODX_AMP_RING_MIN_CAP) || (ring_cap != cap) || (r >= cap) || (w >= cap)) { return false; }
    *out_r = r;
    *out_w = w;
    return true;
}

static void odx_amp_shm_write_ring_bytes(odx_amp_shm_ep_t *ep, odx_amp_shm_ring_hdr_t *tx, uint32_t w, uint32_t n,
                                         const uint8_t *data) {
    uint32_t cap = ep->capacity;
    uint32_t part1 = cap - w;
    if (part1 > n) { part1 = n; }
    memcpy(ep->tx_data + w, data, part1);
    odx_amp_cache_clean_aligned(&ep->ops, ep->tx_data + w, part1);
    if (part1 < n) {
        uint32_t part2 = n - part1;
        memcpy(ep->tx_data, data + part1, part2);
        odx_amp_cache_clean_aligned(&ep->ops, ep->tx_data, part2);
    }
    uint32_t next_w = (n >= (cap - w)) ? (n - (cap - w)) : (w + n);
    uint32_t seq = odx_amp_load_u32(&tx->notify_seq);
    odx_amp_store_u32(&tx->notify_seq, seq + 1U);
    odx_amp_release();
    odx_amp_store_u32(&tx->write_idx, next_w);
    odx_amp_cache_clean_aligned(&ep->ops, ((uint8_t *)tx) + ODX_AMP_CACHE_LINE, ODX_AMP_CACHE_LINE);
}

static bool odx_amp_shm_write_args_ok(const odx_amp_shm_ep_t *ep, const uint8_t *data, uint16_t len) {
    return (ep != NULL) && (ep->tx_ring != NULL) && (ep->tx_data != NULL) && ((len == 0U) || (data != NULL));
}

int32_t odx_amp_shm_write(odx_amp_shm_ep_t *ep, const uint8_t *data, uint16_t len) {
    if (!odx_amp_shm_write_args_ok(ep, data, len)) { return (int32_t)ODX_ERR_INVALID_ARG; }
    if (len == 0U) { return 0; }

    odx_amp_shm_ring_hdr_t *tx = ep->tx_ring;
    uint32_t cap = ep->capacity;
    odx_amp_cache_inv_aligned(&ep->ops, ((uint8_t *)tx) + (2U * (size_t)ODX_AMP_CACHE_LINE), ODX_AMP_CACHE_LINE);
    uint32_t r = 0U;
    uint32_t w = 0U;
    if (!odx_amp_shm_ring_valid(tx, cap, &r, &w)) { return (int32_t)ODX_ERR_IO; }

    uint32_t used = (w >= r) ? (w - r) : (cap - r + w);
    uint32_t free_bytes = (cap - 1U) - used;
    if (free_bytes == 0U) {
        uint32_t drops = odx_amp_load_u32(&tx->tx_drops);
        odx_amp_store_u32(&tx->tx_drops, drops + 1U);
        odx_amp_cache_clean_aligned(&ep->ops, ((uint8_t *)tx) + ODX_AMP_CACHE_LINE, ODX_AMP_CACHE_LINE);
        return 0;
    }

    uint32_t n = ((uint32_t)len < free_bytes) ? (uint32_t)len : free_bytes;
    odx_amp_shm_write_ring_bytes(ep, tx, w, n, data);
    if (ep->ops.notify_peer != NULL) { ep->ops.notify_peer(ep->ops.user_ctx); }
    return (int32_t)n;
}

static void odx_amp_shm_read_ring_bytes(odx_amp_shm_ep_t *ep, odx_amp_shm_ring_hdr_t *rx, uint32_t r, uint32_t n,
                                        uint8_t *out) {
    uint32_t rcap = ep->capacity;
    uint32_t part1 = rcap - r;
    if (part1 > n) { part1 = n; }
    odx_amp_cache_inv_aligned(&ep->ops, ep->rx_data + r, part1);
    odx_amp_acquire();
    memcpy(out, ep->rx_data + r, part1);
    if (part1 < n) {
        uint32_t part2 = n - part1;
        odx_amp_cache_inv_aligned(&ep->ops, ep->rx_data, part2);
        odx_amp_acquire();
        memcpy(out + part1, ep->rx_data, part2);
    }
    uint32_t next_r = (n >= (rcap - r)) ? (n - (rcap - r)) : (r + n);
    uint32_t rseq = odx_amp_load_u32(&rx->rx_seq);
    odx_amp_store_u32(&rx->rx_seq, rseq + 1U);
    odx_amp_release();
    odx_amp_store_u32(&rx->read_idx, next_r);
    odx_amp_cache_clean_aligned(&ep->ops, ((uint8_t *)rx) + (2U * (size_t)ODX_AMP_CACHE_LINE), ODX_AMP_CACHE_LINE);
}

static bool odx_amp_shm_read_args_ok(const odx_amp_shm_ep_t *ep, const uint8_t *out, size_t cap) {
    return (ep != NULL) && (ep->rx_ring != NULL) && (ep->rx_data != NULL) && ((cap == 0U) || (out != NULL));
}

odx_status_t odx_amp_shm_read(odx_amp_shm_ep_t *ep, uint8_t *out, size_t cap, size_t *out_len) {
    if (out_len == NULL) { return ODX_ERR_INVALID_ARG; }
    *out_len = 0U;
    if (!odx_amp_shm_read_args_ok(ep, out, cap)) { return ODX_ERR_INVALID_ARG; }
    if (cap == 0U) { return ODX_OK; }

    odx_amp_shm_ring_hdr_t *rx = ep->rx_ring;
    uint32_t rcap = ep->capacity;
    odx_amp_cache_inv_aligned(&ep->ops, ((uint8_t *)rx) + ODX_AMP_CACHE_LINE, ODX_AMP_CACHE_LINE);
    uint32_t r = 0U;
    uint32_t w = 0U;
    if (!odx_amp_shm_ring_valid(rx, rcap, &r, &w)) { return ODX_ERR_IO; }

    uint32_t avail = (w >= r) ? (w - r) : (rcap - r + w);
    if (avail == 0U) { return ODX_OK; }

    uint32_t n = (cap < (size_t)avail) ? (uint32_t)cap : avail;
    odx_amp_shm_read_ring_bytes(ep, rx, r, n, out);
    *out_len = (size_t)n;
    return ODX_OK;
}

static int32_t odx_amp_shm_pipe_send(void *io_ctx, const uint8_t *data, uint16_t len) {
    return odx_amp_shm_write((odx_amp_shm_ep_t *)io_ctx, data, len);
}

static uint32_t odx_amp_shm_pipe_tick(void *io_ctx) {
    const odx_amp_shm_ep_t *ep = (const odx_amp_shm_ep_t *)io_ctx;
    if (ep == NULL) { return 0U; }
    if (ep->ops.get_tick_ms != NULL) { return ep->ops.get_tick_ms(ep->ops.user_ctx); }
    return ep->last_now_ms;
}

static const odx_pipe_io_t k_odx_amp_shm_pipe_io = {odx_amp_shm_pipe_send, odx_amp_shm_pipe_tick, NULL};

const odx_pipe_io_t *odx_amp_shm_pipe_io(void) { return &k_odx_amp_shm_pipe_io; }

odx_pipe_io_t odx_amp_shm_make_pipe_io(const odx_amp_shm_ep_t *ep) {
    odx_pipe_io_t io = k_odx_amp_shm_pipe_io;
    io.get_tick_ms = ((ep != NULL) && (ep->ops.get_tick_ms != NULL)) ? odx_amp_shm_pipe_tick : NULL;
    io.crc = (ep != NULL) ? ep->ops.crc : NULL;
    return io;
}

static odx_status_t odx_amp_shm_pump_rx(odx_amp_shm_ep_t *ep, odx_link_t *link) {
    uint8_t rx_buf[128];
    for (int iter = 0; iter < 256; ++iter) {
        size_t got = 0U;
        odx_status_t st = odx_amp_shm_read(ep, rx_buf, sizeof(rx_buf), &got);
        if (st != ODX_OK) { return st; }
        if (got == 0U) { break; }
        st = odx_link_feed_bytes(link, rx_buf, got);
        if (st != ODX_OK) { return st; }
    }
    return ODX_OK;
}

static int32_t odx_amp_shm_tr_poll(void *ctx, void *link_ptr, uint32_t now_ms) {
    odx_amp_shm_ep_t *ep = (odx_amp_shm_ep_t *)ctx;
    odx_link_t *link = (odx_link_t *)link_ptr;
    if ((ep == NULL) || (link == NULL)) { return (int32_t)ODX_ERR_INVALID_ARG; }
    ep->last_now_ms = now_ms;
    return (int32_t)odx_amp_shm_pump_rx(ep, link);
}

static bool odx_amp_shm_tr_is_ready(void *ctx) {
    const odx_amp_shm_ep_t *ep = (const odx_amp_shm_ep_t *)ctx;
    return (ep != NULL) && (ep->tx_ring != NULL) && (ep->rx_ring != NULL);
}

odx_transport_t odx_amp_shm_transport(const odx_amp_shm_ep_t *ep) {
    odx_transport_t tr = {NULL,
                          odx_amp_shm_pipe_send,
                          odx_amp_shm_tr_poll,
                          ((ep != NULL) && (ep->ops.get_tick_ms != NULL)) ? odx_amp_shm_pipe_tick : NULL,
                          (ep != NULL) ? ep->ops.crc : NULL,
                          odx_amp_shm_tr_is_ready,
                          ODX_TRANSPORT_CAP_RELIABLE_PIPE};
    return tr;
}

static odx_status_t odx_amp_shm_sync_clocks(odx_amp_shm_ep_t *ep, odx_link_t *link, uint32_t now_ms) {
    if (!link->has_pipe) { return ODX_OK; }
    if (link->session.has_clock) {
        link->session.last_poll_ms = now_ms;
        return ODX_OK;
    }
    if (ep->ops.get_tick_ms == NULL) {
        if (link->session.client_txn.state != (uint8_t)ODX_TXN_IDLE) { link->session.client_txn.started_ms = now_ms; }
        if (link->session.pending_req.active) { link->session.pending_req.sent_ms = now_ms; }
        if (link->auto_sbo_active) { link->auto_sbo_started_ms = now_ms; }
    }
    return odx_link_poll(link, now_ms);
}

odx_status_t odx_amp_shm_step(odx_amp_shm_ep_t *ep, odx_link_t *link, uint32_t now_ms) {
    if ((ep == NULL) || (link == NULL)) { return ODX_ERR_INVALID_ARG; }
    ep->last_now_ms = now_ms;
    odx_status_t pst = odx_amp_shm_sync_clocks(ep, link, now_ms);
    if (pst != ODX_OK) { return pst; }
    odx_status_t st = odx_amp_shm_pump_rx(ep, link);
    if (st != ODX_OK) { return st; }
    return odx_link_poll(link, now_ms);
}
