/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_crc_stm32.hpp
 * @brief RAII C++20 wrapper for STM32 programmable CRCv2 hardware offload.
 */
#ifndef ODX_CRC_STM32_HPP
#define ODX_CRC_STM32_HPP

#include <cstdint>
#include <span>

#include "ordatrix/detail/odx_cpp_core.hpp"
#include "ordatrix/odx_crc_stm32.h"

namespace odx {

/** @brief RAII manager wrapping `odx_stm32_crc_ctx_t` with automatic default-binding cleanup. */
class Stm32CrcAdapter {
public:
    /** @brief Initialize adapter over hardware `real_mmio` pointer or built-in RTL simulator when
     * NULL. */
    explicit Stm32CrcAdapter(odx_stm32_crc_regs_t *real_mmio = nullptr) noexcept {
        odx_stm32_crc_init(&ctx_, real_mmio);
    }

    Stm32CrcAdapter(const Stm32CrcAdapter &) = delete;
    Stm32CrcAdapter &operator=(const Stm32CrcAdapter &) = delete;

    ~Stm32CrcAdapter() { unbind_default(); }

    /** @brief Register this adapter context as the global default for `odx_stm32_crc`. */
    void bind_default() noexcept { odx_crc32c_stm32_bind_default(&ctx_); }

    /** @brief Clear global default pointer if it currently points to this instance. */
    void unbind_default() noexcept {
        if (odx_crc32c_stm32_get_default() == &ctx_) { odx_crc32c_stm32_bind_default(nullptr); }
    }

    /** @brief Update running CRC-32C accumulator over byte span `data`. */
    uint32_t update(uint32_t crc, std::span<const uint8_t> data) noexcept {
        return odx_crc32c_stm32_update(&ctx_, crc, data.data(), data.size());
    }

    /** @brief Compute finalized CRC-32C checksum over span `data`. */
    uint32_t compute(std::span<const uint8_t> data) noexcept {
        return odx_crc32c_finalize(odx_crc32c_stm32_update(&ctx_, odx_crc32c_init(), data.data(), data.size()));
    }

    /** @brief Compute finalized checksum for any `odx_crc_profile_t` over span `data`. */
    uint32_t compute(odx_crc_profile_t profile, std::span<const uint8_t> data) noexcept {
        switch (profile) {
        case ODX_CRC8_FAST:
            return static_cast<uint32_t>(odx_crc8_fast_finalize(static_cast<uint8_t>(
                odx_stm32_crc_update(&ctx_, ODX_CRC8_FAST, odx_crc8_fast_init(), data.data(), data.size()))));
        case ODX_CRC16_K4:
            return static_cast<uint32_t>(odx_crc16_k4_finalize(static_cast<uint16_t>(
                odx_stm32_crc_update(&ctx_, ODX_CRC16_K4, odx_crc16_k4_init(), data.data(), data.size()))));
        case ODX_CRC32C:
            return odx_crc32c_finalize(
                odx_stm32_crc_update(&ctx_, ODX_CRC32C, odx_crc32c_init(), data.data(), data.size()));
        case ODX_CRC32_K6:
            return odx_crc32_k6_finalize(
                odx_stm32_crc_update(&ctx_, ODX_CRC32_K6, odx_crc32_k6_init(), data.data(), data.size()));
        default:
            return 0U;
        }
    }

    /** @brief Compute finalized checksum for strongly-typed `CrcProfile` over span `data`. */
    uint32_t compute(CrcProfile profile, std::span<const uint8_t> data) noexcept {
        return compute(static_cast<odx_crc_profile_t>(profile), data);
    }

    /** @brief Return completed hardware/simulator execution count. */
    uint32_t hw_calls() const noexcept { return odx_stm32_crc_hw_calls(&ctx_); }
    /** @brief Return software fallback invocation count caused by re-entrancy contention. */
    uint32_t sw_fallbacks() const noexcept { return odx_stm32_crc_sw_fallbacks(&ctx_); }
    /** @brief Return mutable pointer to underlying `odx_stm32_crc_ctx_t`. */
    odx_stm32_crc_ctx_t *raw() noexcept { return &ctx_; }
    /** @brief Return const pointer to underlying `odx_stm32_crc_ctx_t`. */
    const odx_stm32_crc_ctx_t *raw() const noexcept { return &ctx_; }

private:
    odx_stm32_crc_ctx_t ctx_{};
};

/** @brief Compute finalized checksum for `profile` over `data` using the active default STM32
 * context. */
inline uint32_t stm32_crc(odx_crc_profile_t profile, std::span<const uint8_t> data) noexcept {
    return odx_stm32_crc(profile, data.data(), data.size());
}

/** @brief Compute finalized checksum for `profile` over `data` using the active default STM32
 * context. */
inline uint32_t stm32_crc(CrcProfile profile, std::span<const uint8_t> data) noexcept {
    return odx_stm32_crc(static_cast<odx_crc_profile_t>(profile), data.data(), data.size());
}

/** @brief Compute finalized CRC-32C checksum over `data` using the active default STM32 context. */
inline uint32_t stm32_crc32c(std::span<const uint8_t> data) noexcept {
    return odx_crc32c_stm32(data.data(), data.size());
}

/** @brief Compute finalized CRC-32C checksum over `data` (C API name mirror). */
inline uint32_t crc32c_stm32(std::span<const uint8_t> data) noexcept { return stm32_crc32c(data); }

} /* namespace odx */

#endif /* ODX_CRC_STM32_HPP */
