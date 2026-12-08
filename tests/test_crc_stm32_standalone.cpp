/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_crc_stm32.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>

namespace {

TEST(CrcStm32StandaloneCpp, CompilesFirstAndCountsAtomicStats) {
    const std::array<uint8_t, 9> vec{'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    odx::Stm32CrcAdapter adapter;

    EXPECT_EQ(adapter.compute(vec), 0xE3069283U);
    EXPECT_EQ(adapter.hw_calls(), 1U);
    EXPECT_EQ(adapter.sw_fallbacks(), 0U);

    adapter.bind_default();
    EXPECT_EQ(odx::stm32_crc32c(vec), 0xE3069283U);
    EXPECT_EQ(odx::crc32c_stm32(vec), 0xE3069283U);
    EXPECT_EQ(odx::stm32_crc(odx::CrcProfile::Crc8Fast, vec), 0xD8U);
    EXPECT_EQ(odx::stm32_crc(odx::CrcProfile::Crc16K4, vec), 0x4E4CU);
    EXPECT_EQ(odx::stm32_crc(odx::CrcProfile::Crc32K6, vec), 0xEEB754CCU);
    EXPECT_EQ(adapter.compute(odx::CrcProfile::Crc32c, vec), 0xE3069283U);
    const auto *cadapter = &adapter;
    EXPECT_EQ(cadapter->raw(), adapter.raw());
    EXPECT_EQ(adapter.hw_calls(), 7U);
    adapter.unbind_default();
}

} /* namespace */
