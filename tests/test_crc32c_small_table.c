/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_crc.h"
#include "unity.h"

#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static uint32_t ref_crc32c_bitwise(const void *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFU;
    const uint8_t *p = (const uint8_t *)data;
    for (size_t i = 0U; i < len; ++i) {
        crc ^= (uint32_t)p[i];
        for (int b = 0; b < 8; ++b) {
            uint32_t mask = 0U - (crc & 1U);
            crc = (crc >> 1U) ^ (0x82F63B78U & mask);
        }
    }
    return crc ^ 0xFFFFFFFFU;
}

static void test_small_table_rfc3720_and_random(void) {
    static const char kStd[] = "123456789";
    TEST_ASSERT_EQUAL_HEX32(0xE3069283U, odx_crc32c(kStd, 9U));
    TEST_ASSERT_EQUAL_HEX32(0xE3069283U, odx_crc32c_nibble(kStd, 9U));

    uint8_t zeros[32];
    uint8_t ones[32];
    uint8_t inc32[32];
    memset(zeros, 0x00, sizeof(zeros));
    memset(ones, 0xFF, sizeof(ones));
    for (size_t i = 0U; i < 32U; ++i) {
        inc32[i] = (uint8_t)i;
    }

    TEST_ASSERT_EQUAL_HEX32(0x8A9136AAU, odx_crc32c(zeros, sizeof(zeros)));
    TEST_ASSERT_EQUAL_HEX32(0x62A8AB43U, odx_crc32c(ones, sizeof(ones)));
    TEST_ASSERT_EQUAL_HEX32(0x46DD794EU, odx_crc32c(inc32, sizeof(inc32)));

    uint32_t c0 = odx_crc32c_init();
    TEST_ASSERT_EQUAL_HEX32(c0, odx_crc32c_update(c0, NULL, 3U));
    TEST_ASSERT_EQUAL_HEX32(c0, odx_crc32c_update(c0, inc32, 0U));
    TEST_ASSERT_EQUAL_HEX32(0U, odx_crc32c(NULL, 0U));

    uint32_t c = odx_crc32c_update(c0, kStd, 5U);
    c = odx_crc32c_update(c, kStd + 5U, 4U);
    TEST_ASSERT_EQUAL_HEX32(0xE3069283U, odx_crc32c_finalize(c));

    static uint8_t buf[512];
    uint32_t rng = 0x55AA1234U;
    for (size_t i = 0U; i < sizeof(buf); ++i) {
        rng = rng * 1664525U + 1013904223U;
        buf[i] = (uint8_t)(rng >> 24U);
    }
    const size_t lens[] = {1U, 2U, 7U, 19U, 64U, 127U, 256U, 512U};
    for (size_t i = 0U; i < sizeof(lens) / sizeof(lens[0]); ++i) {
        size_t n = lens[i];
        TEST_ASSERT_EQUAL_HEX32(ref_crc32c_bitwise(buf, n), odx_crc32c(buf, n));
    }
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_small_table_rfc3720_and_random);
    return UNITY_END();
}
