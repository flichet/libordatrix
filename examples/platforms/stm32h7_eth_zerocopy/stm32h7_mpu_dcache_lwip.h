/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ODX_EXAMPLE_STM32H7_MPU_DCACHE_LWIP_H
#define ODX_EXAMPLE_STM32H7_MPU_DCACHE_LWIP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#endif

#ifndef __cplusplus
#include <stdalign.h>
#endif

#ifdef ODX_TARGET_STM32H7
#include "lwip/pbuf.h"
#include "stm32h7xx_hal.h"
#define ODX_STM32H7_SECTION(sec_name) __attribute__((section(sec_name), aligned(32)))
#else
#define ODX_STM32H7_SECTION(sec_name) alignas(32)
#endif

#define ODX_STM32H7_DCACHE_LINE 32U
#define ODX_STM32H7_RING_COUNT 4U
#define ODX_STM32H7_POOL_SLOT_SZ 1536U /* 48 * 32B: strictly 32-byte aligned & padded */

typedef struct {
    volatile uint32_t own;
    uint32_t addr_offset;
    uint16_t len;
    uint8_t is_dgram;
    uint8_t reserved;
} odx_stm32h7_dma_desc_t;

typedef struct {
    bool mpu_configured;
    uint32_t cache_cleans;
    uint32_t cache_invalidates;
    uint32_t pbuf_allocs;
    uint32_t pbuf_recycled;
} odx_stm32h7_hw_stats_t;

struct odx_stm32h7_eth_ring;

typedef struct odx_stm32h7_rx_pbuf {
#ifdef ODX_TARGET_STM32H7
    struct pbuf_custom p;
#endif
    void (*free_fn)(struct odx_stm32h7_rx_pbuf *rp);
    struct odx_stm32h7_eth_ring *owner;
    uint8_t *payload;
    uint16_t len;
    uint32_t slot;
} odx_stm32h7_rx_pbuf_t;

typedef struct odx_stm32h7_eth_ring {
    odx_stm32h7_dma_desc_t *tx_desc;
    odx_stm32h7_dma_desc_t *rx_desc;
    uint8_t (*tx_pool)[ODX_STM32H7_POOL_SLOT_SZ];
    uint8_t (*rx_pool)[ODX_STM32H7_POOL_SLOT_SZ];
    odx_stm32h7_rx_pbuf_t rx_pbufs[ODX_STM32H7_RING_COUNT];
    bool rx_pbuf_in_use[ODX_STM32H7_RING_COUNT];
    uint32_t tx_head;
    uint32_t rx_tail;
    uint32_t dma_rx_head;
    odx_stm32h7_hw_stats_t stats;
} odx_stm32h7_eth_ring_t;

static inline void odx_stm32h7_dsb(void) {
#ifdef ODX_TARGET_STM32H7
    __DSB();
#elif defined(_MSC_VER) && !defined(__clang__)
    long fence = 0L;
    (void)_InterlockedOr(&fence, 0L);
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

static inline void odx_stm32h7_isb(void) {
#ifdef ODX_TARGET_STM32H7
    __ISB();
#else
    odx_stm32h7_dsb();
#endif
}

static inline void odx_stm32h7_dcache_clean_aligned32(odx_stm32h7_hw_stats_t *st, const void *addr, size_t len) {
    if ((addr == NULL) || (len == 0U)) { return; }
    uintptr_t mask = (uintptr_t)(ODX_STM32H7_DCACHE_LINE - 1U);
    uintptr_t start = (uintptr_t)addr & ~mask;
    uintptr_t end = ((uintptr_t)addr + (uintptr_t)len + mask) & ~mask;
#ifdef ODX_TARGET_STM32H7
    SCB_CleanDCache_by_Addr((uint32_t *)start, (int32_t)(end - start));
#else
    (void)start;
    (void)end;
#endif
    if (st != NULL) { st->cache_cleans++; }
}

static inline void odx_stm32h7_dcache_invalidate_aligned32(odx_stm32h7_hw_stats_t *st, void *addr, size_t len) {
    if ((addr == NULL) || (len == 0U)) { return; }
    uintptr_t mask = (uintptr_t)(ODX_STM32H7_DCACHE_LINE - 1U);
    uintptr_t start = (uintptr_t)addr & ~mask;
    uintptr_t end = ((uintptr_t)addr + (uintptr_t)len + mask) & ~mask;
#ifdef ODX_TARGET_STM32H7
    SCB_InvalidateDCache_by_Addr((uint32_t *)start, (int32_t)(end - start));
#else
    (void)start;
    (void)end;
#endif
    if (st != NULL) { st->cache_invalidates++; }
}

static inline void odx_stm32h7_mpu_config(odx_stm32h7_hw_stats_t *st) {
#ifdef ODX_TARGET_STM32H7
    MPU_Region_InitTypeDef mpu = {0};
    HAL_MPU_Disable();

    /* ST AN4838 Region 0 (base): 0x30040000 .. 0x30047FFF (32 KB) Normal WB/WA pools */
    mpu.Enable = MPU_REGION_ENABLE;
    mpu.Number = MPU_REGION_NUMBER0;
    mpu.BaseAddress = 0x30040000U;
    mpu.Size = MPU_REGION_SIZE_32KB;
    mpu.AccessPermission = MPU_REGION_FULL_ACCESS;
    mpu.IsBufferable = MPU_ACCESS_BUFFERABLE;
    mpu.IsCacheable = MPU_ACCESS_CACHEABLE;
    mpu.IsShareable = MPU_ACCESS_NOT_SHAREABLE;
    mpu.TypeExtField = MPU_TEX_LEVEL1;
    mpu.SubRegionDisable = 0x00U;
    mpu.DisableExec = MPU_INSTRUCTION_ACCESS_DISABLE;
    HAL_MPU_ConfigRegion(&mpu);

    /* Region 1 (higher-priority override): 0x30040000 .. 0x300403FF (1 KB) Shareable Device DMA */
    mpu.Number = MPU_REGION_NUMBER1;
    mpu.BaseAddress = 0x30040000U;
    mpu.Size = MPU_REGION_SIZE_1KB;
    mpu.IsBufferable = MPU_ACCESS_BUFFERABLE;
    mpu.IsCacheable = MPU_ACCESS_NOT_CACHEABLE;
    mpu.IsShareable = MPU_ACCESS_SHAREABLE;
    mpu.TypeExtField = MPU_TEX_LEVEL0;
    mpu.SubRegionDisable = 0x00U;
    HAL_MPU_ConfigRegion(&mpu);

    odx_stm32h7_dsb();
    HAL_MPU_Enable(MPU_PRIVILEGED_DEFAULT);
    odx_stm32h7_dsb();
    odx_stm32h7_isb();
#endif
    if (st != NULL) { st->mpu_configured = true; }
}

#ifdef ODX_TARGET_STM32H7
static inline void odx_stm32h7_lwip_custom_free(struct pbuf *p);
#endif

static inline void odx_stm32h7_pbuf_release_cb(odx_stm32h7_rx_pbuf_t *rp) {
    if ((rp == NULL) || (rp->owner == NULL) || (rp->slot >= ODX_STM32H7_RING_COUNT)) { return; }
    odx_stm32h7_eth_ring_t *r = rp->owner;
    if (r->rx_pbuf_in_use[rp->slot]) {
        odx_stm32h7_dcache_invalidate_aligned32(&r->stats, r->rx_pool[rp->slot], ODX_STM32H7_POOL_SLOT_SZ);
        r->rx_pbuf_in_use[rp->slot] = false;
        r->rx_desc[rp->slot].len = 0U;
        odx_stm32h7_dsb();
        r->rx_desc[rp->slot].own = 1U;
        r->stats.pbuf_recycled++;
    }
}

#ifdef ODX_TARGET_STM32H7
static inline void odx_stm32h7_lwip_custom_free(struct pbuf *p) {
    odx_stm32h7_pbuf_release_cb((odx_stm32h7_rx_pbuf_t *)(void *)p);
}
#endif

static inline void odx_stm32h7_eth_ring_init(odx_stm32h7_eth_ring_t *r, odx_stm32h7_dma_desc_t *tx_desc,
                                             odx_stm32h7_dma_desc_t *rx_desc,
                                             uint8_t (*tx_pool)[ODX_STM32H7_POOL_SLOT_SZ],
                                             uint8_t (*rx_pool)[ODX_STM32H7_POOL_SLOT_SZ]) {
    memset(r, 0, sizeof(*r));
    r->tx_desc = tx_desc;
    r->rx_desc = rx_desc;
    r->tx_pool = tx_pool;
    r->rx_pool = rx_pool;
    memset(tx_desc, 0, sizeof(*tx_desc) * ODX_STM32H7_RING_COUNT);
    memset(rx_desc, 0, sizeof(*rx_desc) * ODX_STM32H7_RING_COUNT);
    memset(tx_pool, 0, ODX_STM32H7_RING_COUNT * ODX_STM32H7_POOL_SLOT_SZ);
    memset(rx_pool, 0, ODX_STM32H7_RING_COUNT * ODX_STM32H7_POOL_SLOT_SZ);

    odx_stm32h7_mpu_config(&r->stats);
    for (uint32_t i = 0U; i < ODX_STM32H7_RING_COUNT; ++i) {
        odx_stm32h7_dcache_invalidate_aligned32(&r->stats, r->rx_pool[i], ODX_STM32H7_POOL_SLOT_SZ);
        r->rx_desc[i].addr_offset = i * ODX_STM32H7_POOL_SLOT_SZ;
        r->tx_desc[i].addr_offset = i * ODX_STM32H7_POOL_SLOT_SZ;
        r->rx_pbufs[i].owner = r;
        r->rx_pbufs[i].slot = i;
        r->rx_pbufs[i].free_fn = odx_stm32h7_pbuf_release_cb;
        odx_stm32h7_dsb();
        r->rx_desc[i].own = 1U;
    }
}

static inline odx_stm32h7_rx_pbuf_t *odx_stm32h7_pbuf_alloc_rx(odx_stm32h7_eth_ring_t *r, uint32_t slot, uint16_t len) {
    if ((r == NULL) || (slot >= ODX_STM32H7_RING_COUNT) || r->rx_pbuf_in_use[slot]) { return NULL; }
    odx_stm32h7_rx_pbuf_t *rp = &r->rx_pbufs[slot];
    r->rx_pbuf_in_use[slot] = true;
    r->stats.pbuf_allocs++;
    rp->owner = r;
    rp->slot = slot;
    rp->payload = r->rx_pool[slot];
    rp->len = len;
    rp->free_fn = odx_stm32h7_pbuf_release_cb;
#ifdef ODX_TARGET_STM32H7
    rp->p.custom_free_function = odx_stm32h7_lwip_custom_free;
    if (pbuf_alloced_custom(PBUF_RAW, len, PBUF_REF, &rp->p, r->rx_pool[slot], ODX_STM32H7_POOL_SLOT_SZ) == NULL) {
        r->rx_pbuf_in_use[slot] = false;
        return NULL;
    }
#endif
    return rp;
}

static inline void odx_stm32h7_pbuf_free_rx(odx_stm32h7_rx_pbuf_t *rp) {
    if ((rp != NULL) && (rp->free_fn != NULL)) {
#ifdef ODX_TARGET_STM32H7
        (void)pbuf_free(&rp->p.pbuf);
#else
        rp->free_fn(rp);
#endif
    }
}

static inline bool odx_stm32h7_eth_dma_deliver(odx_stm32h7_eth_ring_t *tx_ring, odx_stm32h7_eth_ring_t *rx_ring,
                                               bool is_dgram, const uint8_t *data, uint16_t len) {
    if ((tx_ring == NULL) || (rx_ring == NULL) || (data == NULL) || (len == 0U) || (len > ODX_STM32H7_POOL_SLOT_SZ)) {
        return false;
    }
    uint32_t ti = tx_ring->tx_head;
    uint32_t ri = rx_ring->dma_rx_head;
    if ((tx_ring->tx_desc[ti].own != 0U) || (rx_ring->rx_desc[ri].own == 0U)) { return false; }

    memcpy(tx_ring->tx_pool[ti], data, len);
    odx_stm32h7_dcache_clean_aligned32(&tx_ring->stats, tx_ring->tx_pool[ti], len);
    tx_ring->tx_desc[ti].len = len;
    tx_ring->tx_desc[ti].is_dgram = is_dgram ? 1U : 0U;
    odx_stm32h7_dsb();
    tx_ring->tx_desc[ti].own = 1U;
    tx_ring->tx_head = (ti + 1U) % ODX_STM32H7_RING_COUNT;

    /* Simulated MAC DMA copy into peer's RX descriptor & pool slot */
    memcpy(rx_ring->rx_pool[ri], tx_ring->tx_pool[ti], len);
    rx_ring->rx_desc[ri].len = len;
    rx_ring->rx_desc[ri].is_dgram = is_dgram ? 1U : 0U;
    odx_stm32h7_dsb();
    rx_ring->rx_desc[ri].own = 0U;
    rx_ring->dma_rx_head = (ri + 1U) % ODX_STM32H7_RING_COUNT;

    tx_ring->tx_desc[ti].own = 0U;
    return true;
}

#endif /* ODX_EXAMPLE_STM32H7_MPU_DCACHE_LWIP_H */
