/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_stm32f7.h"

static uint32_t odx_stm32f7_cache_irq_save(void) {
#if defined(__ARM_ARCH) && defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M')
    uint32_t primask = 0U;
    __asm__ volatile("mrs %0, primask" : "=r"(primask)::"memory");
    __asm__ volatile("cpsid i" ::: "memory");
    return primask;
#else
    return 0U;
#endif
}

static void odx_stm32f7_cache_irq_restore(uint32_t primask) {
#if defined(__ARM_ARCH) && defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M')
    __asm__ volatile("msr primask, %0" ::"r"(primask) : "memory");
#else
    (void)primask;
#endif
}

bool odx_stm32f7_is_dtcm(const void *addr, size_t len) {
    if ((addr == NULL) || (len == 0U)) { return false; }
    uintptr_t start = (uintptr_t)addr;
    uintptr_t dtcm_start = (uintptr_t)ODX_STM32F7_DTCM_BASE;
    uintptr_t dtcm_end = (uintptr_t)ODX_STM32F7_DTCM_END;
    if ((start < dtcm_start) || (start >= dtcm_end)) { return false; }
    return (size_t)(dtcm_end - start) >= len;
}

odx_status_t odx_stm32f7_dcache_clean_safe(const void *addr, size_t len, odx_stm32f7_cache_stats_t *stats) {
    if (len == 0U) { return ODX_OK; }
    if ((addr == NULL) || (len > (size_t)(INT32_MAX - 64))) { return ODX_ERR_INVALID_ARG; }
    if (odx_stm32f7_is_dtcm(addr, len)) {
        if (stats != NULL) { stats->dtcm_bypasses++; }
        return ODX_OK;
    }
    if ((SCB->CCR & SCB_CCR_DC_Msk) == 0U) { return ODX_OK; }

    uintptr_t start = (uintptr_t)addr;
    uintptr_t line = (uintptr_t)(ODX_STM32F7_DCACHE_LINE_SIZE - 1U);
    uintptr_t aligned_base = start & ~line;
    size_t lead = (size_t)(start - aligned_base);
    if ((len > (SIZE_MAX - (size_t)line)) || (lead > (SIZE_MAX - (size_t)line - len))) { return ODX_ERR_INVALID_ARG; }
    size_t aligned_len = (lead + len + (size_t)line) & ~(size_t)line;
    SCB_CleanDCache_by_Addr((uint32_t *)aligned_base, (int32_t)aligned_len);
    if (stats != NULL) { stats->dcache_cleans++; }
    return ODX_OK;
}

odx_status_t odx_stm32f7_dcache_invalidate_safe(void *addr, size_t len, odx_stm32f7_cache_stats_t *stats) {
    if (len == 0U) { return ODX_OK; }
    if ((addr == NULL) || (len > (size_t)(INT32_MAX - 64))) { return ODX_ERR_INVALID_ARG; }
    if (odx_stm32f7_is_dtcm(addr, len)) {
        if (stats != NULL) { stats->dtcm_bypasses++; }
        return ODX_OK;
    }
    if ((SCB->CCR & SCB_CCR_DC_Msk) == 0U) { return ODX_OK; }

    uintptr_t mask = (uintptr_t)(ODX_STM32F7_DCACHE_LINE_SIZE - 1U);
    if ((((uintptr_t)addr & mask) != 0U) || ((len & (size_t)mask) != 0U)) { return ODX_ERR_INVALID_ARG; }
    SCB_InvalidateDCache_by_Addr((uint32_t *)addr, (int32_t)len);
    if (stats != NULL) { stats->dcache_invalidates++; }
    return ODX_OK;
}

odx_status_t odx_stm32f7_mpu_config_noncacheable(uint32_t base_addr, uint8_t region_number, uint8_t region_size,
                                                 odx_stm32f7_cache_stats_t *stats) {
    if ((region_number >= 16U) || (region_size < 0x04U) || (region_size > 0x1FU)) { return ODX_ERR_INVALID_ARG; }
    if ((region_size == 0x1FU) ? (base_addr != 0U)
                               : ((base_addr & ((UINT32_C(1) << (region_size + 1U)) - UINT32_C(1))) != 0U)) {
        return ODX_ERR_INVALID_ARG;
    }
    MPU_Region_InitTypeDef reg;
    reg.Enable = MPU_REGION_ENABLE;
    reg.Number = region_number;
    reg.BaseAddress = base_addr;
    reg.Size = region_size;
    reg.AccessPermission = MPU_REGION_FULL_ACCESS;
    reg.IsBufferable = MPU_ACCESS_NOT_BUFFERABLE;
    reg.IsCacheable = MPU_ACCESS_NOT_CACHEABLE;
    reg.IsShareable = MPU_ACCESS_SHAREABLE;
    reg.TypeExtField = MPU_TEX_LEVEL1;
    reg.SubRegionDisable = 0x00U;
    reg.DisableExec = MPU_INSTRUCTION_ACCESS_DISABLE;

    uint32_t primask = odx_stm32f7_cache_irq_save();
    HAL_MPU_Disable();
    HAL_MPU_ConfigRegion(&reg);
    HAL_MPU_Enable(MPU_PRIVILEGED_DEFAULT);
    __DSB();
    __ISB();
    odx_stm32f7_cache_irq_restore(primask);
    if (stats != NULL) { stats->mpu_configs++; }
    return ODX_OK;
}

void odx_stm32f7_crc_init_default(odx_stm32_crc_ctx_t *crc_ctx, odx_stm32_crc_regs_t *crc_regs) {
    if (crc_ctx == NULL) { return; }
    odx_stm32_crc_init(crc_ctx, crc_regs);
    odx_crc32c_stm32_bind_default(crc_ctx);
}
