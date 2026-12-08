/* SPDX-License-Identifier: Apache-2.0 */
#include <math.h>
#include <string.h>

#include "unity.h"

#include "ordatrix/ordatrix.h"
#include "ordatrix/odx_endian.h"

void setUp(void) {}

void tearDown(void) {}

static uint32_t dummy_crc_fn(odx_crc_profile_t profile, const void *d, size_t l) {
    return odx_crc_compute(profile, d, l) ^ 0x11111111U;
}

static uint32_t dummy_tick_fn(void *ctx) { return *(const uint32_t *)ctx; }

static int32_t dummy_dgram_tx(void *ctx, const uint8_t *d, uint16_t l) {
    (void)ctx;
    (void)d;
    return (int32_t)l;
}

static int32_t dummy_pipe_tx(void *ctx, const uint8_t *d, uint16_t l) {
    (void)ctx;
    (void)d;
    return (int32_t)l;
}

void test_schema_all_types_and_error_branches(void) {
    TEST_ASSERT_EQUAL_UINT16(1U, odx_field_type_default_size(ODX_FIELD_U8));
    TEST_ASSERT_EQUAL_UINT16(1U, odx_field_type_default_size(ODX_FIELD_I8));
    TEST_ASSERT_EQUAL_UINT16(2U, odx_field_type_default_size(ODX_FIELD_U16));
    TEST_ASSERT_EQUAL_UINT16(2U, odx_field_type_default_size(ODX_FIELD_I16));
    TEST_ASSERT_EQUAL_UINT16(4U, odx_field_type_default_size(ODX_FIELD_U32));
    TEST_ASSERT_EQUAL_UINT16(4U, odx_field_type_default_size(ODX_FIELD_I32));
    TEST_ASSERT_EQUAL_UINT16(4U, odx_field_type_default_size(ODX_FIELD_F32));
    TEST_ASSERT_EQUAL_UINT16(4U, odx_field_type_default_size(ODX_FIELD_BITMASK));
    TEST_ASSERT_EQUAL_UINT16(8U, odx_field_type_default_size(ODX_FIELD_U64));
    TEST_ASSERT_EQUAL_UINT16(8U, odx_field_type_default_size(ODX_FIELD_I64));
    TEST_ASSERT_EQUAL_UINT16(8U, odx_field_type_default_size(ODX_FIELD_F64));
    TEST_ASSERT_EQUAL_UINT16(0U, odx_field_type_default_size(ODX_FIELD_BYTES));
    TEST_ASSERT_EQUAL_UINT16(0U, odx_field_type_default_size((odx_field_type_t)99));

    typedef struct {
        uint8_t u8v;
        int8_t i8v;
        uint16_t u16v;
        int16_t i16v;
        uint32_t u32v;
        int32_t i32v;
        uint64_t u64v;
        int64_t i64v;
        float f32v;
        double f64v;
        uint8_t bm1;
        uint16_t bm2;
        uint32_t bm4;
        uint64_t bm8;
        uint8_t raw[3];
    } all_types_rec_t;

    const odx_field_desc_t fields[] = {ODX_FIELD(all_types_rec_t, u8v, 1U, ODX_FIELD_U8),
                                       ODX_FIELD(all_types_rec_t, i8v, 2U, ODX_FIELD_I8),
                                       ODX_FIELD(all_types_rec_t, u16v, 3U, ODX_FIELD_U16),
                                       ODX_FIELD(all_types_rec_t, i16v, 4U, ODX_FIELD_I16),
                                       ODX_FIELD(all_types_rec_t, u32v, 5U, ODX_FIELD_U32),
                                       ODX_FIELD(all_types_rec_t, i32v, 6U, ODX_FIELD_I32),
                                       ODX_FIELD(all_types_rec_t, u64v, 7U, ODX_FIELD_U64),
                                       ODX_FIELD(all_types_rec_t, i64v, 8U, ODX_FIELD_I64),
                                       ODX_FIELD(all_types_rec_t, f32v, 9U, ODX_FIELD_F32),
                                       ODX_FIELD(all_types_rec_t, f64v, 10U, ODX_FIELD_F64),
                                       ODX_FIELD(all_types_rec_t, bm1, 11U, ODX_FIELD_BITMASK),
                                       ODX_FIELD(all_types_rec_t, bm2, 12U, ODX_FIELD_BITMASK),
                                       ODX_FIELD(all_types_rec_t, bm4, 13U, ODX_FIELD_BITMASK),
                                       ODX_FIELD(all_types_rec_t, bm8, 14U, ODX_FIELD_BITMASK),
                                       ODX_FIELD(all_types_rec_t, raw, 15U, ODX_FIELD_BYTES)};

    odx_schema_desc_t desc;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, ODX_SCHEMA_INIT_FOR(&desc, all_types_rec_t, fields));

    all_types_rec_t sample;
    memset(&sample, 0, sizeof(sample));
    sample.u8v = 200U;
    sample.i8v = -42;
    sample.u16v = 0x1234U;
    sample.i16v = -12345;
    sample.u32v = 0x12345678U;
    sample.i32v = -123456789;
    sample.u64v = 0x0102030405060708ULL;
    sample.i64v = -9876543210LL;
    sample.f32v = 3.5F;
    sample.f64v = -12.75;
    sample.bm1 = 0xA5U;
    sample.bm2 = 0xBEEFU;
    sample.bm4 = 0xCAFEBABEU;
    sample.bm8 = 0x0F0E0D0C0B0A0908ULL;
    sample.raw[0] = 7U;
    sample.raw[1] = 8U;
    sample.raw[2] = 9U;

    const uint8_t *rec_bytes = (const uint8_t *)&sample;
    odx_field_val_t val;
    uint16_t idx = 0U;

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_schema_read_field(&desc, 0U, rec_bytes, (uint16_t)sizeof(sample), &val));
    TEST_ASSERT_EQUAL_UINT64(200ULL, val.v.u64);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_schema_read_field(&desc, 1U, rec_bytes, (uint16_t)sizeof(sample), &val));
    TEST_ASSERT_EQUAL_INT64(-42, val.v.i64);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_schema_read_field(&desc, 3U, rec_bytes, (uint16_t)sizeof(sample), &val));
    TEST_ASSERT_EQUAL_INT64(-12345, val.v.i64);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_schema_read_field(&desc, 5U, rec_bytes, (uint16_t)sizeof(sample), &val));
    TEST_ASSERT_EQUAL_INT64(-123456789, val.v.i64);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_schema_read_field(&desc, 6U, rec_bytes, (uint16_t)sizeof(sample), &val));
    TEST_ASSERT_EQUAL_UINT64(0x0102030405060708ULL, val.v.u64);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_schema_read_field(&desc, 7U, rec_bytes, (uint16_t)sizeof(sample), &val));
    TEST_ASSERT_EQUAL_INT64(-9876543210LL, val.v.i64);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_schema_read_field(&desc, 10U, rec_bytes, (uint16_t)sizeof(sample), &val));
    TEST_ASSERT_EQUAL_UINT64(0xA5ULL, val.v.u64);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_schema_read_field(&desc, 11U, rec_bytes, (uint16_t)sizeof(sample), &val));
    TEST_ASSERT_EQUAL_UINT64(0xBEEFULL, val.v.u64);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_schema_read_field(&desc, 12U, rec_bytes, (uint16_t)sizeof(sample), &val));
    TEST_ASSERT_EQUAL_UINT64(0xCAFEBABEULL, val.v.u64);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_schema_read_field(&desc, 13U, rec_bytes, (uint16_t)sizeof(sample), &val));
    TEST_ASSERT_EQUAL_UINT64(0x0F0E0D0C0B0A0908ULL, val.v.u64);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_schema_read_field(&desc, 14U, rec_bytes, (uint16_t)sizeof(sample), &val));
    TEST_ASSERT_EQUAL_UINT16(3U, val.v.bytes.len);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_schema_find_field(&desc, "bm8", &idx));
    TEST_ASSERT_EQUAL_UINT16(13U, idx);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, odx_schema_find_field(&desc, "nope", &idx));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_schema_find_field(NULL, "a", &idx));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_schema_read_field(NULL, 0U, rec_bytes, 16U, &val));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_schema_read_field(&desc, 99U, rec_bytes, (uint16_t)sizeof(sample), &val));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_schema_read_field(&desc, 0U, rec_bytes, 2U, &val));

    /* Corrupt bitmask size / unknown type in forged descriptor */
    odx_field_desc_t bad_fld = {1U, ODX_FIELD_BITMASK, 0U, 0U, 3U, "bm3"};
    odx_schema_desc_t bad_desc = {1U, 8U, 1U, &bad_fld};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_read_field(&bad_desc, 0U, rec_bytes, 8U, &val));
    bad_fld.type = 99U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_read_field(&bad_desc, 0U, rec_bytes, 8U, &val));
    bad_fld.type = ODX_FIELD_U8;
    bad_fld.offset = 7U;
    bad_fld.size = 4U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_schema_read_field(&bad_desc, 0U, rec_bytes, 8U, &val));

    /* Schema encode / decode roundtrip & error sweeps */
    uint8_t cbuf[1024];
    size_t clen = 0U;
    TEST_ASSERT_EQUAL_UINT16(0U, odx_schema_compute_id(8U, NULL, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_schema_init(NULL, 8U, fields, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_schema_validate(NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_schema_encode_cbor(NULL, cbuf, sizeof(cbuf), &clen));

    odx_schema_desc_t no_id = desc;
    no_id.schema_id = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_schema_encode_cbor(&no_id, cbuf, sizeof(cbuf), &clen));

    /* Buffer-too-small truncation at every stage of encode_cbor */
    for (size_t cap = 0U; cap < clen; ++cap) {
        size_t tmp_len = 0U;
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_schema_encode_cbor(&desc, cbuf, cap, &tmp_len));
    }

    odx_field_desc_t dec_flds[ODX_SCHEMA_MAX_FIELDS];
    odx_schema_desc_t dec_desc;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_schema_decode_cbor(NULL, 4U, dec_flds, 4U, &dec_desc));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_schema_decode_cbor(cbuf, clen, dec_flds, 2U, &dec_desc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_schema_decode_cbor(cbuf, clen, dec_flds, 64U, &dec_desc));
    TEST_ASSERT_EQUAL_UINT16(desc.field_count, dec_desc.field_count);

    /* Validate schema invalid variants */
    odx_field_desc_t vbad[2] = {{1U, ODX_FIELD_U8, 0U, 0U, 1U, "a"}, {1U, ODX_FIELD_U8, 0U, 1U, 1U, "b"}};
    odx_schema_desc_t vs = {1U, 0U, 1U, vbad};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_validate(&vs));
    vs.rec_size = 4U;
    vs.field_count = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_validate(&vs));
    vs.field_count = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_validate(&vs)); /* duplicate id */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_init(&vs, 4U, vbad, 2U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_encode_cbor(&vs, cbuf, sizeof(cbuf), &clen));

    vbad[0].offset = 4U;
    vs.field_count = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_validate(&vs)); /* past rec_size */
    vbad[0].offset = 0U;
    vbad[0].name[0] = '\0';
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_validate(&vs)); /* empty name */
    memset(vbad[0].name, 'x', ODX_SCHEMA_NAME_MAX);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_validate(&vs)); /* no NUL */
    vbad[0].type = 99U;
    vbad[0].size = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_validate(&vs)); /* bad type */
    vbad[0].type = ODX_FIELD_U64;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_validate(&vs)); /* bad u64 size */
    vbad[0].type = ODX_FIELD_I64;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_validate(&vs)); /* bad i64 size */
    vbad[0].type = ODX_FIELD_I8;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_validate(&vs)); /* bad i8 size */
    vbad[0].type = ODX_FIELD_BYTES;
    vbad[0].size = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_validate(&vs)); /* bad bytes size 0 */

    /* Decode malformed schema maps / extra unknown key / bad field tuple */
    odx_cbor_enc_t e;
    odx_cbor_enc_init(&e, cbuf, sizeof(cbuf));
    odx_cbor_enc_uint(&e, 1U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_schema_decode_cbor(cbuf, e.len, dec_flds, 4U, &dec_desc));

    odx_cbor_enc_init(&e, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&e, 4U);
    odx_cbor_enc_cstr(&e, "extra");
    odx_cbor_enc_array(&e, 1U);
    odx_cbor_enc_uint(&e, 99U);
    odx_cbor_enc_cstr(&e, "id");
    odx_cbor_enc_uint(&e, 1U);
    odx_cbor_enc_cstr(&e, "sz");
    odx_cbor_enc_uint(&e, 4U);
    odx_cbor_enc_cstr(&e, "f");
    odx_cbor_enc_array(&e, 1U);
    odx_cbor_enc_array(&e, 4U); /* wrong tuple count != 5 */
    odx_cbor_enc_uint(&e, 1U);
    odx_cbor_enc_uint(&e, 1U);
    odx_cbor_enc_uint(&e, 0U);
    odx_cbor_enc_uint(&e, 1U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_decode_cbor(cbuf, e.len, dec_flds, 4U, &dec_desc));

    /* Empty f array and missing required keys */
    odx_cbor_enc_init(&e, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&e, 1U);
    odx_cbor_enc_cstr(&e, "f");
    odx_cbor_enc_array(&e, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_decode_cbor(cbuf, e.len, dec_flds, 4U, &dec_desc));

    odx_cbor_enc_init(&e, cbuf, sizeof(cbuf));
    odx_cbor_enc_map(&e, 1U);
    odx_cbor_enc_cstr(&e, "id");
    odx_cbor_enc_uint(&e, 10U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_schema_decode_cbor(cbuf, e.len, dec_flds, 4U, &dec_desc));
}

void test_cbor_enc_dec_all_error_and_edge_branches(void) {
    uint8_t tiny[2];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(NULL, tiny, sizeof(tiny));
    TEST_ASSERT_EQUAL_UINT64(0U, odx_cbor_enc_size(NULL));

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_enc_uint(NULL, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_enc_bytes(NULL, tiny, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_enc_cstr(NULL, "a"));
    odx_cbor_enc_init(&enc, tiny, sizeof(tiny));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_enc_cstr(&enc, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_enc_bool(NULL, true));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_enc_null(NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_enc_f32(NULL, 1.0F));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_enc_f64(NULL, 1.0));

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_cbor_enc_f32(&enc, 1.0F));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_cbor_enc_f64(&enc, 1.0));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_cbor_enc_bytes(&enc, (const uint8_t *)"abcd", 4U));
    odx_cbor_enc_init(&enc, tiny, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_cbor_enc_uint(&enc, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_cbor_enc_bool(&enc, false));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_cbor_enc_null(&enc));

    /* Decoder NULL and remaining checks */
    odx_cbor_dec_t dec;
    odx_cbor_dec_init(NULL, tiny, 2U);
    TEST_ASSERT_EQUAL_UINT64(0U, odx_cbor_dec_remaining(NULL));
    odx_cbor_type_t tp;
    uint64_t u64 = 0ULL;
    int64_t i64 = 0LL;
    const uint8_t *bp = NULL;
    const char *cp = NULL;
    size_t sz = 0U;
    bool b = false;
    float f32 = 0.0F;
    double f64 = 0.0;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_peek_type(NULL, &tp));
    odx_cbor_dec_init(&dec, tiny, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_SYNTAX, odx_cbor_dec_peek_type(&dec, &tp));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_get_uint(NULL, &u64));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_get_int(NULL, &i64));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_get_bytes(NULL, &bp, &sz));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_get_text(NULL, &cp, &sz));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_get_array(NULL, &sz));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_get_map(NULL, &sz));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_get_bool(NULL, &b));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_get_null(NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_get_f32(NULL, &f32));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_get_f64(NULL, &f64));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_cbor_dec_skip(NULL));

    /* f16 +0.0 and -0.0 and simple/tag/validate(len=0) */
    const uint8_t f16_neg_zero[3] = {0xF9U, 0x80U, 0x00U};
    odx_cbor_dec_init(&dec, f16_neg_zero, sizeof(f16_neg_zero));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_dec_get_f32(&dec, &f32));
    TEST_ASSERT_FLOAT_WITHIN(0.0001F, 0.0F, f32);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_validate(f16_neg_zero, sizeof(f16_neg_zero)));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_SYNTAX, odx_cbor_validate(tiny, 0U));

    /* Type mismatches & int64 overflow */
    uint8_t huge_u64[9] = {0x1BU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU};
    odx_cbor_dec_init(&dec, huge_u64, sizeof(huge_u64));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_cbor_dec_get_int(&dec, &i64));
    const uint8_t bool_b[1] = {0xF5U};
    odx_cbor_dec_init(&dec, bool_b, 1U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_cbor_dec_get_null(&dec));
    const uint8_t undef_b[1] = {0xF7U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_SYNTAX, odx_cbor_validate(undef_b, 1U));
    const uint8_t tag_b[2] = {0xC0U, 0x00U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_SYNTAX, odx_cbor_validate(tag_b, 2U));
}

void test_frame_endian_and_io_inline_branches(void) {
    TEST_ASSERT_EQUAL_UINT16(0U, odx_channel_max_payload((odx_channel_mode_t)99));
    TEST_ASSERT_EQUAL_UINT16(0U, odx_channel_max_frame((odx_channel_mode_t)99));

    uint8_t raw_hdr[ODX_HDR_SIZE];
    odx_hdr_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_hdr_encode(NULL, &hdr));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_hdr_decode(NULL, &hdr));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_frame_validate_header(NULL, ODX_CHANNEL_DGRAM, 0U));

    uint8_t frame[64];
    uint16_t flen = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, NULL, NULL, frame, 64U, &flen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &hdr, NULL, NULL, 64U, &flen, NULL));
    hdr.magic = ODX_FRAME_MAGIC;
    hdr.proto_ver = ODX_PROTO_VERSION;
    hdr.msg_type = ODX_MSG_HEARTBEAT;
    hdr.node_id = 1U;
    hdr.boot_id = 1U;
    hdr.payload_len = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &hdr, NULL, frame, 64U, &flen, NULL));

    const uint8_t pl[2] = {1U, 2U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &hdr, pl, frame, 64U, &flen, dummy_crc_fn));
    const uint8_t *out_pl = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_validate(ODX_CHANNEL_PIPE, 0U, frame, flen, &hdr, &out_pl, dummy_crc_fn));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_CRC,
                            odx_frame_validate(ODX_CHANNEL_PIPE, 0U, frame, flen, &hdr, &out_pl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_frame_validate(ODX_CHANNEL_PIPE, 0U, NULL, 30U, &hdr, &out_pl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_frame_validate(ODX_CHANNEL_PIPE, 0U, frame, flen, NULL, &out_pl, NULL));
    (void)raw_hdr;

    /* Endianness signed/float helpers */
    uint8_t eb[8];
    odx_le_write_i16(eb, -1234);
    TEST_ASSERT_EQUAL_INT16(-1234, odx_le_read_i16(eb));
    odx_le_write_i32(eb, -1234567);
    TEST_ASSERT_EQUAL_INT32(-1234567, odx_le_read_i32(eb));
    odx_le_write_i64(eb, -987654321012LL);
    TEST_ASSERT_EQUAL_INT64(-987654321012LL, odx_le_read_i64(eb));
    odx_f64_le_write(eb, -3.125);
    double d_out = 0.0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_f64_le_read(eb, &d_out));
    TEST_ASSERT_DOUBLE_WITHIN(0.0001, -3.125, d_out);

    /* IO wrapper inline helpers */
    uint32_t tick_val = 777U;
    odx_dgram_io_t uio = {dummy_dgram_tx, NULL, NULL};
    odx_pipe_io_t tio = {dummy_pipe_tx, NULL, NULL};
    TEST_ASSERT_EQUAL_UINT32(0U, odx_dgram_io_now_ms(NULL, &tick_val));
    TEST_ASSERT_EQUAL_UINT32(0U, odx_pipe_io_now_ms(NULL, &tick_val));
    TEST_ASSERT_EQUAL_UINT32(0U, odx_dgram_io_now_ms(&uio, &tick_val));
    TEST_ASSERT_EQUAL_UINT32(0U, odx_pipe_io_now_ms(&tio, &tick_val));
    uio.get_tick_ms = dummy_tick_fn;
    tio.get_tick_ms = dummy_tick_fn;
    TEST_ASSERT_EQUAL_UINT32(777U, odx_dgram_io_now_ms(&uio, &tick_val));
    TEST_ASSERT_EQUAL_UINT32(777U, odx_pipe_io_now_ms(&tio, &tick_val));
    TEST_ASSERT_EQUAL_UINT32(odx_crc32c(pl, 2U), odx_dgram_io_crc(NULL, ODX_CRC32C, pl, 2U));
    TEST_ASSERT_EQUAL_UINT32(odx_crc32c(pl, 2U), odx_pipe_io_crc(NULL, ODX_CRC32C, pl, 2U));
    uio.crc = dummy_crc_fn;
    tio.crc = dummy_crc_fn;
    TEST_ASSERT_EQUAL_UINT32(dummy_crc_fn(ODX_CRC32C, pl, 2U), odx_dgram_io_crc(&uio, ODX_CRC32C, pl, 2U));
    TEST_ASSERT_EQUAL_UINT32(dummy_crc_fn(ODX_CRC32C, pl, 2U), odx_pipe_io_crc(&tio, ODX_CRC32C, pl, 2U));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_schema_all_types_and_error_branches);
    RUN_TEST(test_cbor_enc_dec_all_error_and_edge_branches);
    RUN_TEST(test_frame_endian_and_io_inline_branches);
    return UNITY_END();
}
