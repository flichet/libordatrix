/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/ordatrix.h"
#include "unity.h"

#include <float.h>
#include <limits.h>
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static void test_crc32c_vectors(void) {
    const uint8_t vec_123456789[] = "123456789";
    TEST_ASSERT_EQUAL_HEX32(0xE3069283U, odx_crc32c(vec_123456789, 9U));
    TEST_ASSERT_EQUAL_HEX32(0x00000000U, odx_crc32c(NULL, 0U));
    TEST_ASSERT_EQUAL_HEX32(0x00000000U, odx_crc32c(vec_123456789, 0U));

    uint8_t zeros[32];
    memset(zeros, 0x00, sizeof(zeros));
    TEST_ASSERT_EQUAL_HEX32(0x8A9136AAU, odx_crc32c(zeros, sizeof(zeros)));

    uint8_t ones[32];
    memset(ones, 0xFF, sizeof(ones));
    TEST_ASSERT_EQUAL_HEX32(0x62A8AB43U, odx_crc32c(ones, sizeof(ones)));

    uint8_t seq[32];
    for (uint8_t i = 0U; i < 32U; ++i) {
        seq[i] = i;
    }
    TEST_ASSERT_EQUAL_HEX32(0x46DD794EU, odx_crc32c(seq, sizeof(seq)));
}

static void test_crc32c_incremental_splits(void) {
    const uint8_t payload[] = "123456789";
    for (size_t split = 0U; split <= 9U; ++split) {
        uint32_t crc = odx_crc32c_init();
        crc = odx_crc32c_update(crc, payload, split);
        crc = odx_crc32c_update(crc, payload + split, 9U - split);
        crc = odx_crc32c_finalize(crc);
        TEST_ASSERT_EQUAL_HEX32(0xE3069283U, crc);
    }

    uint32_t bytewise = odx_crc32c_init();
    for (size_t i = 0U; i < 9U; ++i) {
        bytewise = odx_crc32c_update(bytewise, &payload[i], 1U);
    }
    TEST_ASSERT_EQUAL_HEX32(0xE3069283U, odx_crc32c_finalize(bytewise));
}

static void test_endian_unaligned_integers(void) {
    uint8_t buf[32];
    static const size_t offsets[] = {1U, 3U, 5U};

    for (size_t i = 0U; i < sizeof(offsets) / sizeof(offsets[0]); ++i) {
        size_t off = offsets[i];
        memset(buf, 0xAA, sizeof(buf));

        odx_le_write_u16(&buf[off], 0x1234U);
        TEST_ASSERT_EQUAL_UINT8(0x34U, buf[off]);
        TEST_ASSERT_EQUAL_UINT8(0x12U, buf[off + 1U]);
        TEST_ASSERT_EQUAL_UINT16(0x1234U, odx_le_read_u16(&buf[off]));

        odx_be_write_u16(&buf[off], 0x1234U);
        TEST_ASSERT_EQUAL_UINT8(0x12U, buf[off]);
        TEST_ASSERT_EQUAL_UINT8(0x34U, buf[off + 1U]);
        TEST_ASSERT_EQUAL_UINT16(0x1234U, odx_be_read_u16(&buf[off]));

        odx_le_write_u32(&buf[off], 0x12345678U);
        TEST_ASSERT_EQUAL_UINT8(0x78U, buf[off]);
        TEST_ASSERT_EQUAL_UINT8(0x12U, buf[off + 3U]);
        TEST_ASSERT_EQUAL_HEX32(0x12345678U, odx_le_read_u32(&buf[off]));

        odx_be_write_u32(&buf[off], 0x12345678U);
        TEST_ASSERT_EQUAL_UINT8(0x12U, buf[off]);
        TEST_ASSERT_EQUAL_UINT8(0x78U, buf[off + 3U]);
        TEST_ASSERT_EQUAL_HEX32(0x12345678U, odx_be_read_u32(&buf[off]));

        odx_le_write_u64(&buf[off], 0x0123456789ABCDEFULL);
        TEST_ASSERT_EQUAL_UINT8(0xEFU, buf[off]);
        TEST_ASSERT_EQUAL_UINT8(0x01U, buf[off + 7U]);
        TEST_ASSERT_EQUAL_HEX64(0x0123456789ABCDEFULL, odx_le_read_u64(&buf[off]));

        odx_be_write_u64(&buf[off], 0x0123456789ABCDEFULL);
        TEST_ASSERT_EQUAL_UINT8(0x01U, buf[off]);
        TEST_ASSERT_EQUAL_UINT8(0xEFU, buf[off + 7U]);
        TEST_ASSERT_EQUAL_HEX64(0x0123456789ABCDEFULL, odx_be_read_u64(&buf[off]));

        odx_le_write_i16(&buf[off], INT16_MIN);
        TEST_ASSERT_EQUAL_INT16(INT16_MIN, odx_le_read_i16(&buf[off]));
        odx_be_write_i16(&buf[off], -12345);
        TEST_ASSERT_EQUAL_INT16(-12345, odx_be_read_i16(&buf[off]));

        odx_le_write_i32(&buf[off], INT32_MIN);
        TEST_ASSERT_EQUAL_INT32(INT32_MIN, odx_le_read_i32(&buf[off]));
        odx_be_write_i32(&buf[off], -987654321);
        TEST_ASSERT_EQUAL_INT32(-987654321, odx_be_read_i32(&buf[off]));

        odx_le_write_i64(&buf[off], INT64_MIN);
        TEST_ASSERT_EQUAL_INT64(INT64_MIN, odx_le_read_i64(&buf[off]));
        odx_be_write_i64(&buf[off], INT64_MAX);
        TEST_ASSERT_EQUAL_INT64(INT64_MAX, odx_be_read_i64(&buf[off]));
    }
}

static void test_ieee754_finite_guard(void) {
    uint8_t buf[16];
    float f_out = 42.0F;
    double d_out = 84.0;

    static const uint32_t bad_f32_bits[] = {0x7FC00000U, 0x7F800001U, 0xFFC00000U, 0x7F800000U, 0xFF800000U};
    for (size_t i = 0U; i < sizeof(bad_f32_bits) / sizeof(bad_f32_bits[0]); ++i) {
        float bad_f = 0.0F;
        memcpy(&bad_f, &bad_f32_bits[i], sizeof(bad_f));
        TEST_ASSERT_FALSE(odx_is_finite_f32(bad_f));
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_f32_le_write(&buf[1], bad_f));
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_f32_be_write(&buf[3], bad_f));

        odx_le_write_u32(&buf[1], bad_f32_bits[i]);
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_f32_le_read(&buf[1], &f_out));
        TEST_ASSERT_EQUAL_FLOAT(42.0F, f_out);

        odx_be_write_u32(&buf[3], bad_f32_bits[i]);
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_f32_be_read(&buf[3], &f_out));
        TEST_ASSERT_EQUAL_FLOAT(42.0F, f_out);
    }

    static const uint64_t bad_f64_bits[] = {0x7FF8000000000000ULL, 0x7FF0000000000001ULL, 0xFFF8000000000000ULL,
                                            0x7FF0000000000000ULL, 0xFFF0000000000000ULL};
    for (size_t i = 0U; i < sizeof(bad_f64_bits) / sizeof(bad_f64_bits[0]); ++i) {
        double bad_d = 0.0;
        memcpy(&bad_d, &bad_f64_bits[i], sizeof(bad_d));
        TEST_ASSERT_FALSE(odx_is_finite_f64(bad_d));
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_f64_le_write(&buf[1], bad_d));
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_f64_be_write(&buf[3], bad_d));

        odx_le_write_u64(&buf[1], bad_f64_bits[i]);
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_f64_le_read(&buf[1], &d_out));
        TEST_ASSERT_EQUAL_DOUBLE(84.0, d_out);

        odx_be_write_u64(&buf[3], bad_f64_bits[i]);
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_f64_be_read(&buf[3], &d_out));
        TEST_ASSERT_EQUAL_DOUBLE(84.0, d_out);
    }

    static const uint32_t ok_f32_bits[] = {0x00000000U, 0x80000000U, 0x00000001U,
                                           0x3F800000U, 0xBF800000U, 0x7F7FFFFFU};
    for (size_t i = 0U; i < sizeof(ok_f32_bits) / sizeof(ok_f32_bits[0]); ++i) {
        float val = 0.0F;
        float out_le = 0.0F;
        float out_be = 0.0F;
        memcpy(&val, &ok_f32_bits[i], sizeof(val));
        TEST_ASSERT_TRUE(odx_is_finite_f32(val));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_f32_le_write(&buf[1], val));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_f32_le_read(&buf[1], &out_le));
        TEST_ASSERT_EQUAL_MEMORY(&val, &out_le, sizeof(val));

        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_f32_be_write(&buf[3], val));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_f32_be_read(&buf[3], &out_be));
        TEST_ASSERT_EQUAL_MEMORY(&val, &out_be, sizeof(val));
    }

    static const uint64_t ok_f64_bits[] = {0x0000000000000000ULL, 0x8000000000000000ULL, 0x0000000000000001ULL,
                                           0x400921FB54442D18ULL, 0xC00921FB54442D18ULL, 0x7FEFFFFFFFFFFFFFULL};
    for (size_t i = 0U; i < sizeof(ok_f64_bits) / sizeof(ok_f64_bits[0]); ++i) {
        double val = 0.0;
        double out_le = 0.0;
        double out_be = 0.0;
        memcpy(&val, &ok_f64_bits[i], sizeof(val));
        TEST_ASSERT_TRUE(odx_is_finite_f64(val));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_f64_le_write(&buf[1], val));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_f64_le_read(&buf[1], &out_le));
        TEST_ASSERT_EQUAL_MEMORY(&val, &out_le, sizeof(val));

        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_f64_be_write(&buf[3], val));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_f64_be_read(&buf[3], &out_be));
        TEST_ASSERT_EQUAL_MEMORY(&val, &out_be, sizeof(val));
    }

    TEST_ASSERT_TRUE(odx_is_finite_f32(FLT_MAX));
    TEST_ASSERT_TRUE(odx_is_finite_f64(DBL_MAX));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_f32_le_read(NULL, &f_out));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_f64_le_write(NULL, 1.0));
}

static void test_msg_type_helpers(void) {
    TEST_ASSERT_TRUE(odx_msg_type_is_dgram(ODX_MSG_TELEMETRY_BATCH));
    TEST_ASSERT_TRUE(odx_msg_type_is_dgram(ODX_MSG_TELEMETRY_FRAG));
    TEST_ASSERT_FALSE(odx_msg_type_is_dgram(ODX_MSG_HEARTBEAT));
    TEST_ASSERT_TRUE(odx_msg_type_is_session(ODX_MSG_HEARTBEAT));
    TEST_ASSERT_TRUE(odx_msg_type_is_session(ODX_MSG_CMD_COMMIT));
    TEST_ASSERT_TRUE(odx_msg_type_is_session(ODX_MSG_BLOB_FINISH));
    TEST_ASSERT_FALSE(odx_msg_type_is_session(ODX_MSG_TELEMETRY_BATCH));
    TEST_ASSERT_FALSE(odx_msg_type_is_valid(0xFFU));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_crc32c_vectors);
    RUN_TEST(test_crc32c_incremental_splits);
    RUN_TEST(test_endian_unaligned_integers);
    RUN_TEST(test_ieee754_finite_guard);
    RUN_TEST(test_msg_type_helpers);
    return UNITY_END();
}
