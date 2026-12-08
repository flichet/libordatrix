/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_crc_arm_acle.hpp
 * @brief C++20 span wrappers for ARMv8 ACLE hardware-accelerated CRC-32C computation.
 */
#ifndef ODX_CRC_ARM_ACLE_HPP
#define ODX_CRC_ARM_ACLE_HPP

#include <cstdint>
#include <span>

#include "ordatrix/detail/odx_cpp_core.hpp"
#include "ordatrix/odx_crc_arm_acle.h"

namespace odx {

/** @brief Return true when ARMv8 CRC hardware instructions are compiled in. */
inline bool crc32c_arm_acle_hw_available() noexcept { return odx_crc32c_arm_acle_hw_available(); }

/** @brief Update running CRC-32C accumulator over span `data`. */
inline uint32_t crc32c_arm_acle_update(uint32_t crc, std::span<const uint8_t> data) noexcept {
    return odx_crc32c_arm_acle_update(crc, data.data(), data.size());
}

/** @brief Compute finalized CRC-32C checksum over span `data`. */
inline uint32_t crc32c_arm_acle(std::span<const uint8_t> data) noexcept {
    return odx_crc32c_arm_acle(data.data(), data.size());
}

/** @brief Compute finalized checksum for `profile` using ARMv8 ACLE when `ODX_CRC32C` or software
 * fallback otherwise. */
inline uint32_t arm_acle_crc(odx_crc_profile_t profile, std::span<const uint8_t> data) noexcept {
    return odx_arm_acle_crc(profile, data.data(), data.size());
}

/** @brief Compute finalized checksum for strongly-typed `CrcProfile` over span `data`. */
inline uint32_t arm_acle_crc(CrcProfile profile, std::span<const uint8_t> data) noexcept {
    return odx_arm_acle_crc(static_cast<odx_crc_profile_t>(profile), data.data(), data.size());
}

} /* namespace odx */

#endif /* ODX_CRC_ARM_ACLE_HPP */
