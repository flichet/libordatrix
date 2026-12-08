/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STM32F7XX_HAL_H
#define STM32F7XX_HAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { HAL_OK = 0x00U, HAL_ERROR = 0x01U, HAL_BUSY = 0x02U, HAL_TIMEOUT = 0x03U } HAL_StatusTypeDef;

typedef enum { GPIO_PIN_RESET = 0U, GPIO_PIN_SET = 1U } GPIO_PinState;

#define GPIO_PIN_0 0x0001U
#define GPIO_PIN_1 0x0002U
#define GPIO_PIN_2 0x0004U
#define GPIO_PIN_4 0x0010U
#define GPIO_PIN_8 0x0100U

#define DMA_NORMAL 0x00000000U
#define DMA_CIRCULAR 0x00000100U

#define UART_ADVFEATURE_NO_INIT 0x00000000U
#define UART_ADVFEATURE_DEM_ENABLE 0x00000100U
#define UART_ADVFEATURE_DE_POLARITY_HIGH 0x00000000U
#define UART_ADVFEATURE_DE_POLARITY_LOW 0x00008000U

#define HAL_UART_STATE_RESET 0x00000000U
#define HAL_UART_STATE_READY 0x00000020U
#define HAL_UART_STATE_BUSY_TX 0x00000021U
#define HAL_UART_STATE_BUSY_RX 0x00000022U

#define SCB_CCR_DC_Pos 16U
#define SCB_CCR_DC_Msk (1U << SCB_CCR_DC_Pos)
#define SRAM1_BASE 0x20020000U
#define DTCMRAM_BASE 0x20000000U
#define CRC_BASE 0x40023000U

#define MPU_REGION_ENABLE 1U
#define MPU_REGION_NUMBER0 0U
#define MPU_REGION_NUMBER1 1U
#define MPU_REGION_NUMBER2 2U
#define MPU_REGION_SIZE_1KB 9U
#define MPU_REGION_SIZE_32KB 14U
#define MPU_REGION_FULL_ACCESS 3U
#define MPU_ACCESS_BUFFERABLE 1U
#define MPU_ACCESS_NOT_BUFFERABLE 0U
#define MPU_ACCESS_CACHEABLE 1U
#define MPU_ACCESS_NOT_CACHEABLE 0U
#define MPU_ACCESS_SHAREABLE 1U
#define MPU_ACCESS_NOT_SHAREABLE 0U
#define MPU_TEX_LEVEL0 0U
#define MPU_TEX_LEVEL1 1U
#define MPU_INSTRUCTION_ACCESS_DISABLE 1U
#define MPU_PRIVILEGED_DEFAULT 4U

typedef struct {
    volatile uint32_t CCR;
} SCB_Type;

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

typedef struct {
    uint32_t ODR;
} GPIO_TypeDef;

typedef struct {
    uint32_t Mode;
} DMA_InitTypeDef;

typedef struct {
    void *Instance;
    DMA_InitTypeDef Init;
    uint32_t mock_ndtr;
} DMA_HandleTypeDef;

typedef struct {
    void *Instance;
    DMA_HandleTypeDef *hdmatx;
    DMA_HandleTypeDef *hdmarx;
    const uint8_t *pTxBuffPtr;
    uint16_t TxXferSize;
    uint8_t *pRxBuffPtr;
    uint16_t RxXferSize;
    uint32_t gState;
    uint32_t RxState;
    uint32_t mock_hw_dem_calls;
    uint32_t mock_hw_dem_polarity;
    uint32_t mock_hw_dem_assert_time;
    uint32_t mock_hw_dem_deassert_time;
    bool mock_rx_dma_armed;
    bool mock_rx_it_armed;
    bool mock_tx_dma_active;
    bool mock_tx_it_active;
} UART_HandleTypeDef;

SCB_Type *odx_stm32f7_mock_scb(void);
#define SCB (odx_stm32f7_mock_scb())
#define __HAL_DMA_GET_COUNTER(hdma) ((hdma)->mock_ndtr)

void HAL_MPU_Disable(void);
void HAL_MPU_ConfigRegion(const MPU_Region_InitTypeDef *mpu_init);
void HAL_MPU_Enable(uint32_t mpu_control);
void __DSB(void);
void __ISB(void);
void SCB_CleanDCache_by_Addr(uint32_t *addr, int32_t dsize);
void SCB_InvalidateDCache_by_Addr(uint32_t *addr, int32_t dsize);

void HAL_GPIO_WritePin(GPIO_TypeDef *GPIOx, uint16_t GPIO_Pin, GPIO_PinState PinState);
uint32_t HAL_GetTick(void);

HAL_StatusTypeDef HAL_UART_Transmit_DMA(UART_HandleTypeDef *huart, const uint8_t *pData, uint16_t Size);
HAL_StatusTypeDef HAL_UART_Transmit_IT(UART_HandleTypeDef *huart, const uint8_t *pData, uint16_t Size);
HAL_StatusTypeDef HAL_UARTEx_ReceiveToIdle_DMA(UART_HandleTypeDef *huart, uint8_t *pData, uint16_t Size);
HAL_StatusTypeDef HAL_UARTEx_ReceiveToIdle_IT(UART_HandleTypeDef *huart, uint8_t *pData, uint16_t Size);
HAL_StatusTypeDef HAL_UART_AbortReceive(UART_HandleTypeDef *huart);
HAL_StatusTypeDef HAL_UART_AbortTransmit(UART_HandleTypeDef *huart);
HAL_StatusTypeDef HAL_RS485Ex_Init(UART_HandleTypeDef *huart, uint32_t Polarity, uint32_t AssertionTime,
                                   uint32_t DeassertionTime);

/* Host test simulation inspection helpers (not part of vendor HAL). */
typedef struct {
    uint32_t tick_ms;
    uint32_t tx_dma_calls;
    uint32_t tx_it_calls;
    uint32_t rx_dma_arm_calls;
    uint32_t rx_it_arm_calls;
    uint32_t abort_rx_calls;
    uint32_t abort_tx_calls;
    uint32_t clean_calls;
    void *last_clean_addr;
    int32_t last_clean_size;
    uint32_t invalidate_calls;
    void *last_inv_addr;
    int32_t last_inv_size;
    uint32_t mpu_disable_calls;
    uint32_t mpu_config_calls;
    uint32_t mpu_enable_calls;
    MPU_Region_InitTypeDef last_mpu_region;
    uint32_t gpio_write_calls;
    GPIO_PinState last_gpio_state;
} odx_stm32f7_mock_state_t;

void odx_stm32f7_mock_reset(bool dcache_enabled);
void odx_stm32f7_mock_set_tick(uint32_t now_ms);
const odx_stm32f7_mock_state_t *odx_stm32f7_mock_state(void);

#ifdef __cplusplus
}
#endif

#endif /* STM32F7XX_HAL_H */
