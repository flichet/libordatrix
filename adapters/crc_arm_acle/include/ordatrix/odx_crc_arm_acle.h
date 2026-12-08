/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_crc_arm_acle.h
 * @brief Optional ARMv8-A/R ACLE hardware CRC-32C accelerator compatible with `io.crc`.
 */
#ifndef ODX_CRC_ARM_ACLE_H
#define ODX_CRC_ARM_ACLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ordatrix/odx_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Return true when hardware ARMv8 CRC instructions are enabled at compile time. */
bool odx_crc32c_arm_acle_hw_available(void);
/** @brief Update running Castagnoli CRC-32C using ARMv8 ACLE intrinsics or software fallback. */
uint32_t odx_crc32c_arm_acle_update(uint32_t crc, const void *data, size_t len);
/** @brief Compute finalized Castagnoli CRC-32C over `data` using ARMv8 ACLE intrinsics. */
uint32_t odx_crc32c_arm_acle(const void *data, size_t len);
/** @brief Multi-profile `odx_crc_fn_t` bridge using ARMv8 hardware for `ODX_CRC32C` and software
 * Koopman tables otherwise. */
uint32_t odx_arm_acle_crc(odx_crc_profile_t profile, const void *data, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* ODX_CRC_ARM_ACLE_H */
