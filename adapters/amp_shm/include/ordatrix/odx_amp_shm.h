/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_amp_shm.h
 * @brief Lock-free SPSC dual-ring Shared-SRAM (AMP) byte transport adapter for inter-core links.
 */
#ifndef ODX_AMP_SHM_H
#define ODX_AMP_SHM_H

#include <stddef.h>
#include <stdint.h>

#include "ordatrix/odx_io.h"
#include "ordatrix/odx_link.h"
#include "ordatrix/odx_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Optional lock-free dual-ring Shared-SRAM (AMP) inter-core byte transport adapter.
 * Layout is strictly 32/64-bit ABI-invariant (zero pointers, zero size_t in SHM)
 * with producer and consumer indices isolated on separate 64-byte cache lines.
 */

#define ODX_AMP_SHM_MAGIC 0x4F58414DU /**< Host-endian magic tag ("OXAM") for local SoC shared SRAM. */
#define ODX_AMP_SHM_VERSION 1U        /**< AMP shared-memory layout version. */
#define ODX_AMP_CACHE_LINE 64U        /**< Cache-line alignment stride (B) isolating producer/consumer lines. */
#define ODX_AMP_RING_HDR_SIZE (3U * ODX_AMP_CACHE_LINE) /**< Three-cache-line header bytes (192 B) per ring half. */
#define ODX_AMP_RING_MIN_CAP 128U                       /**< Minimum byte capacity of one unidirectional ring buffer. */
#define ODX_AMP_SHM_MIN_BYTES                                                                                          \
    (2U * (ODX_AMP_RING_HDR_SIZE + ODX_AMP_RING_MIN_CAP)) /**< Minimum total shared SRAM region size (640 B). */

/** @brief Endpoint core role selecting TX vs. RX shared-SRAM ring halves. */
typedef uint8_t odx_amp_role_t;
#define ODX_AMP_ROLE_CORE0 ODX_CAST_(odx_amp_role_t, 0U) /**< Core-0 endpoint (writes ring 0->1, reads ring 1->0). */
#define ODX_AMP_ROLE_CORE1 ODX_CAST_(odx_amp_role_t, 1U) /**< Core-1 endpoint (writes ring 1->0, reads ring 0->1). */

/** @brief 192-byte ABI-invariant shared-memory ring header with cache-line-isolated
 * producer/consumer state. */
typedef struct {
    /* Cache line 0 (offset 0..63): immutable metadata written by odx_amp_shm_format(_ex) */
    uint32_t magic;         /**< Host-endian `ODX_AMP_SHM_MAGIC` signature. */
    uint32_t version;       /**< Layout format version (`ODX_AMP_SHM_VERSION`). */
    uint32_t capacity;      /**< Ring payload byte capacity (64-byte cache-line aligned, >= 128 B). */
    uint32_t reserved0[13]; /**< Reserved padding to 64 B cache line 0 boundary. */

    /* Cache line 1 (offset 64..127): producer-owned write state */
    volatile uint32_t write_idx;  /**< Producer monotonic byte write cursor. */
    volatile uint32_t tx_drops;   /**< Producer drop count when ring was full. */
    volatile uint32_t notify_seq; /**< Producer doorbell trigger sequence counter. */
    uint32_t reserved1[13];       /**< Reserved padding to 64 B cache line 1 boundary. */

    /* Cache line 2 (offset 128..191): consumer-owned read state */
    volatile uint32_t read_idx; /**< Consumer monotonic byte read cursor. */
    volatile uint32_t rx_seq;   /**< Consumer processed sequence counter. */
    uint32_t reserved2[14];     /**< Reserved padding to 64 B cache line 2 boundary. */
} odx_amp_shm_ring_hdr_t;

ODX_STATIC_ASSERT(sizeof(odx_amp_shm_ring_hdr_t) == 192U, "AMP SHM header must be 192 B");
ODX_STATIC_ASSERT(offsetof(odx_amp_shm_ring_hdr_t, magic) == 0U, "Line 0 offset mismatch");
ODX_STATIC_ASSERT(offsetof(odx_amp_shm_ring_hdr_t, write_idx) == 64U, "Line 1 offset mismatch");
ODX_STATIC_ASSERT(offsetof(odx_amp_shm_ring_hdr_t, read_idx) == 128U, "Line 2 offset mismatch");

/** @brief Optional cache maintenance, peer doorbell signaling, clock, and custom multi-profile
 * `odx_crc_fn_t` hooks (all 4 `odx_crc_profile_t` profiles) for AMP SHM. */
typedef struct {
    void (*cache_clean)(void *user_ctx, const void *addr,
                        uint32_t len); /**< Optional D-cache flush after producer write. */
    void (*cache_invalidate)(void *user_ctx, void *addr,
                             uint32_t len);  /**< Optional D-cache invalidate before consumer read. */
    void (*notify_peer)(void *user_ctx);     /**< Optional IPCC/doorbell interrupt trigger. */
    uint32_t (*get_tick_ms)(void *user_ctx); /**< Optional monotonic millisecond timer. */
    odx_crc_fn_t crc;                        /**< Optional custom CRC callback (`NULL` = software). */
    void *user_ctx;                          /**< Opaque caller context passed to hooks. */
} odx_amp_shm_ops_t;

/** @brief Attached endpoint handle binding one core's TX/RX shared-SRAM rings. */
typedef struct {
    odx_amp_shm_ring_hdr_t *tx_ring; /**< Mapped outbound shared-SRAM ring header. */
    odx_amp_shm_ring_hdr_t *rx_ring; /**< Mapped inbound shared-SRAM ring header. */
    uint8_t *tx_data;                /**< Outbound ring circular byte storage. */
    uint8_t *rx_data;                /**< Inbound ring circular byte storage. */
    odx_amp_shm_ops_t ops;           /**< Registered cache/doorbell/clock/CRC hooks. */
    uint32_t capacity;               /**< Usable byte capacity per unidirectional ring. */
    uint32_t last_now_ms;            /**< Last observed monotonic clock timestamp (ms). */
    odx_amp_role_t role;             /**< Core role (`ODX_AMP_ROLE_CORE0` or `CORE1`). */
} odx_amp_shm_ep_t;

/** @brief Initialize shared-SRAM dual ring layout at `shm_base` and flush header lines via `ops`.
 */
odx_status_t odx_amp_shm_format_ex(void *shm_base, uint32_t shm_bytes, const odx_amp_shm_ops_t *ops);
/** @brief Initialize shared-SRAM dual ring layout at `shm_base` with default coherent memory ops.
 */
odx_status_t odx_amp_shm_format(void *shm_base, uint32_t shm_bytes);
/** @brief Validate magic/version and attach endpoint `ep` as `role` to shared region `shm_base`. */
odx_status_t odx_amp_shm_attach(odx_amp_shm_ep_t *ep, void *shm_base, uint32_t shm_bytes, odx_amp_role_t role,
                                const odx_amp_shm_ops_t *ops);
/** @brief Detach and zero `ep` ring references. */
void odx_amp_shm_detach(odx_amp_shm_ep_t *ep);

/** @brief Return static pipe I/O contract using `odx_amp_shm_write` with built-in software CRC
 * across all 4 `odx_crc_profile_t` profiles. */
const odx_pipe_io_t *odx_amp_shm_pipe_io(void);
/** @brief Build a pipe I/O contract inheriting clock and custom multi-profile `odx_crc_fn_t` hooks
 * from `ep` across all 4 `odx_crc_profile_t` profiles. */
odx_pipe_io_t odx_amp_shm_make_pipe_io(const odx_amp_shm_ep_t *ep);
/** @brief Build a unified `odx_transport_t` vtable backed by `odx_amp_shm_ep_t`. */
odx_transport_t odx_amp_shm_transport(const odx_amp_shm_ep_t *ep);

/** @brief Non-blocking write of up to `len` bytes into `ep`'s TX ring (`0..len` or negative error).
 */
int32_t odx_amp_shm_write(odx_amp_shm_ep_t *ep, const uint8_t *data, uint16_t len);
/** @brief Non-blocking read of available bytes from `ep`'s RX ring into `out`. */
odx_status_t odx_amp_shm_read(odx_amp_shm_ep_t *ep, uint8_t *out, size_t cap, size_t *out_len);
/** @brief Drain RX ring into `link` and advance `odx_link_poll` at timestamp `now_ms`. */
odx_status_t odx_amp_shm_step(odx_amp_shm_ep_t *ep, odx_link_t *link, uint32_t now_ms);

#ifdef __cplusplus
}
#endif

#endif /* ODX_AMP_SHM_H */
