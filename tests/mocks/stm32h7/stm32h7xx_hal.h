/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ODX_MOCK_STM32H7XX_HAL_H
#define ODX_MOCK_STM32H7XX_HAL_H

#include <stdint.h>

#define MPU_REGION_ENABLE 1U
#define MPU_REGION_NUMBER0 0U
#define MPU_REGION_NUMBER1 1U
#define MPU_REGION_SIZE_32KB 14U
#define MPU_REGION_SIZE_1KB 9U
#define MPU_REGION_FULL_ACCESS 3U
#define MPU_ACCESS_BUFFERABLE 1U
#define MPU_ACCESS_CACHEABLE 1U
#define MPU_ACCESS_NOT_CACHEABLE 0U
#define MPU_ACCESS_SHAREABLE 1U
#define MPU_ACCESS_NOT_SHAREABLE 0U
#define MPU_TEX_LEVEL0 0U
#define MPU_TEX_LEVEL1 1U
#define MPU_INSTRUCTION_ACCESS_DISABLE 1U
#define MPU_PRIVILEGED_DEFAULT 4U

typedef struct {
    uint8_t Enable;
    uint8_t Number;
    uint32_t BaseAddress;
    uint8_t Size;
    uint8_t AccessPermission;
    uint8_t IsBufferable;
    uint8_t IsCacheable;
    uint8_t IsShareable;
    uint8_t TypeExtField;
    uint8_t SubRegionDisable;
    uint8_t DisableExec;
} MPU_Region_InitTypeDef;

void HAL_MPU_Disable(void);
void HAL_MPU_ConfigRegion(const MPU_Region_InitTypeDef *mpu_init);
void HAL_MPU_Enable(uint32_t mpu_control);
void __DSB(void);
void __ISB(void);
void SCB_CleanDCache_by_Addr(uint32_t *addr, int32_t dsize);
void SCB_InvalidateDCache_by_Addr(uint32_t *addr, int32_t dsize);

#endif /* ODX_MOCK_STM32H7XX_HAL_H */
