/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_crc_stm32.h
 * @brief Optional STM32 programmable CRCv2 hardware peripheral (8/16/32-bit POLYSIZE) CRC adapter.
 */
#ifndef ODX_CRC_STM32_H
#define ODX_CRC_STM32_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Optional multi-profile hardware CRC adapter for STM32 programmable CRCv2 peripherals
 * (STM32F7, STM32H7, STM32G0, STM32G4, STM32L4, STM32L5, STM32U5, STM32WB, STM32WL).
 *
 * NOTE: Legacy STM32F1 / STM32F2 / STM32F4 devices have a fixed 0x04C11DB7 Ethernet
 * polynomial and cannot offload Castagnoli or Koopman profiles in hardware; build the
 * core with -DODX_CRC32C_SMALL_TABLE=1 or bind NULL for software nibble CRC.
 */

/// @brief STM32 CRC CR register reset bit.
#define ODX_STM32_CRC_CR_RESET 0x00000001U
/// @brief STM32 CRC CR register 32-bit POLYSIZE configuration (`00`).
#define ODX_STM32_CRC_CR_POLYSIZE_32 0x00000000U
/// @brief STM32 CRC CR register 16-bit POLYSIZE configuration (`01`).
#define ODX_STM32_CRC_CR_POLYSIZE_16 0x00000008U
/// @brief STM32 CRC CR register 8-bit POLYSIZE configuration (`10`).
#define ODX_STM32_CRC_CR_POLYSIZE_8 0x00000010U
/// @brief STM32 CRC CR POLYSIZE field bit mask.
#define ODX_STM32_CRC_CR_POLYSIZE_MASK 0x00000018U
/// @brief STM32 CRC CR register word input bit-reversal configuration.
#define ODX_STM32_CRC_CR_REV_IN_WORD 0x00000060U
/// @brief STM32 CRC CR register output bit-reversal bit.
#define ODX_STM32_CRC_CR_REV_OUT 0x00000080U
/// @brief Normal (unreflected) Castagnoli CRC-32C polynomial (`0x1EDC6F41`).
#define ODX_STM32_CRC32C_POLY 0x1EDC6F41U
/// @brief Normal (unreflected) Koopman CRC-8K/3 polynomial (`0x4D` / `0xA6`).
#define ODX_STM32_CRC8_FAST_POLY 0x0000004DU
/// @brief Normal (unreflected) Koopman CRC-16F/4.2 polynomial (`0xA2EB` / `0xD175`).
#define ODX_STM32_CRC16_K4_POLY 0x0000A2EBU
/// @brief Normal (unreflected) Koopman CRC-32K/6.2 polynomial (`0x32583499` / `0x992C1A4C`).
#define ODX_STM32_CRC32_K6_POLY 0x32583499U

/** @brief Memory-mapped register layout of the STM32 programmable CRCv2 peripheral. */
typedef struct {
    volatile uint32_t DR;        /**< 0x00: Data input/output register. */
    volatile uint32_t IDR;       /**< 0x04: General-purpose 32-bit scratch register. */
    volatile uint32_t CR;        /**< 0x08: Control register (`RESET`, `POLYSIZE`, bit-reversal). */
    volatile uint32_t RESERVED0; /**< 0x0C: Hardware register gap padding. */
    volatile uint32_t INIT;      /**< 0x10: Programmable initial CRC seed register. */
    volatile uint32_t POL;       /**< 0x14: Programmable polynomial register. */
} odx_stm32_crc_regs_t;

ODX_STATIC_ASSERT(sizeof(odx_stm32_crc_regs_t) == 24U, "STM32 CRCv2 register block must be 24 B");
ODX_STATIC_ASSERT(offsetof(odx_stm32_crc_regs_t, DR) == 0x00U, "Bad CRCV2 DR offset");
ODX_STATIC_ASSERT(offsetof(odx_stm32_crc_regs_t, IDR) == 0x04U, "Bad CRCV2 IDR offset");
ODX_STATIC_ASSERT(offsetof(odx_stm32_crc_regs_t, CR) == 0x08U, "Bad CRCV2 CR offset");
ODX_STATIC_ASSERT(offsetof(odx_stm32_crc_regs_t, RESERVED0) == 0x0CU, "Bad CRCV2 RESERVED0 offset");
ODX_STATIC_ASSERT(offsetof(odx_stm32_crc_regs_t, INIT) == 0x10U, "Bad CRCV2 INIT offset");
ODX_STATIC_ASSERT(offsetof(odx_stm32_crc_regs_t, POL) == 0x14U, "Bad CRCV2 POL offset");

/** @brief Bit-accurate software RTL register model supporting 8/16/32-bit POLYSIZE when `regs ==
 * NULL`. */
typedef struct {
    odx_stm32_crc_regs_t regs; /**< Emulated peripheral register mirror. */
    uint32_t shift_reg;        /**< Internal reflected/shifted CRC accumulator state. */
} odx_stm32_crc_sim_t;

/** @brief Stateful STM32 CRCv2 adapter context supporting re-entrancy fallback and optional locking
 * hooks. */
typedef struct {
    odx_stm32_crc_regs_t *regs;       /**< MMIO peripheral base pointer, or `NULL` for built-in RTL simulator. */
    odx_stm32_crc_sim_t sim;          /**< Software register-level simulator state. */
    bool (*try_lock)(void *user_ctx); /**< Optional non-blocking hardware lock acquisition hook. */
    void (*unlock)(void *user_ctx);   /**< Optional hardware lock release hook. */
    void (*sim_hook)(void *user_ctx,
                     uint32_t word_idx); /**< Optional test callback invoked per simulated word write. */
    void *user_ctx;                      /**< Opaque caller context passed to hooks. */
    volatile uint32_t busy;              /**< Atomic/ISR re-entrancy guard counter. */
    uint32_t sw_fallbacks;               /**< Count of calls routed to software fallback while hardware was busy. */
    uint32_t hw_calls;                   /**< Count of calls executed via hardware MMIO / RTL path. */
} odx_stm32_crc_ctx_t;

/** @brief Initialize `ctx` bound either to hardware MMIO block `real_mmio` or simulator when NULL.
 */
void odx_stm32_crc_init(odx_stm32_crc_ctx_t *ctx, odx_stm32_crc_regs_t *real_mmio);
/** @brief Bind default adapter context used by global `odx_stm32_crc` and `odx_crc32c_stm32` calls.
 */
void odx_crc32c_stm32_bind_default(odx_stm32_crc_ctx_t *ctx);
/** @brief Return the currently bound default STM32 CRC adapter context, or NULL. */
odx_stm32_crc_ctx_t *odx_crc32c_stm32_get_default(void);

/** @brief Update running CRC state for any `profile` using `ctx` (8/16/32-bit POLYSIZE), falling
 * back safely on contention. */
uint32_t odx_stm32_crc_update(odx_stm32_crc_ctx_t *ctx, odx_crc_profile_t profile, uint32_t crc, const void *data,
                              size_t len);
/** @brief Compute finalized CRC over `data` for `profile` using the bound default STM32 context
 * (`io.crc` compatible). */
uint32_t odx_stm32_crc(odx_crc_profile_t profile, const void *data, size_t len);

/** @brief Update running Castagnoli CRC-32C using `ctx`, falling back safely to software on
 * contention. */
uint32_t odx_crc32c_stm32_update(odx_stm32_crc_ctx_t *ctx, uint32_t crc, const void *data, size_t len);
/** @brief Compute finalized Castagnoli CRC-32C over `data` using the bound default STM32 context.
 */
uint32_t odx_crc32c_stm32(const void *data, size_t len);
/** @brief Return number of completed hardware/simulator CRC invocations on `ctx`. */
uint32_t odx_stm32_crc_hw_calls(const odx_stm32_crc_ctx_t *ctx);
/** @brief Return number of software fallback executions triggered by concurrent contention on
 * `ctx`. */
uint32_t odx_stm32_crc_sw_fallbacks(const odx_stm32_crc_ctx_t *ctx);

#ifdef __cplusplus
}
#endif

#endif /* ODX_CRC_STM32_H */
