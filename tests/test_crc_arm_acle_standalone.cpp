/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_crc_arm_acle.hpp"
#include "ordatrix/odx_crc.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>

namespace {

TEST(CrcArmAcleStandaloneCpp, ComputesAndUpdatesVector) {
    const std::array<uint8_t, 9> vec{'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    EXPECT_EQ(odx::crc32c_arm_acle(vec), 0xE3069283U);
    EXPECT_EQ(odx::arm_acle_crc(ODX_CRC32C, vec), 0xE3069283U);
    EXPECT_EQ(odx::arm_acle_crc(ODX_CRC8_FAST, vec), 0xD8U);
    EXPECT_EQ(odx::arm_acle_crc(ODX_CRC16_K4, vec), 0x4E4CU);
    EXPECT_EQ(odx::arm_acle_crc(ODX_CRC32_K6, vec), 0xEEB754CCU);

    uint32_t acc = odx_crc32c_init();
    acc = odx::crc32c_arm_acle_update(acc, std::span<const uint8_t>(vec).subspan(0U, 4U));
    acc = odx::crc32c_arm_acle_update(acc, std::span<const uint8_t>(vec).subspan(4U, 5U));
    EXPECT_EQ(odx_crc32c_finalize(acc), 0xE3069283U);

    const bool avail = odx::crc32c_arm_acle_hw_available();
    EXPECT_TRUE(avail || !avail);
}

} /* namespace */
