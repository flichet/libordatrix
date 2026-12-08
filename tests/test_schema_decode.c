/* SPDX-License-Identifier: Apache-2.0 */
#include <string.h>

#include "unity.h"

#include "ordatrix/ordatrix.h"
#include "ordatrix/odx_endian.h"

void setUp(void) {}

void tearDown(void) {}

void test_schema_decode_and_arg_guards(void) {
    odx_field_desc_t fld = {1U, ODX_FIELD_U8, 0U, 0U, 1U, "a"};
    odx_schema_desc_t desc = {1U, 4U, 1U, &fld};
    uint8_t cbuf[512];
    size_t clen = 0U;
    odx_field_desc_t out_f[4];
    odx_schema_desc_t out_s;
    uint16_t idx = 0U;
    uint8_t rec[8] = {0U};
    odx_field_val_t fval;

    /* Individual secondary NULL / boundary pointer checks */
    TEST_ASSERT_EQUAL_UINT16(0U, odx_schema_compute_id(4U, &fld, 0U));
    odx_schema_desc_t null_flds = {1U, 4U, 1U, NULL};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_schema_validate(&null_flds));
    desc.field_count = ODX_SCHEMA_MAX_FIELDS + 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_validate(&desc));
    desc.field_count = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_schema_init(&out_s, 4U, NULL, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_schema_encode_cbor(&desc, NULL, 8U, &clen));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_schema_encode_cbor(&desc, cbuf, 8U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_schema_decode_cbor(cbuf, 1U, NULL, 1U, &out_s));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_schema_decode_cbor(cbuf, 1U, out_f, 1U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_schema_find_field(&null_flds, "a", &idx));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_schema_find_field(&desc, NULL, &idx));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_schema_find_field(&desc, "a", NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_schema_read_field(&null_flds, 0U, rec, 8U, &fval));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_schema_read_field(&desc, 0U, NULL, 8U, &fval));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_schema_read_field(&desc, 0U, rec, 8U, NULL));

    /* All schema_decode_cbor failure modes */
    odx_cbor_enc_t e;
    /* 1. Non-text map key */
    odx_cbor_enc_init(&e, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&e, 1U);
    odx_cbor_enc_uint(&e, 1U);
    odx_cbor_enc_uint(&e, 1U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_schema_decode_cbor(cbuf, e.len, out_f, 4U, &out_s));

    /* 2. Wrong types for id / sz / f / sid==0 / rsz==0 / >65535 / max_fields */
    odx_cbor_enc_init(&e, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&e, 1U);
    odx_cbor_enc_cstr(&e, "id");
    odx_cbor_enc_cstr(&e, "bad");
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_schema_decode_cbor(cbuf, e.len, out_f, 4U, &out_s));

    odx_cbor_enc_init(&e, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&e, 1U);
    odx_cbor_enc_cstr(&e, "sz");
    odx_cbor_enc_cstr(&e, "bad");
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_schema_decode_cbor(cbuf, e.len, out_f, 4U, &out_s));

    odx_cbor_enc_init(&e, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&e, 1U);
    odx_cbor_enc_cstr(&e, "f");
    odx_cbor_enc_uint(&e, 5U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_schema_decode_cbor(cbuf, e.len, out_f, 4U, &out_s));

    /* 3. f with > 64 entries */
    odx_cbor_enc_init(&e, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&e, 1U);
    odx_cbor_enc_cstr(&e, "f");
    odx_cbor_enc_array(&e, ODX_SCHEMA_MAX_FIELDS + 1U);
    for (uint16_t k = 0U; k <= ODX_SCHEMA_MAX_FIELDS; ++k) {
        odx_cbor_enc_uint(&e, 0U);
    }
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_decode_cbor(cbuf, e.len, out_f, 4U, &out_s));

    /* 4. Field entry non-array / wrong member type / out-of-range fid/type/off/sz / bad name */
    static const uint64_t bad_tuples[6][4] = {{70000ULL, 1ULL, 0ULL, 1ULL}, {1ULL, 300ULL, 0ULL, 1ULL},
                                              {1ULL, 1ULL, 70000ULL, 1ULL}, {1ULL, 1ULL, 0ULL, 70000ULL},
                                              {1ULL, 1ULL, 0ULL, 1ULL},     {1ULL, 1ULL, 0ULL, 1ULL}};
    const char *bad_names[6] = {"ok", "ok", "ok", "ok", "", "0123456789012345678901234567890123"};
    for (int i = 0; i < 6; ++i) {
        odx_cbor_enc_init(&e, cbuf, sizeof(cbuf));
        odx_cbor_enc_map(&e, 3U);
        odx_cbor_enc_cstr(&e, "id");
        odx_cbor_enc_uint(&e, 10U);
        odx_cbor_enc_cstr(&e, "sz");
        odx_cbor_enc_uint(&e, 8U);
        odx_cbor_enc_cstr(&e, "f");
        odx_cbor_enc_array(&e, 1U);
        odx_cbor_enc_array(&e, 5U);
        odx_cbor_enc_uint(&e, bad_tuples[i][0]);
        odx_cbor_enc_uint(&e, bad_tuples[i][1]);
        odx_cbor_enc_uint(&e, bad_tuples[i][2]);
        odx_cbor_enc_uint(&e, bad_tuples[i][3]);
        odx_cbor_enc_cstr(&e, bad_names[i]);
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_decode_cbor(cbuf, e.len, out_f, 4U, &out_s));
    }

    /* Field decode element type errors (non-array & each of 5 elements wrong type) */
    for (int col = -1; col < 5; ++col) {
        odx_cbor_enc_init(&e, cbuf, sizeof(cbuf));
        odx_cbor_enc_map(&e, 1U);
        odx_cbor_enc_cstr(&e, "f");
        odx_cbor_enc_array(&e, 1U);
        if (col < 0) {
            odx_cbor_enc_uint(&e, 1U);
        } else {
            odx_cbor_enc_array(&e, 5U);
            (col == 0) ? odx_cbor_enc_bool(&e, true) : odx_cbor_enc_uint(&e, 1U);
            (col == 1) ? odx_cbor_enc_bool(&e, true) : odx_cbor_enc_uint(&e, 1U);
            (col == 2) ? odx_cbor_enc_bool(&e, true) : odx_cbor_enc_uint(&e, 0U);
            (col == 3) ? odx_cbor_enc_bool(&e, true) : odx_cbor_enc_uint(&e, 1U);
            (col == 4) ? odx_cbor_enc_uint(&e, 9U) : odx_cbor_enc_cstr(&e, "a");
        }
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_schema_decode_cbor(cbuf, e.len, out_f, 4U, &out_s));
    }

    /* Missing sz/f and invalid sid/rsz ranges */
    odx_cbor_enc_init(&e, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&e, 2U);
    odx_cbor_enc_cstr(&e, "sz");
    odx_cbor_enc_uint(&e, 4U);
    odx_cbor_enc_cstr(&e, "f");
    odx_cbor_enc_array(&e, 1U);
    odx_cbor_enc_array(&e, 5U);
    odx_cbor_enc_uint(&e, 1U);
    odx_cbor_enc_uint(&e, 1U);
    odx_cbor_enc_uint(&e, 0U);
    odx_cbor_enc_uint(&e, 1U);
    odx_cbor_enc_cstr(&e, "a");
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID,
                            odx_schema_decode_cbor(cbuf, e.len, out_f, 4U, &out_s)); /* missing id */

    odx_cbor_enc_init(&e, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&e, 2U);
    odx_cbor_enc_cstr(&e, "id");
    odx_cbor_enc_uint(&e, 1U);
    odx_cbor_enc_cstr(&e, "f");
    odx_cbor_enc_array(&e, 1U);
    odx_cbor_enc_array(&e, 5U);
    odx_cbor_enc_uint(&e, 1U);
    odx_cbor_enc_uint(&e, 1U);
    odx_cbor_enc_uint(&e, 0U);
    odx_cbor_enc_uint(&e, 1U);
    odx_cbor_enc_cstr(&e, "a");
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID,
                            odx_schema_decode_cbor(cbuf, e.len, out_f, 4U, &out_s)); /* missing sz */

    static const uint64_t bad_hdrs[4][2] = {{0ULL, 4ULL}, {70000ULL, 4ULL}, {1ULL, 0ULL}, {1ULL, 70000ULL}};
    for (int i = 0; i < 4; ++i) {
        odx_cbor_enc_init(&e, cbuf, sizeof(cbuf));
        odx_cbor_enc_map(&e, 3U);
        odx_cbor_enc_cstr(&e, "id");
        odx_cbor_enc_uint(&e, bad_hdrs[i][0]);
        odx_cbor_enc_cstr(&e, "sz");
        odx_cbor_enc_uint(&e, bad_hdrs[i][1]);
        odx_cbor_enc_cstr(&e, "f");
        odx_cbor_enc_array(&e, 1U);
        odx_cbor_enc_array(&e, 5U);
        odx_cbor_enc_uint(&e, 1U);
        odx_cbor_enc_uint(&e, 1U);
        odx_cbor_enc_uint(&e, 0U);
        odx_cbor_enc_uint(&e, 1U);
        odx_cbor_enc_cstr(&e, "a");
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_decode_cbor(cbuf, e.len, out_f, 4U, &out_s));
    }
}

void test_cbor_null_buf_endian_and_msg_type_guards(void) {
    /* Encoder with non-NULL struct whose buf == NULL + 0-length bytes/text */
    uint8_t dummy[16];
    odx_cbor_enc_t e;
    odx_cbor_enc_init(&e, NULL, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_enc_uint(&e, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_enc_bytes(&e, dummy, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_enc_bool(&e, true));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_enc_null(&e));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_enc_f32(&e, 1.0F));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_enc_f64(&e, 1.0));

    odx_cbor_enc_init(&e, dummy, sizeof(dummy));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_enc_bytes(&e, NULL, 2U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_bytes(&e, NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_bytes(&e, dummy, 0U));
    odx_cbor_enc_init(&e, dummy, 1U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_cbor_enc_bytes(&e, dummy, 5U));
    e.len = 5U; /* force len > cap edge check */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_cbor_enc_uint(&e, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_cbor_enc_bool(&e, true));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_cbor_enc_null(&e));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_cbor_enc_f32(&e, 1.0F));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_cbor_enc_f64(&e, 1.0));

    /* Decoder with buf==NULL and output param NULL across every getter */
    odx_cbor_dec_t d;
    odx_cbor_dec_init(&d, NULL, 0U);
    odx_cbor_type_t tp;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_peek_type(&d, &tp));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_skip(&d));

    odx_cbor_dec_init(&d, dummy, 1U);
    uint64_t u = 0ULL;
    int64_t i64 = 0LL;
    const uint8_t *bp = NULL;
    const char *cp = NULL;
    size_t n = 0U;
    bool bv = false;
    float f32 = 0.0F;
    double f64 = 0.0;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_peek_type(&d, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_get_uint(&d, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_get_int(&d, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_get_bytes(&d, NULL, &n));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_get_bytes(&d, &bp, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_get_text(&d, NULL, &n));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_get_text(&d, &cp, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_get_array(&d, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_get_map(&d, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_get_bool(&d, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_get_f32(&d, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_get_f64(&d, NULL));
    (void)u;
    (void)i64;
    (void)bv;
    (void)f32;
    (void)f64;

    /* Endian float/double NULL + NaN guards + frame secondary NULLs */
    uint32_t q32_bits = 0x7FC00000U;
    uint64_t q64_bits = 0x7FF8000000000000ULL;
    float qf = 0.0F;
    double qd = 0.0;
    memcpy(&qf, &q32_bits, sizeof(qf));
    memcpy(&qd, &q64_bits, sizeof(qd));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_f32_le_write(NULL, 1.0F));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_f32_le_read(NULL, &f32));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_f32_le_read(dummy, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_f32_le_write(dummy, qf));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_f32_be_write(NULL, 1.0F));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_f32_be_write(dummy, qf));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_f64_le_write(NULL, 1.0));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_f64_le_write(dummy, qd));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_f64_le_read(NULL, &f64));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_f64_le_read(dummy, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_f64_be_write(NULL, 1.0));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_f64_be_write(dummy, qd));

    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    uint8_t hdr_raw[ODX_HDR_SIZE];
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_hdr_encode(hdr_raw, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_hdr_decode(hdr_raw, NULL));
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = ODX_PROTO_VERSION;
    h.msg_type = ODX_MSG_TELEMETRY_BATCH;
    h.node_id = 1U;
    h.boot_id = 1U;
    h.payload_len = 2U;
    uint16_t fl = 0U;
    uint8_t fr[64];
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &h, dummy, fr, 64U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL,
                            odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &h, dummy, fr, 20U, &fl, NULL));
    h.payload_len = 1500U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED,
                            odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &h, dummy, fr, 64U, &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_frame_validate(ODX_CHANNEL_PIPE, 0U, fr, 4U, &h, NULL, NULL));

    static const uint8_t all_msgs[] = {ODX_MSG_TELEMETRY_BATCH,
                                       ODX_MSG_TELEMETRY_FRAG,
                                       ODX_MSG_HEARTBEAT,
                                       ODX_MSG_ACK,
                                       ODX_MSG_NACK,
                                       ODX_MSG_SCHEMA_REQ,
                                       ODX_MSG_SCHEMA_RESP,
                                       ODX_MSG_CMD_EXEC,
                                       ODX_MSG_CMD_PREPARE,
                                       ODX_MSG_CMD_PREPARE_ACK,
                                       ODX_MSG_CMD_COMMIT,
                                       ODX_MSG_CMD_CANCEL,
                                       ODX_MSG_BLOB_START,
                                       ODX_MSG_BLOB_CHUNK,
                                       ODX_MSG_BLOB_FINISH,
                                       ODX_MSG_BLOB_ABORT};
    for (size_t k = 0U; k < sizeof(all_msgs); ++k) {
        TEST_ASSERT_TRUE(odx_msg_type_is_valid(all_msgs[k]));
    }
    TEST_ASSERT_FALSE(odx_msg_type_is_valid(0xFEU));

    /* Endian BE signed/float helpers (covering all inline paths in odx_endian.h) */
    uint8_t beb[8];
    odx_be_write_i16(beb, -1234);
    TEST_ASSERT_EQUAL_INT16(-1234, odx_be_read_i16(beb));
    odx_be_write_i32(beb, -1234567);
    TEST_ASSERT_EQUAL_INT32(-1234567, odx_be_read_i32(beb));
    odx_be_write_i64(beb, -987654321012LL);
    TEST_ASSERT_EQUAL_INT64(-987654321012LL, odx_be_read_i64(beb));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_f32_be_write(beb, -2.5F));
    float bf32 = 0.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_f32_be_read(beb, &bf32));
    TEST_ASSERT_FLOAT_WITHIN(0.0001F, -2.5F, bf32);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_f32_be_read(NULL, &bf32));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_f32_be_read(beb, NULL));
    odx_be_write_u32(beb, 0x7FC00000U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_f32_be_read(beb, &bf32));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_f64_be_write(beb, -4.25));
    double bf64 = 0.0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_f64_be_read(beb, &bf64));
    TEST_ASSERT_DOUBLE_WITHIN(0.0001, -4.25, bf64);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_f64_be_read(NULL, &bf64));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_f64_be_read(beb, NULL));
    odx_be_write_u64(beb, 0x7FF8000000000000ULL);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_f64_be_read(beb, &bf64));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_schema_decode_and_arg_guards);
    RUN_TEST(test_cbor_null_buf_endian_and_msg_type_guards);
    return UNITY_END();
}
