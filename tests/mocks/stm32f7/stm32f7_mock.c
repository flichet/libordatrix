/* SPDX-License-Identifier: Apache-2.0 */
#include "stm32f7xx_hal.h"

#include <string.h>

static SCB_Type g_f7_scb = {SCB_CCR_DC_Msk};
static odx_stm32f7_mock_state_t g_f7_st;

SCB_Type *odx_stm32f7_mock_scb(void) { return &g_f7_scb; }

void odx_stm32f7_mock_reset(bool dcache_enabled) {
    memset(&g_f7_st, 0, sizeof(g_f7_st));
    g_f7_scb.CCR = dcache_enabled ? SCB_CCR_DC_Msk : 0U;
}

void odx_stm32f7_mock_set_tick(uint32_t now_ms) { g_f7_st.tick_ms = now_ms; }

const odx_stm32f7_mock_state_t *odx_stm32f7_mock_state(void) { return &g_f7_st; }

void HAL_MPU_Disable(void) { g_f7_st.mpu_disable_calls++; }

void HAL_MPU_ConfigRegion(const MPU_Region_InitTypeDef *mpu_init) {
    g_f7_st.mpu_config_calls++;
    if (mpu_init != NULL) { g_f7_st.last_mpu_region = *mpu_init; }
}

void HAL_MPU_Enable(uint32_t mpu_control) {
    (void)mpu_control;
    g_f7_st.mpu_enable_calls++;
}

void __DSB(void) {}
void __ISB(void) {}

void SCB_CleanDCache_by_Addr(uint32_t *addr, int32_t dsize) {
    g_f7_st.clean_calls++;
    g_f7_st.last_clean_addr = (void *)addr;
    g_f7_st.last_clean_size = dsize;
}

void SCB_InvalidateDCache_by_Addr(uint32_t *addr, int32_t dsize) {
    g_f7_st.invalidate_calls++;
    g_f7_st.last_inv_addr = (void *)addr;
    g_f7_st.last_inv_size = dsize;
}

void HAL_GPIO_WritePin(GPIO_TypeDef *GPIOx, uint16_t GPIO_Pin, GPIO_PinState PinState) {
    g_f7_st.gpio_write_calls++;
    g_f7_st.last_gpio_state = PinState;
    if (GPIOx != NULL) {
        if (PinState == GPIO_PIN_SET) {
            GPIOx->ODR |= (uint32_t)GPIO_Pin;
        } else {
            GPIOx->ODR &= ~(uint32_t)GPIO_Pin;
        }
    }
}

uint32_t HAL_GetTick(void) { return g_f7_st.tick_ms; }

HAL_StatusTypeDef HAL_UART_Transmit_DMA(UART_HandleTypeDef *huart, const uint8_t *pData, uint16_t Size) {
    if ((huart == NULL) || (pData == NULL) || (Size == 0U)) { return HAL_ERROR; }
    if (huart->mock_tx_dma_active || huart->mock_tx_it_active) { return HAL_BUSY; }
    g_f7_st.tx_dma_calls++;
    huart->pTxBuffPtr = pData;
    huart->TxXferSize = Size;
    huart->gState = HAL_UART_STATE_BUSY_TX;
    huart->mock_tx_dma_active = true;
    return HAL_OK;
}

HAL_StatusTypeDef HAL_UART_Transmit_IT(UART_HandleTypeDef *huart, const uint8_t *pData, uint16_t Size) {
    if ((huart == NULL) || (pData == NULL) || (Size == 0U)) { return HAL_ERROR; }
    if (huart->mock_tx_dma_active || huart->mock_tx_it_active) { return HAL_BUSY; }
    g_f7_st.tx_it_calls++;
    huart->pTxBuffPtr = pData;
    huart->TxXferSize = Size;
    huart->gState = HAL_UART_STATE_BUSY_TX;
    huart->mock_tx_it_active = true;
    return HAL_OK;
}

HAL_StatusTypeDef HAL_UARTEx_ReceiveToIdle_DMA(UART_HandleTypeDef *huart, uint8_t *pData, uint16_t Size) {
    if ((huart == NULL) || (pData == NULL) || (Size == 0U)) { return HAL_ERROR; }
    if (huart->RxState == HAL_UART_STATE_BUSY_RX) { return HAL_BUSY; }
    g_f7_st.rx_dma_arm_calls++;
    huart->pRxBuffPtr = pData;
    huart->RxXferSize = Size;
    huart->RxState = HAL_UART_STATE_BUSY_RX;
    huart->mock_rx_dma_armed = true;
    if (huart->hdmarx != NULL) { huart->hdmarx->mock_ndtr = Size; }
    return HAL_OK;
}

HAL_StatusTypeDef HAL_UARTEx_ReceiveToIdle_IT(UART_HandleTypeDef *huart, uint8_t *pData, uint16_t Size) {
    if ((huart == NULL) || (pData == NULL) || (Size == 0U)) { return HAL_ERROR; }
    if (huart->RxState == HAL_UART_STATE_BUSY_RX) { return HAL_BUSY; }
    g_f7_st.rx_it_arm_calls++;
    huart->pRxBuffPtr = pData;
    huart->RxXferSize = Size;
    huart->RxState = HAL_UART_STATE_BUSY_RX;
    huart->mock_rx_it_armed = true;
    return HAL_OK;
}

HAL_StatusTypeDef HAL_UART_AbortReceive(UART_HandleTypeDef *huart) {
    if (huart == NULL) { return HAL_ERROR; }
    g_f7_st.abort_rx_calls++;
    huart->mock_rx_dma_armed = false;
    huart->mock_rx_it_armed = false;
    huart->RxState = HAL_UART_STATE_READY;
    return HAL_OK;
}

HAL_StatusTypeDef HAL_UART_AbortTransmit(UART_HandleTypeDef *huart) {
    if (huart == NULL) { return HAL_ERROR; }
    g_f7_st.abort_tx_calls++;
    huart->mock_tx_dma_active = false;
    huart->mock_tx_it_active = false;
    huart->gState = HAL_UART_STATE_READY;
    return HAL_OK;
}

HAL_StatusTypeDef HAL_RS485Ex_Init(UART_HandleTypeDef *huart, uint32_t Polarity, uint32_t AssertionTime,
                                   uint32_t DeassertionTime) {
    if (huart == NULL) { return HAL_ERROR; }
    huart->mock_hw_dem_calls++;
    huart->mock_hw_dem_polarity = Polarity;
    huart->mock_hw_dem_assert_time = AssertionTime;
    huart->mock_hw_dem_deassert_time = DeassertionTime;
    return HAL_OK;
}
