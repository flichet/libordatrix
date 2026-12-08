/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_crc.h
 * @brief Generalized wire CRC profiles (CRC-8-Fast, CRC-16-K4, Castagnoli CRC-32C, CRC-32-K6).
 */
#ifndef ODX_CRC_H
#define ODX_CRC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ordatrix/odx_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Castagnoli CRC-32C (polynomial 0x1EDC6F41, reflected 0x82F63B78).
   Define ODX_CRC32C_SMALL_TABLE=1 to replace the 1 KiB lookup table
   with the compact 64-byte nibble lookup table. */

/** @brief Return the initial CRC-32C running state (`0xFFFFFFFF`). */
uint32_t odx_crc32c_init(void);
/**
 * @brief Feed bytes into an active Castagnoli CRC-32C state.
 * @param crc Current CRC-32C accumulator value.
 * @param data Pointer to input byte buffer.
 * @param len Number of bytes in `data`.
 * @return Updated CRC-32C accumulator.
 */
uint32_t odx_crc32c_update(uint32_t crc, const void *data, size_t len);
/** @brief Finalize an active CRC-32C accumulator (bitwise XOR with `0xFFFFFFFF`). */
uint32_t odx_crc32c_finalize(uint32_t crc);
/**
 * @brief Compute full Castagnoli CRC-32C over a contiguous buffer.
 * @param data Pointer to input bytes (may be NULL when `len == 0`).
 * @param len Buffer length in bytes.
 * @return Finalized 32-bit CRC-32C checksum.
 */
uint32_t odx_crc32c(const void *data, size_t len);

/* Compact 64-byte nibble lookup table implementation for Castagnoli CRC-32C. */
/** @brief Update CRC-32C using the compact 64-byte nibble lookup table. */
uint32_t odx_crc32c_nibble_update(uint32_t crc, const void *data, size_t len);
/** @brief Compute full CRC-32C using the compact 64-byte nibble lookup table. */
uint32_t odx_crc32c_nibble(const void *data, size_t len);

/* ODX_CRC8_FAST: Koopman 0xA6 (explicit 0x14D, reflected 0xB2, init/xor 0xFF), HD=2 <= 4096 B, HD=3
 * <= 31 B. */
/** @brief Return initial CRC-8-Fast state (`0xFF`). */
uint8_t odx_crc8_fast_init(void);
/** @brief Feed bytes into an active CRC-8-Fast state. */
uint8_t odx_crc8_fast_update(uint8_t crc, const void *data, size_t len);
/** @brief Finalize CRC-8-Fast state (`crc ^ 0xFF`). */
uint8_t odx_crc8_fast_finalize(uint8_t crc);
/** @brief Compute full 8-bit CRC-8-Fast checksum over `data`. */
uint8_t odx_crc8_fast(const void *data, size_t len);

/* ODX_CRC16_K4: Koopman 0xD175 (explicit 0x1A2EB, reflected 0xD745, init/xor 0xFFFF), HD=4 <= 4095
 * B. */
/** @brief Return initial CRC-16-K4 state (`0xFFFF`). */
uint16_t odx_crc16_k4_init(void);
/** @brief Feed bytes into an active CRC-16-K4 state. */
uint16_t odx_crc16_k4_update(uint16_t crc, const void *data, size_t len);
/** @brief Finalize CRC-16-K4 state (`crc ^ 0xFFFF`). */
uint16_t odx_crc16_k4_finalize(uint16_t crc);
/** @brief Compute full 16-bit CRC-16-K4 checksum over `data`. */
uint16_t odx_crc16_k4(const void *data, size_t len);

/* ODX_CRC32_K6: Koopman 0x992C1A4C (explicit 0x132583499, reflected 0x992C1A4C, init/xor
 * 0xFFFFFFFF), HD=6 <= 4096 B. */
/** @brief Return initial CRC-32-K6 state (`0xFFFFFFFF`). */
uint32_t odx_crc32_k6_init(void);
/** @brief Feed bytes into an active CRC-32-K6 state. */
uint32_t odx_crc32_k6_update(uint32_t crc, const void *data, size_t len);
/** @brief Finalize CRC-32-K6 state (`crc ^ 0xFFFFFFFF`). */
uint32_t odx_crc32_k6_finalize(uint32_t crc);
/** @brief Compute full 32-bit CRC-32-K6 checksum over `data`. */
uint32_t odx_crc32_k6(const void *data, size_t len);

/** @brief Compute software CRC value (zero-extended to `uint32_t`) for any `odx_crc_profile_t`. */
uint32_t odx_crc_compute(odx_crc_profile_t profile, const void *data, size_t len);
/** @brief Compute finalized checksum for `profile` across two contiguous spans (`seg1` then
 * `seg2`). */
uint32_t odx_crc_compute_2seg(odx_crc_profile_t profile, const void *seg1, size_t len1, const void *seg2, size_t len2);

/** @brief Return trailing wire checksum byte size (1, 2, or 4) for `profile`. */
uint8_t odx_crc_profile_size(odx_crc_profile_t profile);
/** @brief Return maximum safe wire frame size in bytes guaranteed by `profile` Hamming distance. */
uint16_t odx_crc_profile_max_frame(odx_crc_profile_t profile, bool strict_hd6);

#ifdef __cplusplus
}
#endif

#endif /* ODX_CRC_H */
