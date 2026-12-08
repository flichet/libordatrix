/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_stm32f7.h"

#include <string.h>

static uint32_t odx_stm32f7_irq_save(void) {
#if defined(__ARM_ARCH) && defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M')
    uint32_t primask = 0U;
    __asm__ volatile("mrs %0, primask" : "=r"(primask)::"memory");
    __asm__ volatile("cpsid i" ::: "memory");
    return primask;
#else
    return 0U;
#endif
}

static void odx_stm32f7_irq_restore(uint32_t primask) {
#if defined(__ARM_ARCH) && defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M')
    __asm__ volatile("msr primask, %0" ::"r"(primask) : "memory");
#else
    (void)primask;
#endif
}

static uint32_t odx_stm32f7_now_ms(void *ctx) {
    const odx_stm32f7_uart_t *drv = (const odx_stm32f7_uart_t *)ctx;
    if ((drv != NULL) && (drv->cfg.get_tick_ms != NULL)) { return drv->cfg.get_tick_ms(drv->cfg.tick_ctx); }
    return HAL_GetTick();
}

static void odx_stm32f7_set_de(void *ctx, bool de_high) {
    odx_stm32f7_uart_t *drv = (odx_stm32f7_uart_t *)ctx;
    if (drv == NULL) { return; }
    if (!de_high && drv->tx_busy) {
        (void)HAL_UART_AbortTransmit(drv->cfg.huart);
        drv->tx_busy = false;
    }
    if ((drv->cfg.de_mode == ODX_STM32F7_DE_HW_DEM) || (drv->cfg.de_port == NULL)) { return; }
    bool pin_high = drv->cfg.de_active_high ? de_high : !de_high;
    HAL_GPIO_WritePin(drv->cfg.de_port, drv->cfg.de_pin, pin_high ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

static odx_status_t odx_stm32f7_tx_submit(odx_stm32f7_uart_t *drv, uint16_t len, HAL_StatusTypeDef *out_hst) {
    if (drv->cfg.xfer_mode == ODX_STM32F7_UART_MODE_DMA) {
        odx_status_t cst = odx_stm32f7_dcache_clean_safe(drv->cfg.tx_buf, len, &drv->stats.cache);
        if (cst != ODX_OK) { return cst; }
        *out_hst = HAL_UART_Transmit_DMA(drv->cfg.huart, drv->cfg.tx_buf, len);
        return ODX_OK;
    }
    *out_hst = HAL_UART_Transmit_IT(drv->cfg.huart, drv->cfg.tx_buf, len);
    return ODX_OK;
}

static odx_status_t odx_stm32f7_tx_start(void *ctx, const uint8_t *data, uint16_t len) {
    odx_stm32f7_uart_t *drv = (odx_stm32f7_uart_t *)ctx;
    if ((drv == NULL) || !drv->initialized || (data == NULL) || (len == 0U)) { return ODX_ERR_INVALID_ARG; }
    if (drv->tx_busy) {
        drv->stats.tx_busy_rejects++;
        return ODX_ERR_TX_BUSY;
    }
    if ((size_t)len > drv->cfg.tx_buf_cap) { return ODX_ERR_MTU_EXCEEDED; }
    memcpy(drv->cfg.tx_buf, data, len);
    drv->tx_busy = true;
    drv->stats.tx_started++;

    HAL_StatusTypeDef hst = HAL_OK;
    odx_status_t sst = odx_stm32f7_tx_submit(drv, len, &hst);
    if (sst != ODX_OK) {
        drv->tx_busy = false;
        return sst;
    }
    if (hst == HAL_BUSY) {
        drv->tx_busy = false;
        drv->stats.tx_busy_rejects++;
        return ODX_ERR_TX_BUSY;
    }
    if (hst != HAL_OK) {
        drv->tx_busy = false;
        return ODX_ERR_IO;
    }
    return ODX_OK;
}

static HAL_StatusTypeDef odx_stm32f7_arm_rx(odx_stm32f7_uart_t *drv) {
    drv->rx_last_pos = 0U;
    if (drv->cfg.port != NULL) { drv->cfg.port->dma_last_pos = 0U; }
    if (drv->cfg.xfer_mode == ODX_STM32F7_UART_MODE_DMA) {
        return HAL_UARTEx_ReceiveToIdle_DMA(drv->cfg.huart, drv->cfg.rx_buf, (uint16_t)drv->cfg.rx_buf_cap);
    }
    return HAL_UARTEx_ReceiveToIdle_IT(drv->cfg.huart, drv->cfg.rx_buf, (uint16_t)drv->cfg.rx_buf_cap);
}

static void odx_stm32f7_wake(const odx_stm32f7_uart_t *drv) {
    if ((drv != NULL) && (drv->cfg.on_wake != NULL)) { drv->cfg.on_wake(drv->cfg.wake_ctx); }
}

void odx_stm32f7_uart_cfg_init(odx_stm32f7_uart_cfg_t *cfg) {
    if (cfg == NULL) { return; }
    memset(cfg, 0, sizeof(*cfg));
    cfg->xfer_mode = ODX_STM32F7_UART_MODE_DMA;
    cfg->de_mode = ODX_STM32F7_DE_HW_DEM;
    cfg->de_active_high = true;
}

odx_status_t odx_stm32f7_uart_enable_hw_dem(UART_HandleTypeDef *huart, uint32_t assertion_time,
                                            uint32_t deassertion_time, uint32_t polarity) {
    if (huart == NULL) { return ODX_ERR_INVALID_ARG; }
    return (HAL_RS485Ex_Init(huart, polarity, assertion_time, deassertion_time) == HAL_OK) ? ODX_OK : ODX_ERR_IO;
}

static bool odx_stm32f7_dma_align_valid(const odx_stm32f7_uart_cfg_t *cfg) {
    if (cfg->xfer_mode != ODX_STM32F7_UART_MODE_DMA) { return true; }
    size_t mask = (size_t)(ODX_STM32F7_DCACHE_LINE_SIZE - 1U);
    if (!odx_stm32f7_is_dtcm(cfg->rx_buf, cfg->rx_buf_cap) &&
        ((((uintptr_t)cfg->rx_buf & mask) != 0U) || ((cfg->rx_buf_cap & mask) != 0U))) {
        return false;
    }
    return odx_stm32f7_is_dtcm(cfg->tx_buf, cfg->tx_buf_cap) || (((uintptr_t)cfg->tx_buf & mask) == 0U);
}

static bool odx_stm32f7_uart_bufs_valid(const odx_stm32f7_uart_cfg_t *cfg) {
    return (cfg->rx_buf != NULL) && (cfg->tx_buf != NULL) && (cfg->rx_buf_cap >= ODX_STM32F7_DCACHE_LINE_SIZE) &&
           (cfg->tx_buf_cap >= ODX_STM32F7_DCACHE_LINE_SIZE) && (cfg->rx_buf_cap <= 65535U) &&
           (cfg->tx_buf_cap <= 65535U);
}

static bool odx_stm32f7_uart_cfg_valid(const odx_stm32f7_uart_cfg_t *cfg) {
    if ((cfg == NULL) || (cfg->huart == NULL) || (cfg->port == NULL) || !odx_stm32f7_uart_bufs_valid(cfg)) {
        return false;
    }
    if ((cfg->de_mode == ODX_STM32F7_DE_GPIO) && (cfg->de_port == NULL)) { return false; }
    return odx_stm32f7_dma_align_valid(cfg);
}

odx_status_t odx_stm32f7_uart_init(odx_stm32f7_uart_t *drv, const odx_stm32f7_uart_cfg_t *cfg) {
    if ((drv == NULL) || !odx_stm32f7_uart_cfg_valid(cfg)) { return ODX_ERR_INVALID_ARG; }

    memset(drv, 0, sizeof(*drv));
    drv->cfg = *cfg;
    drv->rx_circular = (cfg->xfer_mode == ODX_STM32F7_UART_MODE_DMA) && (cfg->huart->hdmarx != NULL) &&
                       (cfg->huart->hdmarx->Init.Mode == DMA_CIRCULAR);

    drv->hw.set_de = odx_stm32f7_set_de;
    drv->hw.uart_dma_tx_start = odx_stm32f7_tx_start;
    drv->hw.get_tick_ms = odx_stm32f7_now_ms;
    drv->hw.crc = cfg->crc;

    odx_stm32f7_set_de(drv, false);
    drv->initialized = true;
    if (!cfg->defer_rx_start && (odx_stm32f7_arm_rx(drv) != HAL_OK)) {
        memset(drv, 0, sizeof(*drv));
        return ODX_ERR_IO;
    }
    return ODX_OK;
}

odx_status_t odx_stm32f7_uart_start_rx(odx_stm32f7_uart_t *drv) {
    if ((drv == NULL) || !drv->initialized) { return ODX_ERR_INVALID_ARG; }
    return (odx_stm32f7_arm_rx(drv) == HAL_OK) ? ODX_OK : ODX_ERR_IO;
}

void odx_stm32f7_uart_deinit(odx_stm32f7_uart_t *drv) {
    if ((drv == NULL) || !drv->initialized) { return; }
    (void)HAL_UART_AbortTransmit(drv->cfg.huart);
    (void)HAL_UART_AbortReceive(drv->cfg.huart);
    drv->tx_busy = false;
    odx_stm32f7_set_de(drv, false);
    memset(drv, 0, sizeof(*drv));
}

const odx_rs485_hw_t *odx_stm32f7_uart_hw(const odx_stm32f7_uart_t *drv) {
    return ((drv != NULL) && drv->initialized) ? &drv->hw : NULL;
}

static size_t odx_stm32f7_dma_pos(const odx_stm32f7_uart_t *drv, size_t cap) {
    uint32_t ndtr = __HAL_DMA_GET_COUNTER(drv->cfg.huart->hdmarx);
    size_t pos = ((size_t)ndtr <= cap) ? (cap - (size_t)ndtr) : 0U;
    return (pos >= cap) ? 0U : pos;
}

odx_status_t odx_stm32f7_uart_poll_dma_rx(odx_stm32f7_uart_t *drv) {
    if ((drv == NULL) || !drv->initialized) { return ODX_ERR_INVALID_ARG; }
    if (!drv->rx_circular || (drv->cfg.huart->hdmarx == NULL)) { return ODX_OK; }
    uint32_t primask = odx_stm32f7_irq_save();
    size_t cap = drv->cfg.rx_buf_cap;
    size_t pos = odx_stm32f7_dma_pos(drv, cap);
    size_t prev = drv->cfg.port->dma_last_pos;
    if (pos == prev) {
        odx_stm32f7_irq_restore(primask);
        return ODX_OK;
    }
    size_t delta = (pos >= prev) ? (pos - prev) : ((cap - prev) + pos);
    odx_status_t cst = odx_stm32f7_dcache_invalidate_safe(drv->cfg.rx_buf, cap, &drv->stats.cache);
    if (cst != ODX_OK) {
        odx_stm32f7_irq_restore(primask);
        return cst;
    }
    odx_status_t st = odx_rs485_ingest_dma_ring(drv->cfg.port, drv->cfg.rx_buf, cap, pos);
    if (st == ODX_OK) { drv->stats.rx_bytes += (uint32_t)delta; }
    odx_stm32f7_irq_restore(primask);
    return st;
}

static size_t odx_stm32f7_circular_delta(size_t size, size_t prev, size_t cap) {
    if (size >= cap) { return (prev == 0U) ? cap : (cap - prev); }
    return (size >= prev) ? (size - prev) : ((cap - prev) + size);
}

static void odx_stm32f7_on_rx_circular(odx_stm32f7_uart_t *drv, uint16_t size) {
    size_t cap = drv->cfg.rx_buf_cap;
    uint32_t primask = odx_stm32f7_irq_save();
    size_t prev = drv->cfg.port->dma_last_pos;
    size_t delta = odx_stm32f7_circular_delta((size_t)size, prev, cap);
    (void)odx_stm32f7_dcache_invalidate_safe(drv->cfg.rx_buf, cap, &drv->stats.cache);
    odx_status_t st = ODX_OK;
    if ((size_t)size >= cap) {
        if ((prev == 0U) && (cap >= 2U)) {
            st = odx_rs485_ingest_dma_ring(drv->cfg.port, drv->cfg.rx_buf, cap, cap - 1U);
        }
        if (st == ODX_OK) { st = odx_rs485_ingest_dma_ring(drv->cfg.port, drv->cfg.rx_buf, cap, 0U); }
    } else {
        st = odx_rs485_ingest_dma_ring(drv->cfg.port, drv->cfg.rx_buf, cap, (size_t)size);
    }
    if (st == ODX_OK) { drv->stats.rx_bytes += (uint32_t)delta; }
    odx_stm32f7_irq_restore(primask);
}

static void odx_stm32f7_on_rx_linear(odx_stm32f7_uart_t *drv, uint16_t size) {
    size_t cap = drv->cfg.rx_buf_cap;
    if (drv->cfg.xfer_mode == ODX_STM32F7_UART_MODE_DMA) {
        (void)odx_stm32f7_dcache_invalidate_safe(drv->cfg.rx_buf, cap, &drv->stats.cache);
    }
    size_t end = ((size_t)size <= cap) ? (size_t)size : cap;
    if (end > drv->rx_last_pos) {
        size_t delta = end - drv->rx_last_pos;
        if (odx_rs485_feed_rx(drv->cfg.port, drv->cfg.rx_buf + drv->rx_last_pos, delta) == ODX_OK) {
            drv->stats.rx_bytes += (uint32_t)delta;
        }
        drv->rx_last_pos = end;
    }
    if (drv->cfg.huart->RxState != HAL_UART_STATE_BUSY_RX) {
        drv->rx_last_pos = 0U;
        (void)odx_stm32f7_arm_rx(drv);
    }
}

void odx_stm32f7_uart_on_rx_event(odx_stm32f7_uart_t *drv, uint16_t size) {
    if ((drv == NULL) || !drv->initialized || (drv->cfg.port == NULL)) { return; }
    drv->stats.rx_events++;
    if (drv->rx_circular) {
        odx_stm32f7_on_rx_circular(drv, size);
    } else {
        odx_stm32f7_on_rx_linear(drv, size);
    }
    odx_stm32f7_wake(drv);
}

void odx_stm32f7_uart_on_tx_cplt(odx_stm32f7_uart_t *drv) {
    if ((drv == NULL) || !drv->initialized || (drv->cfg.port == NULL)) { return; }
    drv->tx_busy = false;
    drv->stats.tx_completed++;
    (void)odx_rs485_on_uart_tc(drv->cfg.port, odx_stm32f7_now_ms(drv));
    odx_stm32f7_wake(drv);
}

void odx_stm32f7_uart_on_error(odx_stm32f7_uart_t *drv) {
    if ((drv == NULL) || !drv->initialized) { return; }
    drv->stats.uart_errors++;
    if (drv->tx_busy && (drv->cfg.huart->gState != HAL_UART_STATE_BUSY_TX)) {
        drv->tx_busy = false;
        odx_stm32f7_set_de(drv, false);
    }
    (void)HAL_UART_AbortReceive(drv->cfg.huart);
    (void)odx_stm32f7_arm_rx(drv);
    odx_stm32f7_wake(drv);
}

void odx_stm32f7_uart_set_wake(odx_stm32f7_uart_t *drv, void (*on_wake)(void *wake_ctx), void *wake_ctx) {
    if (drv == NULL) { return; }
    drv->cfg.on_wake = on_wake;
    drv->cfg.wake_ctx = wake_ctx;
}

odx_status_t odx_stm32f7_uart_get_stats(const odx_stm32f7_uart_t *drv, odx_stm32f7_uart_stats_t *out_stats) {
    if ((drv == NULL) || !drv->initialized || (out_stats == NULL)) { return ODX_ERR_INVALID_ARG; }
    *out_stats = drv->stats;
    return ODX_OK;
}
