/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/ordatrix.h"
#include "unity.h"

#include <limits.h>
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static void test_cbor_integers_and_boundaries(void) {
    uint8_t buf[256];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, buf, sizeof(buf));

    static const uint64_t uvals[] = {0ULL,   1ULL,     23ULL,    24ULL,         255ULL,
                                     256ULL, 65535ULL, 65536ULL, 0xFFFFFFFFULL, UINT64_MAX};
    static const int64_t ivals[] = {0, -1, -24, -25, -256, -257, -65536, -65537, INT32_MIN, INT64_MIN, INT64_MAX};

    size_t total = (sizeof(uvals) / sizeof(uvals[0])) + (sizeof(ivals) / sizeof(ivals[0]));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_array(&enc, total));
    for (size_t i = 0U; i < sizeof(uvals) / sizeof(uvals[0]); ++i) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_uint(&enc, uvals[i]));
    }
    for (size_t i = 0U; i < sizeof(ivals) / sizeof(ivals[0]); ++i) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_int(&enc, ivals[i]));
    }

    size_t len = odx_cbor_enc_size(&enc);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_validate(buf, len));

    odx_cbor_dec_t dec;
    odx_cbor_dec_init(&dec, buf, len);
    size_t count = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_dec_get_array(&dec, &count));
    TEST_ASSERT_EQUAL_UINT64((uint64_t)total, (uint64_t)count);

    for (size_t i = 0U; i < sizeof(uvals) / sizeof(uvals[0]); ++i) {
        uint64_t u = 0ULL;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_dec_get_uint(&dec, &u));
        TEST_ASSERT_EQUAL_UINT64(uvals[i], u);
    }
    for (size_t i = 0U; i < sizeof(ivals) / sizeof(ivals[0]); ++i) {
        int64_t s = 0;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_dec_get_int(&dec, &s));
        TEST_ASSERT_EQUAL_INT64(ivals[i], s);
    }
    TEST_ASSERT_EQUAL_UINT64(0ULL, (uint64_t)odx_cbor_dec_remaining(&dec));
}

static void test_cbor_map_strings_bool_null_floats(void) {
    uint8_t buf[512];
    const uint8_t raw_blob[4] = {0xDE, 0xAD, 0xBE, 0xEF};
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, buf, sizeof(buf));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_map(&enc, 6U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_cstr(&enc, "b"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_bool(&enc, true));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_cstr(&enc, "n"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_null(&enc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_cstr(&enc, "bin"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_bytes(&enc, raw_blob, sizeof(raw_blob)));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_cstr(&enc, "f32"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_f32(&enc, -12.5F));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_cstr(&enc, "f64"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_f64(&enc, 3.141592653589793));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_cstr(&enc, "arr"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_array(&enc, 2U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_uint(&enc, 7U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_bool(&enc, false));

    size_t len = odx_cbor_enc_size(&enc);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_validate(buf, len));

    odx_cbor_dec_t dec;
    odx_cbor_dec_init(&dec, buf, len);
    size_t pairs = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_dec_get_map(&dec, &pairs));
    TEST_ASSERT_EQUAL_UINT64(6ULL, (uint64_t)pairs);

    const char *k = NULL;
    size_t klen = 0U;
    bool bval = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_dec_get_text(&dec, &k, &klen));
    TEST_ASSERT_EQUAL_UINT64(1ULL, (uint64_t)klen);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_dec_get_bool(&dec, &bval));
    TEST_ASSERT_TRUE(bval);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_dec_get_text(&dec, &k, &klen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_dec_get_null(&dec));

    const uint8_t *bptr = NULL;
    size_t blen = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_dec_get_text(&dec, &k, &klen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_dec_get_bytes(&dec, &bptr, &blen));
    TEST_ASSERT_EQUAL_UINT64(4ULL, (uint64_t)blen);
    TEST_ASSERT_EQUAL_MEMORY(raw_blob, bptr, 4U);

    float f32 = 0.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_dec_get_text(&dec, &k, &klen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_dec_get_f32(&dec, &f32));
    TEST_ASSERT_EQUAL_FLOAT(-12.5F, f32);

    double f64 = 0.0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_dec_get_text(&dec, &k, &klen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_dec_get_f64(&dec, &f64));
    TEST_ASSERT_EQUAL_DOUBLE(3.141592653589793, f64);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_dec_get_text(&dec, &k, &klen));
    odx_cbor_type_t tp = ODX_CBOR_TYPE_NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_dec_peek_type(&dec, &tp));
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_CBOR_TYPE_ARRAY, (int32_t)tp);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_dec_skip(&dec));
    TEST_ASSERT_EQUAL_UINT64(0ULL, (uint64_t)odx_cbor_dec_remaining(&dec));
}

static void test_cbor_ieee754_half_single_double_rejection(void) {
    const uint8_t f16_ok[3] = {0xF9U, 0x3EU, 0x00U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_validate(f16_ok, sizeof(f16_ok)));
    odx_cbor_dec_t dec;
    odx_cbor_dec_init(&dec, f16_ok, sizeof(f16_ok));
    float f = 0.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_dec_get_f32(&dec, &f));
    TEST_ASSERT_EQUAL_FLOAT(1.5F, f);

    const uint8_t f16_nan[3] = {0xF9U, 0x7EU, 0x00U};
    const uint8_t f16_pinf[3] = {0xF9U, 0x7CU, 0x00U};
    const uint8_t f16_ninf[3] = {0xF9U, 0xFCU, 0x00U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_cbor_validate(f16_nan, 3U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_cbor_validate(f16_pinf, 3U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_cbor_validate(f16_ninf, 3U));

    const uint8_t nested_f32_nan[8] = {0xA1U, 0x61U, 0x78U, 0xFAU, 0x7FU, 0xC0U, 0x00U, 0x00U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_cbor_validate(nested_f32_nan, sizeof(nested_f32_nan)));

    const uint8_t nested_f64_ninf[10] = {0x81U, 0xFBU, 0xFFU, 0xF0U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_cbor_validate(nested_f64_ninf, sizeof(nested_f64_ninf)));

    uint8_t buf[32];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, buf, sizeof(buf));
    uint32_t nan_bits = 0x7FC00000U;
    float f_nan = 0.0F;
    memcpy(&f_nan, &nan_bits, sizeof(f_nan));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_cbor_enc_f32(&enc, f_nan));

    uint64_t inf_bits = 0x7FF0000000000000ULL;
    double d_inf = 0.0;
    memcpy(&d_inf, &inf_bits, sizeof(d_inf));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_cbor_enc_f64(&enc, d_inf));
}

static void test_cbor_syntax_depth_and_malformed_inputs(void) {
    const uint8_t indef_arr[3] = {0x9FU, 0x01U, 0xFFU};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_SYNTAX, odx_cbor_validate(indef_arr, sizeof(indef_arr)));

    const uint8_t trailing[2] = {0x01U, 0x02U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_SYNTAX, odx_cbor_validate(trailing, sizeof(trailing)));

    const uint8_t depth_ok[9] = {0x81U, 0x81U, 0x81U, 0x81U, 0x81U, 0x81U, 0x81U, 0x81U, 0x01U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_validate(depth_ok, sizeof(depth_ok)));

    const uint8_t depth_bad[10] = {0x81U, 0x81U, 0x81U, 0x81U, 0x81U, 0x81U, 0x81U, 0x81U, 0x81U, 0x01U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_DEPTH, odx_cbor_validate(depth_bad, sizeof(depth_bad)));

    const uint8_t bomb[9] = {0x9BU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_SYNTAX, odx_cbor_validate(bomb, sizeof(bomb)));

    const uint8_t trunc_str[3] = {0x44U, 0x01U, 0x02U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_SYNTAX, odx_cbor_validate(trunc_str, sizeof(trunc_str)));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_cbor_integers_and_boundaries);
    RUN_TEST(test_cbor_map_strings_bool_null_floats);
    RUN_TEST(test_cbor_ieee754_half_single_double_rejection);
    RUN_TEST(test_cbor_syntax_depth_and_malformed_inputs);
    return UNITY_END();
}
