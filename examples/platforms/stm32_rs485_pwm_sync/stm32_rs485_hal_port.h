/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ODX_STM32_RS485_HAL_PORT_H
#define ODX_STM32_RS485_HAL_PORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "ordatrix/odx_rs485.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ODX_STM32_USART_CR1_IDLEIE (1U << 4U)
#define ODX_STM32_USART_CR1_TCIE (1U << 6U)
#define ODX_STM32_USART_ISR_IDLE (1U << 4U)
#define ODX_STM32_USART_ISR_TC (1U << 6U)
#define ODX_STM32_USART_ISR_TXE (1U << 7U)
#define ODX_STM32_USART_ICR_IDLECF (1U << 4U)
#define ODX_STM32_USART_ICR_TCCF (1U << 6U)

typedef struct {
    volatile uint32_t CR1;
    volatile uint32_t ISR;
    volatile uint32_t ICR;
    volatile uint32_t TDR;
    volatile uint32_t RDR;
} odx_stm32_usart_regs_t;

typedef struct {
    volatile uint32_t BSRR;
    uint32_t pin_mask;
    bool de_pin_high;
    uint32_t de_high_edges;
    uint32_t de_low_edges;
    uint32_t de_drop_while_tc_low;
} odx_stm32_gpio_de_t;

typedef struct {
    uint8_t *ring;
    size_t cap;
    volatile uint32_t NDTR;
    size_t sw_write_pos;
} odx_stm32_dma_rx_t;

typedef struct odx_stm32_uart_hw {
    odx_stm32_usart_regs_t usart;
    odx_stm32_gpio_de_t gpio_de;
    odx_stm32_dma_rx_t dma_rx;
    uint8_t tx_shift_buf[512];
    uint16_t tx_shift_len;
    volatile uint32_t tx_dma_ndtr;
    uint32_t now_ms;
    bool tx_in_flight;
    bool echo_to_own_rx;
    struct odx_stm32_uart_hw *bus_peers[4];
    size_t peer_count;
    uint32_t dma_tx_kicks;
    uint32_t tc_isrs;
    uint32_t idle_isrs;
} odx_stm32_uart_hw_t;

static inline void odx_stm32_uart_hw_init(odx_stm32_uart_hw_t *hw, uint8_t *rx_dma_buf, size_t rx_dma_cap,
                                          uint32_t de_pin_mask, bool echo_to_own_rx) {
    memset(hw, 0, sizeof(*hw));
    hw->usart.CR1 = ODX_STM32_USART_CR1_IDLEIE | ODX_STM32_USART_CR1_TCIE;
    hw->usart.ISR = ODX_STM32_USART_ISR_TXE | ODX_STM32_USART_ISR_TC;
    hw->gpio_de.pin_mask = (de_pin_mask != 0U) ? de_pin_mask : 1U;
    hw->dma_rx.ring = rx_dma_buf;
    hw->dma_rx.cap = rx_dma_cap;
    hw->dma_rx.NDTR = (uint32_t)rx_dma_cap;
    hw->echo_to_own_rx = echo_to_own_rx;
}

static inline void odx_stm32_uart_set_de(void *ctx, bool de_high) {
    odx_stm32_uart_hw_t *hw = (odx_stm32_uart_hw_t *)ctx;
    if (de_high) {
        hw->gpio_de.BSRR = hw->gpio_de.pin_mask;
        if (!hw->gpio_de.de_pin_high) { hw->gpio_de.de_high_edges++; }
        hw->gpio_de.de_pin_high = true;
    } else {
        if (hw->gpio_de.de_pin_high && ((hw->usart.ISR & ODX_STM32_USART_ISR_TC) == 0U) && hw->tx_in_flight) {
            hw->gpio_de.de_drop_while_tc_low++;
        }
        hw->gpio_de.BSRR = hw->gpio_de.pin_mask << 16U;
        if (hw->gpio_de.de_pin_high) { hw->gpio_de.de_low_edges++; }
        hw->gpio_de.de_pin_high = false;
    }
}

static inline odx_status_t odx_stm32_uart_dma_tx_start(void *ctx, const uint8_t *data, uint16_t len) {
    odx_stm32_uart_hw_t *hw = (odx_stm32_uart_hw_t *)ctx;
    if ((len == 0U) || (len > sizeof(hw->tx_shift_buf)) || hw->tx_in_flight) { return ODX_ERR_TX_BUSY; }
    memcpy(hw->tx_shift_buf, data, len);
    hw->tx_shift_len = len;
    hw->tx_dma_ndtr = (uint32_t)len;
    hw->usart.ISR &= ~(ODX_STM32_USART_ISR_TC | ODX_STM32_USART_ISR_TXE);
    hw->tx_in_flight = true;
    hw->dma_tx_kicks++;
    return ODX_OK;
}

static inline uint32_t odx_stm32_uart_tick_ms(void *ctx) { return ((const odx_stm32_uart_hw_t *)ctx)->now_ms; }

static inline void odx_stm32_dma_push_rx_bytes(odx_stm32_uart_hw_t *rx_hw, const uint8_t *data, size_t len) {
    for (size_t i = 0U; i < len; ++i) {
        rx_hw->usart.RDR = data[i];
        rx_hw->dma_rx.ring[rx_hw->dma_rx.sw_write_pos] = data[i];
        rx_hw->dma_rx.sw_write_pos++;
        if (rx_hw->dma_rx.sw_write_pos >= rx_hw->dma_rx.cap) { rx_hw->dma_rx.sw_write_pos = 0U; }
        uint32_t rem = (uint32_t)(rx_hw->dma_rx.cap - rx_hw->dma_rx.sw_write_pos);
        rx_hw->dma_rx.NDTR = (rem == 0U) ? (uint32_t)rx_hw->dma_rx.cap : rem;
    }
    rx_hw->usart.ISR |= ODX_STM32_USART_ISR_IDLE;
}

static inline void odx_stm32_uart_step_dma_complete(odx_stm32_uart_hw_t *hw) {
    if (!hw->tx_in_flight) { return; }
    hw->tx_dma_ndtr = 0U;
    hw->usart.TDR = hw->tx_shift_buf[hw->tx_shift_len - 1U];
    /* DMA finished writing TDR, so TXE=1 while final stop bit is still shifting (TC=0). */
    hw->usart.ISR |= ODX_STM32_USART_ISR_TXE;
}

static inline odx_status_t odx_stm32_uart_rx_idle_isr(odx_stm32_uart_hw_t *hw, odx_rs485_t *port) {
    if ((hw->usart.ISR & ODX_STM32_USART_ISR_IDLE) == 0U) { return ODX_OK; }
    hw->usart.ICR = ODX_STM32_USART_ICR_IDLECF;
    hw->usart.ISR &= ~ODX_STM32_USART_ISR_IDLE;
    hw->idle_isrs++;
    size_t write_pos = hw->dma_rx.cap - (size_t)hw->dma_rx.NDTR;
    if (write_pos >= hw->dma_rx.cap) { write_pos = 0U; }
    return odx_rs485_ingest_dma_ring(port, hw->dma_rx.ring, hw->dma_rx.cap, write_pos);
}

static inline odx_status_t odx_stm32_uart_step_tc_isr(odx_stm32_uart_hw_t *hw, odx_rs485_t *port, uint32_t now_ms) {
    if (!hw->tx_in_flight) { return ODX_OK; }
    if (hw->tx_dma_ndtr != 0U) { odx_stm32_uart_step_dma_complete(hw); }
    if (hw->echo_to_own_rx) { odx_stm32_dma_push_rx_bytes(hw, hw->tx_shift_buf, hw->tx_shift_len); }
    for (size_t p = 0U; p < hw->peer_count; ++p) {
        if (hw->bus_peers[p] != NULL) {
            odx_stm32_dma_push_rx_bytes(hw->bus_peers[p], hw->tx_shift_buf, hw->tx_shift_len);
        }
    }
    hw->tx_in_flight = false;
    hw->usart.ISR |= ODX_STM32_USART_ISR_TC;
    hw->tc_isrs++;
    hw->usart.ICR = ODX_STM32_USART_ICR_TCCF;
    return odx_rs485_on_uart_tc(port, now_ms);
}

static inline odx_rs485_hw_t odx_stm32_uart_vtable(odx_crc_fn_t crc_fn) {
    odx_rs485_hw_t vt;
    vt.set_de = odx_stm32_uart_set_de;
    vt.uart_dma_tx_start = odx_stm32_uart_dma_tx_start;
    vt.get_tick_ms = odx_stm32_uart_tick_ms;
    vt.crc = crc_fn;
    return vt;
}

#ifdef __cplusplus
}
#endif

#endif /* ODX_STM32_RS485_HAL_PORT_H */
