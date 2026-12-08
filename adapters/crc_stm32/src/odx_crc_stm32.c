/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_crc_stm32.h"

#include <string.h>

#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
static inline void odx_stm32_msvc_fence(void) {
    long fence = 0L;
    (void)_InterlockedOr(&fence, 0L);
}
static inline uint32_t odx_stm32_atomic_xchg(volatile uint32_t *ptr, uint32_t v) {
    return (uint32_t)_InterlockedExchange((volatile long *)ptr, (long)v);
}
static inline void odx_stm32_atomic_store(volatile uint32_t *ptr, uint32_t v) {
    _InterlockedExchange((volatile long *)ptr, (long)v);
}
static inline uint32_t odx_stm32_atomic_load(const volatile uint32_t *ptr) {
    uint32_t v = *ptr;
    odx_stm32_msvc_fence();
    return v;
}
static inline void odx_stm32_atomic_inc(uint32_t *ptr) { (void)_InterlockedIncrement((volatile long *)ptr); }
static inline void odx_stm32_store_def(odx_stm32_crc_ctx_t **slot, odx_stm32_crc_ctx_t *ctx) {
    odx_stm32_msvc_fence();
    *slot = ctx;
    odx_stm32_msvc_fence();
}
static inline odx_stm32_crc_ctx_t *odx_stm32_load_def(odx_stm32_crc_ctx_t *const *slot) {
    odx_stm32_crc_ctx_t *v = *slot;
    odx_stm32_msvc_fence();
    return v;
}
#elif (defined(__GNUC__) || defined(__clang__)) && defined(__GCC_HAVE_SYNC_COMPARE_AND_SWAP_4)
static inline uint32_t odx_stm32_atomic_xchg(volatile uint32_t *ptr, uint32_t v) {
    return __atomic_exchange_n(ptr, v, __ATOMIC_ACQUIRE);
}
static inline void odx_stm32_atomic_store(volatile uint32_t *ptr, uint32_t v) {
    __atomic_store_n(ptr, v, __ATOMIC_RELEASE);
}
static inline uint32_t odx_stm32_atomic_load(const volatile uint32_t *ptr) {
    return __atomic_load_n(ptr, __ATOMIC_ACQUIRE);
}
static inline void odx_stm32_atomic_inc(uint32_t *ptr) { (void)__atomic_fetch_add(ptr, 1U, __ATOMIC_RELAXED); }
static inline void odx_stm32_store_def(odx_stm32_crc_ctx_t **slot, odx_stm32_crc_ctx_t *ctx) {
    __atomic_store_n(slot, ctx, __ATOMIC_RELEASE);
}
static inline odx_stm32_crc_ctx_t *odx_stm32_load_def(odx_stm32_crc_ctx_t *const *slot) {
    return __atomic_load_n(slot, __ATOMIC_ACQUIRE);
}
#elif (defined(__GNUC__) || defined(__clang__)) &&                                                                     \
    (defined(__ARM_ARCH_6M__) || (defined(__ARM_ARCH) && (__ARM_ARCH == 6)))
static inline uint32_t odx_stm32_irq_save(void) {
    uint32_t pm = 0U;
    __asm__ volatile("mrs %0, primask\n\tcpsid i" : "=r"(pm) : : "memory");
    return pm;
}
static inline void odx_stm32_irq_restore(uint32_t pm) { __asm__ volatile("msr primask, %0" : : "r"(pm) : "memory"); }
static inline uint32_t odx_stm32_atomic_xchg(volatile uint32_t *ptr, uint32_t v) {
    uint32_t pm = odx_stm32_irq_save();
    uint32_t prev = *ptr;
    *ptr = v;
    odx_stm32_irq_restore(pm);
    return prev;
}
static inline void odx_stm32_atomic_store(volatile uint32_t *ptr, uint32_t v) {
    uint32_t pm = odx_stm32_irq_save();
    *ptr = v;
    odx_stm32_irq_restore(pm);
}
static inline uint32_t odx_stm32_atomic_load(const volatile uint32_t *ptr) { return *ptr; }
static inline void odx_stm32_atomic_inc(uint32_t *ptr) {
    uint32_t pm = odx_stm32_irq_save();
    (*ptr)++;
    odx_stm32_irq_restore(pm);
}
static inline void odx_stm32_store_def(odx_stm32_crc_ctx_t **slot, odx_stm32_crc_ctx_t *ctx) {
    uint32_t pm = odx_stm32_irq_save();
    *slot = ctx;
    odx_stm32_irq_restore(pm);
}
static inline odx_stm32_crc_ctx_t *odx_stm32_load_def(odx_stm32_crc_ctx_t *const *slot) { return *slot; }
#else
static inline uint32_t odx_stm32_atomic_xchg(volatile uint32_t *ptr, uint32_t v) {
    uint32_t prev = *ptr;
    *ptr = v;
    return prev;
}
static inline void odx_stm32_atomic_store(volatile uint32_t *ptr, uint32_t v) { *ptr = v; }
static inline uint32_t odx_stm32_atomic_load(const volatile uint32_t *ptr) { return *ptr; }
static inline void odx_stm32_atomic_inc(uint32_t *ptr) { (*ptr)++; }
static inline void odx_stm32_store_def(odx_stm32_crc_ctx_t **slot, odx_stm32_crc_ctx_t *ctx) { *slot = ctx; }
static inline odx_stm32_crc_ctx_t *odx_stm32_load_def(odx_stm32_crc_ctx_t *const *slot) { return *slot; }
#endif

static odx_stm32_crc_ctx_t *g_odx_stm32_default_ctx = NULL;

static uint32_t odx_stm32_bitrev32(uint32_t x) {
    x = ((x & 0x55555555U) << 1U) | ((x >> 1U) & 0x55555555U);
    x = ((x & 0x33333333U) << 2U) | ((x >> 2U) & 0x33333333U);
    x = ((x & 0x0F0F0F0FU) << 4U) | ((x >> 4U) & 0x0F0F0F0FU);
    x = ((x & 0x00FF00FFU) << 8U) | ((x >> 8U) & 0x00FF00FFU);
    return (x << 16U) | (x >> 16U);
}

static uint32_t odx_stm32_bitrev_w(uint32_t x, uint8_t width) {
    uint32_t r = odx_stm32_bitrev32(x);
    return (width >= 32U) ? r : (r >> (uint8_t)(32U - width));
}

static uint8_t odx_stm32_sim_width(uint32_t cr) {
    uint32_t ps = cr & ODX_STM32_CRC_CR_POLYSIZE_MASK;
    if (ps == ODX_STM32_CRC_CR_POLYSIZE_8) { return 8U; }
    if (ps == ODX_STM32_CRC_CR_POLYSIZE_16) { return 16U; }
    return 32U;
}

static uint32_t odx_stm32_mask_w(uint8_t width) {
    if (width >= 32U) { return 0xFFFFFFFFU; }
    return (1U << width) - 1U;
}

static void odx_stm32_sim_reset(odx_stm32_crc_sim_t *sim) {
    uint8_t width = odx_stm32_sim_width(sim->regs.CR);
    uint32_t mask = odx_stm32_mask_w(width);
    sim->shift_reg = sim->regs.INIT & mask;
    sim->regs.DR =
        ((sim->regs.CR & ODX_STM32_CRC_CR_REV_OUT) != 0U) ? odx_stm32_bitrev_w(sim->shift_reg, width) : sim->shift_reg;
    sim->regs.CR &= ~(uint32_t)ODX_STM32_CRC_CR_RESET;
}

static void odx_stm32_sim_write_dr(odx_stm32_crc_sim_t *sim, uint32_t word) {
    uint8_t width = odx_stm32_sim_width(sim->regs.CR);
    uint32_t mask = odx_stm32_mask_w(width);
    uint32_t msb_mask = 1U << (uint8_t)(width - 1U);
    uint32_t in = ((sim->regs.CR & ODX_STM32_CRC_CR_REV_IN_WORD) == ODX_STM32_CRC_CR_REV_IN_WORD)
                      ? odx_stm32_bitrev32(word)
                      : word;
    uint32_t r = sim->shift_reg & mask;
    uint32_t pol = sim->regs.POL & mask;
    for (uint32_t bit = 0U; bit < 32U; ++bit) {
        uint32_t in_msb = ((in & 0x80000000U) != 0U) ? 1U : 0U;
        uint32_t r_msb = ((r & msb_mask) != 0U) ? 1U : 0U;
        r = (r << 1U) & mask;
        in <<= 1U;
        if ((r_msb ^ in_msb) != 0U) { r ^= pol; }
    }
    sim->shift_reg = r;
    sim->regs.DR = ((sim->regs.CR & ODX_STM32_CRC_CR_REV_OUT) != 0U) ? odx_stm32_bitrev_w(r, width) : r;
}

static uint32_t odx_stm32_sw_update(odx_crc_profile_t profile, uint32_t crc, const void *data, size_t len) {
    switch (profile) {
    case ODX_CRC8_FAST:
        return (uint32_t)odx_crc8_fast_update((uint8_t)crc, data, len);
    case ODX_CRC16_K4:
        return (uint32_t)odx_crc16_k4_update((uint16_t)crc, data, len);
    case ODX_CRC32_K6:
        return odx_crc32_k6_update(crc, data, len);
    case ODX_CRC32C:
    default:
        return odx_crc32c_nibble_update(crc, data, len);
    }
}

static bool odx_stm32_profile_cfg(odx_crc_profile_t profile, uint8_t *out_width, uint32_t *out_poly,
                                  uint32_t *out_polysize_cr) {
    switch (profile) {
    case ODX_CRC8_FAST:
        *out_width = 8U;
        *out_poly = ODX_STM32_CRC8_FAST_POLY;
        *out_polysize_cr = ODX_STM32_CRC_CR_POLYSIZE_8;
        return true;
    case ODX_CRC16_K4:
        *out_width = 16U;
        *out_poly = ODX_STM32_CRC16_K4_POLY;
        *out_polysize_cr = ODX_STM32_CRC_CR_POLYSIZE_16;
        return true;
    case ODX_CRC32C:
        *out_width = 32U;
        *out_poly = ODX_STM32_CRC32C_POLY;
        *out_polysize_cr = ODX_STM32_CRC_CR_POLYSIZE_32;
        return true;
    case ODX_CRC32_K6:
        *out_width = 32U;
        *out_poly = ODX_STM32_CRC32_K6_POLY;
        *out_polysize_cr = ODX_STM32_CRC_CR_POLYSIZE_32;
        return true;
    default:
        return false;
    }
}

void odx_stm32_crc_init(odx_stm32_crc_ctx_t *ctx, odx_stm32_crc_regs_t *real_mmio) {
    if (ctx == NULL) { return; }
    memset(ctx, 0, sizeof(*ctx));
    ctx->regs = real_mmio;
}

void odx_crc32c_stm32_bind_default(odx_stm32_crc_ctx_t *ctx) { odx_stm32_store_def(&g_odx_stm32_default_ctx, ctx); }

odx_stm32_crc_ctx_t *odx_crc32c_stm32_get_default(void) { return odx_stm32_load_def(&g_odx_stm32_default_ctx); }

uint32_t odx_stm32_crc_hw_calls(const odx_stm32_crc_ctx_t *ctx) {
    return (ctx != NULL) ? odx_stm32_atomic_load(&ctx->hw_calls) : 0U;
}

uint32_t odx_stm32_crc_sw_fallbacks(const odx_stm32_crc_ctx_t *ctx) {
    return (ctx != NULL) ? odx_stm32_atomic_load(&ctx->sw_fallbacks) : 0U;
}

static bool odx_stm32_hw_try_acquire(odx_stm32_crc_ctx_t *ctx) {
    if (odx_stm32_atomic_xchg(&ctx->busy, 1U) != 0U) {
        odx_stm32_atomic_inc(&ctx->sw_fallbacks);
        return false;
    }
    if ((ctx->try_lock != NULL) && !ctx->try_lock(ctx->user_ctx)) {
        odx_stm32_atomic_store(&ctx->busy, 0U);
        odx_stm32_atomic_inc(&ctx->sw_fallbacks);
        return false;
    }
    return true;
}

static void odx_stm32_hw_feed_words(odx_stm32_crc_ctx_t *ctx, const uint8_t *p, size_t words) {
    for (size_t i = 0U; i < words; ++i) {
        uint32_t word = 0U;
        memcpy(&word, p + (i * 4U), sizeof(word));
        if (ctx->regs != NULL) {
            ctx->regs->DR = word;
        } else {
            odx_stm32_sim_write_dr(&ctx->sim, word);
        }
        if (ctx->sim_hook != NULL) { ctx->sim_hook(ctx->user_ctx, (uint32_t)i); }
    }
}

static uint32_t odx_stm32_hw_run_words(odx_stm32_crc_ctx_t *ctx, uint32_t poly, uint32_t crc, uint8_t width,
                                       uint32_t polysize_cr, const uint8_t *p, size_t words) {
    odx_stm32_crc_regs_t *regs = (ctx->regs != NULL) ? ctx->regs : &ctx->sim.regs;
    regs->POL = poly;
    regs->INIT = odx_stm32_bitrev_w(crc, width);
    regs->CR = polysize_cr | ODX_STM32_CRC_CR_REV_IN_WORD | ODX_STM32_CRC_CR_REV_OUT | ODX_STM32_CRC_CR_RESET;
    if (ctx->regs == NULL) { odx_stm32_sim_reset(&ctx->sim); }
    odx_stm32_hw_feed_words(ctx, p, words);
    uint32_t state = regs->DR & odx_stm32_mask_w(width);
    odx_stm32_atomic_inc(&ctx->hw_calls);
    if (ctx->unlock != NULL) { ctx->unlock(ctx->user_ctx); }
    odx_stm32_atomic_store(&ctx->busy, 0U);
    return state;
}

uint32_t odx_stm32_crc_update(odx_stm32_crc_ctx_t *ctx, odx_crc_profile_t profile, uint32_t crc, const void *data,
                              size_t len) {
    if ((data == NULL) || (len == 0U)) { return crc; }
    uint8_t width = 32U;
    uint32_t poly = 0U;
    uint32_t polysize_cr = 0U;
    if (!odx_stm32_profile_cfg(profile, &width, &poly, &polysize_cr)) { return 0U; }
    if ((ctx == NULL) || (len < 4U) || !odx_stm32_hw_try_acquire(ctx)) {
        return odx_stm32_sw_update(profile, crc, data, len);
    }

    const uint8_t *p = (const uint8_t *)data;
    size_t words = len / 4U;
    uint32_t state = odx_stm32_hw_run_words(ctx, poly, crc, width, polysize_cr, p, words);
    size_t tail = len & 3U;
    if (tail > 0U) { state = odx_stm32_sw_update(profile, state, p + (words * 4U), tail); }
    return state;
}

uint32_t odx_stm32_crc(odx_crc_profile_t profile, const void *data, size_t len) {
    odx_stm32_crc_ctx_t *ctx = odx_crc32c_stm32_get_default();
    if (ctx == NULL) { return odx_crc_compute(profile, data, len); }
    uint32_t crc;
    switch (profile) {
    case ODX_CRC8_FAST:
        crc = odx_stm32_crc_update(ctx, profile, (uint32_t)odx_crc8_fast_init(), data, len);
        return (uint32_t)odx_crc8_fast_finalize((uint8_t)crc);
    case ODX_CRC16_K4:
        crc = odx_stm32_crc_update(ctx, profile, (uint32_t)odx_crc16_k4_init(), data, len);
        return (uint32_t)odx_crc16_k4_finalize((uint16_t)crc);
    case ODX_CRC32_K6:
        crc = odx_stm32_crc_update(ctx, profile, odx_crc32_k6_init(), data, len);
        return odx_crc32_k6_finalize(crc);
    case ODX_CRC32C:
        crc = odx_stm32_crc_update(ctx, profile, odx_crc32c_init(), data, len);
        return odx_crc32c_finalize(crc);
    default:
        return 0U;
    }
}

uint32_t odx_crc32c_stm32_update(odx_stm32_crc_ctx_t *ctx, uint32_t crc, const void *data, size_t len) {
    return odx_stm32_crc_update(ctx, ODX_CRC32C, crc, data, len);
}

uint32_t odx_crc32c_stm32(const void *data, size_t len) { return odx_stm32_crc(ODX_CRC32C, data, len); }
