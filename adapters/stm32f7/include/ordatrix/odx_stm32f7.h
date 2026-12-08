/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_stm32f7.h
 * @brief Pure STM32F7 HAL (`stm32f7xx_hal.h`) DMA/IT UART RS-485/RS-422, D-Cache, MPU, and CRC adapter.
 */
#ifndef ODX_STM32F7_H
#define ODX_STM32F7_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ordatrix/odx_crc_stm32.h"
#include "ordatrix/odx_rs485.h"
#include "stm32f7xx_hal.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Cortex-M7 L1 data cache line size in bytes on STM32F7. */
#define ODX_STM32F7_DCACHE_LINE_SIZE 32U

#ifndef ODX_STM32F7_DTCM_BASE
/** @brief Inclusive start physical address of STM32F7 DTCM-RAM (`0x20000000`). */
#define ODX_STM32F7_DTCM_BASE 0x20000000U
#endif

#ifndef ODX_STM32F7_DTCM_END
#ifdef SRAM1_BASE
/** @brief Exclusive end physical address of STM32F7 DTCM-RAM (`SRAM1_BASE`). */
#define ODX_STM32F7_DTCM_END SRAM1_BASE
#else
/** @brief Exclusive end physical address fallback for STM32F7 DTCM-RAM (`0x20020000`). */
#define ODX_STM32F7_DTCM_END 0x20020000U
#endif
#endif

/** @brief UART DMA vs interrupt-driven non-DMA transfer mode selector. */
typedef enum {
    ODX_STM32F7_UART_MODE_DMA = 0, /**< `HAL_UARTEx_ReceiveToIdle_DMA` + `HAL_UART_Transmit_DMA` w/ D-Cache sync. */
    ODX_STM32F7_UART_MODE_IT = 1   /**< `HAL_UARTEx_ReceiveToIdle_IT` + `HAL_UART_Transmit_IT` (zero DMA). */
} odx_stm32f7_xfer_mode_t;

/** @brief RS-485 transceiver Driver-Enable (`DE`) actuation strategy. */
typedef enum {
    ODX_STM32F7_DE_HW_DEM = 0, /**< Peripheral USART `DE` output via `HAL_RS485Ex_Init`; `set_de` is no-op. */
    ODX_STM32F7_DE_GPIO = 1    /**< GPIO `DE` pin driven high on TX start and released on `UART_IT_TC`. */
} odx_stm32f7_de_mode_t;

/** @brief Cortex-M7 D-Cache maintenance, DTCM bypass, and MPU configuration counters. */
typedef struct odx_stm32f7_cache_stats {
    uint32_t dcache_cleans;      /**< Executed `SCB_CleanDCache_by_Addr` operations. */
    uint32_t dcache_invalidates; /**< Executed `SCB_InvalidateDCache_by_Addr` operations. */
    uint32_t dtcm_bypasses;      /**< Cache maintenance calls bypassed in DTCM `[0x20000000 .. DTCM_END)`. */
    uint32_t mpu_configs;        /**< Applied `HAL_MPU_ConfigRegion` non-cacheable region configs. */
} odx_stm32f7_cache_stats_t;

/** @brief Cumulative STM32F7 UART TX/RX, error recovery, and D-Cache statistics. */
typedef struct odx_stm32f7_uart_stats {
    uint32_t tx_started;             /**< Outbound frames accepted into `HAL_UART_Transmit_DMA`/`_IT`. */
    uint32_t tx_completed;           /**< Hardware `TC` completions forwarded to `odx_rs485_on_uart_tc`. */
    uint32_t tx_busy_rejects;        /**< Transmit requests rejected while previous frame still shifting. */
    uint32_t rx_events;              /**< Handled `HAL_UARTEx_RxEventCallback` invocations. */
    uint32_t rx_bytes;               /**< Cumulative RX bytes forwarded to `odx_rs485_t`. */
    uint32_t uart_errors;            /**< Handled `HAL_UART_ErrorCallback` RX abort + re-arm recoveries. */
    odx_stm32f7_cache_stats_t cache; /**< Nested D-Cache maintenance and DTCM bypass statistics. */
} odx_stm32f7_uart_stats_t;

/** @brief Caller configuration binding an STM32F7 `UART_HandleTypeDef` to `odx_rs485_t`. */
typedef struct odx_stm32f7_uart_cfg {
    UART_HandleTypeDef *huart;         /**< Required initialized STM32F7 HAL UART handle. */
    odx_stm32f7_xfer_mode_t xfer_mode; /**< `DMA` (with cache maintenance) or non-DMA `IT` mode. */
    odx_stm32f7_de_mode_t de_mode;     /**< Hardware `DEM` (`HW_DEM`) or software GPIO `DE` control. */
    GPIO_TypeDef *de_port;             /**< GPIO port driving `DE` pin when `de_mode == ODX_STM32F7_DE_GPIO`. */
    uint16_t de_pin;                   /**< GPIO pin mask driving `DE` pin (`GPIO_PIN_*`). */
    bool de_active_high;               /**< True when `DE` asserts on `GPIO_PIN_SET` (default true). */
    bool defer_rx_start;               /**< Defer arming HAL RX until caller invokes `odx_stm32f7_uart_start_rx`. */
    uint8_t *rx_buf;   /**< Caller RX staging/DMA ring (`32 B`-aligned outside DTCM; avoid sharing cache lines with CPU
                          variables in non-DTCM DMA RAM). */
    size_t rx_buf_cap; /**< Byte capacity of `rx_buf` (`32 .. 65535`, must be a multiple of `32` bytes). */
    uint8_t *tx_buf;   /**< Caller TX staging buffer (`32 B`-aligned outside DTCM). */
    size_t tx_buf_cap; /**< Byte capacity of `tx_buf` (`32 .. 65535`). */
    odx_rs485_t *port; /**< Bound `odx_rs485_t` instance receiving RX/TC callbacks. */
    uint32_t (*get_tick_ms)(void *tick_ctx); /**< Optional ms clock override (`NULL` uses `HAL_GetTick()`). */
    void *tick_ctx;                          /**< Opaque caller context passed to `get_tick_ms`. */
    odx_crc_fn_t crc;                        /**< Optional CRC acceleration hook (e.g., `odx_stm32_crc`). */
    void (*on_wake)(void *wake_ctx);         /**< Optional decoupled wake callback fired from HAL ISRs. */
    void *wake_ctx;                          /**< Opaque context passed to `on_wake`. */
} odx_stm32f7_uart_cfg_t;

/** @brief Runtime STM32F7 UART adapter providing `odx_rs485_hw_t` callbacks. */
typedef struct odx_stm32f7_uart {
    odx_stm32f7_uart_cfg_t cfg;     /**< Copied hardware bindings and buffer spans. */
    odx_rs485_hw_t hw;              /**< Populated `odx_rs485_hw_t` vtable wired to this driver. */
    size_t rx_last_pos;             /**< Processed write offset for linear `DMA_NORMAL` / `IT` `HT -> IDLE/TC`. */
    volatile bool tx_busy;          /**< True while HAL TX DMA/IT transfer is actively shifting out. */
    bool rx_circular;               /**< True when `DMA` RX uses `DMA_CIRCULAR` continuous ring mode. */
    bool initialized;               /**< True after successful `odx_stm32f7_uart_init`. */
    odx_stm32f7_uart_stats_t stats; /**< Cumulative TX/RX, error recovery, and D-Cache statistics. */
} odx_stm32f7_uart_t;

/** @brief Return `true` when `[addr, addr + len)` resides entirely inside non-cacheable `DTCM-RAM`. */
bool odx_stm32f7_is_dtcm(const void *addr, size_t len);
/** @brief Clean Cortex-M7 D-Cache lines covering `[addr, addr + len)` unless DTCM or D-Cache disabled. */
odx_status_t odx_stm32f7_dcache_clean_safe(const void *addr, size_t len, odx_stm32f7_cache_stats_t *stats);
/**
 * @brief Invalidate strictly `32 B`-aligned cache lines `[addr, addr + len)` unless DTCM or disabled.
 * @warning Both `addr` and `len` must be aligned to `ODX_STM32F7_DCACHE_LINE_SIZE` (`32 B`) for non-DTCM RAM.
 */
odx_status_t odx_stm32f7_dcache_invalidate_safe(void *addr, size_t len, odx_stm32f7_cache_stats_t *stats);
/**
 * @brief Configure MPU region `region_number` at `base_addr` as non-cacheable shareable DMA SRAM.
 * @warning Enforces `region_number < 16` (`0..7` valid on `STM32F74x/75x`, `0..15` on `STM32F76x/77x`),
 *          `0x04 <= region_size <= 0x1F`, and natural `2^(region_size + 1)` alignment of `base_addr`
 *          (`base_addr == 0` when `region_size == 0x1F`), applied under critical-section IRQ mask.
 */
odx_status_t odx_stm32f7_mpu_config_noncacheable(uint32_t base_addr, uint8_t region_number, uint8_t region_size,
                                                 odx_stm32f7_cache_stats_t *stats);
/** @brief Initialize `ordatrix::crc_stm32` context on `crc_regs` (`CRC_BASE` or `NULL` RTL sim) and bind default. */
void odx_stm32f7_crc_init_default(odx_stm32_crc_ctx_t *crc_ctx, odx_stm32_crc_regs_t *crc_regs);

/** @brief Populate `cfg` with deterministic STM32F7 UART defaults (`DMA`, `de_active_high = true`). */
void odx_stm32f7_uart_cfg_init(odx_stm32f7_uart_cfg_t *cfg);
/** @brief Optional helper configuring USART hardware `DEM` mode via `HAL_RS485Ex_Init`. */
odx_status_t odx_stm32f7_uart_enable_hw_dem(UART_HandleTypeDef *huart, uint32_t assertion_time,
                                            uint32_t deassertion_time, uint32_t polarity);
/**
 * @brief Initialize `drv` from `cfg`, build `odx_rs485_hw_t`, and arm RX unless `defer_rx_start` is true.
 * @note Validates `32 <= rx_buf_cap <= 65535`, `rx_buf_cap % 32 == 0`, and `32 <= tx_buf_cap <= 65535`.
 */
odx_status_t odx_stm32f7_uart_init(odx_stm32f7_uart_t *drv, const odx_stm32f7_uart_cfg_t *cfg);
/** @brief Reset RX cursors and arm `HAL_UARTEx_ReceiveToIdle_DMA`/`_IT` after bus objects are ready. */
odx_status_t odx_stm32f7_uart_start_rx(odx_stm32f7_uart_t *drv);
/** @brief Abort HAL RX reception and reset driver state cleanly. */
void odx_stm32f7_uart_deinit(odx_stm32f7_uart_t *drv);
/** @brief Return populated `odx_rs485_hw_t` vtable owned by `drv`. */
const odx_rs485_hw_t *odx_stm32f7_uart_hw(const odx_stm32f7_uart_t *drv);
/**
 * @brief Poll circular DMA write cursor (`__HAL_DMA_GET_COUNTER`) and ingest unread bytes.
 * @note Serializes DMA cursor handoff against `HAL_UARTEx_RxEventCallback` via Cortex-M `PRIMASK` critical section.
 */
odx_status_t odx_stm32f7_uart_poll_dma_rx(odx_stm32f7_uart_t *drv);
/**
 * @brief Handle `HAL_UARTEx_RxEventCallback(huart, size)` from DMA or IT mode and trigger `on_wake`.
 * @note Circular DMA overlaps are serialized with `PRIMASK`; non-circular `DMA_NORMAL`/`IT` relies on
 *       HAL RX/error ISR serialization against main-loop teardown.
 */
void odx_stm32f7_uart_on_rx_event(odx_stm32f7_uart_t *drv, uint16_t size);
/**
 * @brief Handle `HAL_UART_TxCpltCallback(huart)` (`UART_IT_TC`), release `DE`, and trigger `on_wake`.
 * @note Clears volatile `tx_busy` and notifies `odx_rs485_on_uart_tc()`; serialize main-loop `odx_rs485_poll()` /
 *       `odx_stm32f7_uart_deinit()` against UART TX-complete / error ISRs.
 */
void odx_stm32f7_uart_on_tx_cplt(odx_stm32f7_uart_t *drv);
/** @brief Handle `HAL_UART_ErrorCallback(huart)` by aborting/clearing RX, re-arming, and triggering `on_wake`. */
void odx_stm32f7_uart_on_error(odx_stm32f7_uart_t *drv);
/** @brief Update decoupled ISR wakeup callback (`on_wake(wake_ctx)`). */
void odx_stm32f7_uart_set_wake(odx_stm32f7_uart_t *drv, void (*on_wake)(void *wake_ctx), void *wake_ctx);
/** @brief Copy STM32F7 UART statistics snapshot into `out_stats`. */
odx_status_t odx_stm32f7_uart_get_stats(const odx_stm32f7_uart_t *drv, odx_stm32f7_uart_stats_t *out_stats);

#ifdef __cplusplus
}
#endif

#endif /* ODX_STM32F7_H */
