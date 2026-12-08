/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include <limits.h>
#include <stdint.h>
#include <string.h>
#include "mock_io.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/ordatrix.h"

static odx_mock_bus_t g_bus;

static odx_link_t g_node;

static odx_link_t g_host;

static uint8_t g_n_utx[ODX_DEFAULT_FRAME_SIZE];

static uint8_t g_n_trx[4096], g_n_ttx[4096];

static odx_link_entry_t g_n_ent[32];

static odx_link_rx_sample_t g_n_rx[16];

static uint8_t g_h_utx[ODX_DEFAULT_FRAME_SIZE];

static uint8_t g_h_trx[4096], g_h_ttx[4096];

static odx_link_entry_t g_h_ent[16];

static odx_link_rx_sample_t g_h_rx[16];

void setUp(void) {
    odx_mock_bus_init(&g_bus, false);
    odx_link_cfg_t nc = {&g_bus.dgram_io_a,
                         &g_bus.ctx_a,
                         &g_bus.pipe_io_a,
                         &g_bus.ctx_a,
                         g_n_utx,
                         sizeof(g_n_utx),
                         g_n_trx,
                         sizeof(g_n_trx),
                         g_n_ttx,
                         sizeof(g_n_ttx),
                         g_n_ent,
                         32U,
                         g_n_rx,
                         16U,
                         NULL,
                         NULL,
                         1U,
                         0x11110001U,
                         2U,
                         51001U,
                         0U,
                         0U,
                         500U,
                         0U,
                         0U,
                         200U,
                         500U,
                         0U,
                         0U,
                         NULL,
                         NULL,
                         ODX_CRC32C,
                         false,
                         0U};
    odx_link_cfg_t hc = {&g_bus.dgram_io_b,
                         &g_bus.ctx_b,
                         &g_bus.pipe_io_b,
                         &g_bus.ctx_b,
                         g_h_utx,
                         sizeof(g_h_utx),
                         g_h_trx,
                         sizeof(g_h_trx),
                         g_h_ttx,
                         sizeof(g_h_ttx),
                         g_h_ent,
                         16U,
                         g_h_rx,
                         16U,
                         NULL,
                         NULL,
                         2U,
                         0x22220002U,
                         1U,
                         52002U,
                         0U,
                         0U,
                         500U,
                         0U,
                         0U,
                         200U,
                         500U,
                         0U,
                         0U,
                         NULL,
                         NULL,
                         ODX_CRC32C,
                         false,
                         0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_node, &nc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_host, &hc));
}

void tearDown(void) {}

void test_types_val_convert_matrix(void) {
    odx_link_val_t src, dst;
    memset(&src, 0, sizeof(src));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_val_convert(NULL, ODX_VAL_U32, &dst));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_val_convert(&src, ODX_VAL_U32, NULL));
    src.type = ODX_VAL_U64;
    src.v.u64 = UINT64_MAX;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, odx_link_val_convert(&src, ODX_VAL_U32, &dst));
    src.v.u64 = 10ULL;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&src, ODX_VAL_U32, &dst));
    TEST_ASSERT_EQUAL_UINT32(10U, dst.v.u32);
    src.type = ODX_VAL_I32;
    src.v.i32 = -1;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_val_convert(&src, ODX_VAL_U32, &dst));
    src.v.i32 = 5;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&src, ODX_VAL_U32, &dst));
    TEST_ASSERT_EQUAL_UINT32(5U, dst.v.u32);
    src.type = ODX_VAL_I64;
    src.v.i64 = -1;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_val_convert(&src, ODX_VAL_U32, &dst));
    src.v.i64 = 7;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&src, ODX_VAL_U32, &dst));
    TEST_ASSERT_EQUAL_UINT32(7U, dst.v.u32);
    src.type = ODX_VAL_BOOL;
    src.v.b = true;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_val_convert(&src, ODX_VAL_U32, &dst));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_val_convert(&src, ODX_VAL_F32, &dst));
    src.type = ODX_VAL_U32;
    src.v.u32 = 5U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&src, ODX_VAL_U64, &dst));
    TEST_ASSERT_EQUAL_UINT64(5ULL, dst.v.u64);
    src.type = ODX_VAL_F64;
    src.v.f64 = 1e300;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_link_val_convert(&src, ODX_VAL_F32, &dst));
    src.v.f64 = -1e300;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_link_val_convert(&src, ODX_VAL_F32, &dst));
    src.v.f64 = 2.5;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&src, ODX_VAL_F32, &dst));
    TEST_ASSERT_FLOAT_WITHIN(1e-4F, 2.5F, dst.v.f32);
    src.type = ODX_VAL_F32;
    src.v.f32 = 2.5F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&src, ODX_VAL_F64, &dst));
    src.type = ODX_VAL_I64;
    src.v.i64 = (int64_t)INT32_MAX + 5LL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, odx_link_val_convert(&src, ODX_VAL_I32, &dst));
    src.type = ODX_VAL_U32;
    src.v.u32 = UINT32_MAX;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, odx_link_val_convert(&src, ODX_VAL_I32, &dst));
    src.type = ODX_VAL_U64;
    src.v.u64 = (uint64_t)INT64_MAX + 1ULL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, odx_link_val_convert(&src, ODX_VAL_I32, &dst));
    src.type = ODX_VAL_BOOL;
    src.v.b = true;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_val_convert(&src, ODX_VAL_I32, &dst));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_val_convert(&src, 99U, &dst));
}

static void test_types_val_convert_saturation_and_type_errors(void) {
    odx_link_val_t src, dst;
    memset(&src, 0, sizeof(src));

    src.type = ODX_VAL_I32;
    src.v.i32 = 10;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_val_convert(&src, ODX_VAL_BOOL, &dst));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&src, ODX_VAL_I64, &dst));
    TEST_ASSERT_EQUAL_INT64(10, dst.v.i64);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&src, ODX_VAL_U32, &dst));
    TEST_ASSERT_EQUAL_UINT32(10U, dst.v.u32);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&src, ODX_VAL_U64, &dst));

    src.v.i32 = -5;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_val_convert(&src, ODX_VAL_U32, &dst));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_val_convert(&src, ODX_VAL_U64, &dst));

    src.type = ODX_VAL_I64;
    src.v.i64 = INT64_MAX;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, odx_link_val_convert(&src, ODX_VAL_I32, &dst));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, odx_link_val_convert(&src, ODX_VAL_U32, &dst));
    src.v.i64 = INT64_MIN;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, odx_link_val_convert(&src, ODX_VAL_I32, &dst));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_val_convert(&src, ODX_VAL_U32, &dst));

    src.type = ODX_VAL_U32;
    src.v.u32 = 42U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&src, ODX_VAL_I32, &dst));
    TEST_ASSERT_EQUAL_INT32(42, dst.v.i32);

    src.type = ODX_VAL_U64;
    src.v.u64 = 77ULL;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&src, ODX_VAL_I64, &dst));
    src.v.u64 = UINT64_MAX;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, odx_link_val_convert(&src, ODX_VAL_U32, &dst));

    src.type = ODX_VAL_F64;
    src.v.f64 = 1.5;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_val_convert(&src, ODX_VAL_I32, &dst));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_TYPE, odx_link_val_convert(&src, ODX_VAL_U32, &dst));
}

static void test_types_i64_u64_narrow_bound_and_enum_limits(void) {
    static const odx_enum_item_t i64_items[] = {{-100, "NEG"}, {5000000000LL, "BIG"}};
    static const odx_enum_desc_t i64_desc = {"I64Enum", i64_items, 2U};

    /* 1/2/4/8-byte backing for I64 and U64 (odx_link_read/write/check_limits) */
    int8_t b_i8 = -12;
    int16_t b_i16 = -320;
    int32_t b_i32 = -70000;
    int64_t b_i64 = 5000000000LL;
    uint8_t b_u8 = 200U;
    uint16_t b_u16 = 40000U;
    uint32_t b_u32 = 3000000000U;
    uint64_t b_u64 = 6000000000ULL;

    struct {
        uint8_t vt;
        uint8_t bs;
        void *ptr;
        odx_link_val_t ok;
        odx_link_val_t bad;
    } cases[] = {
        {ODX_VAL_I64, 1U, &b_i8, {.type = ODX_VAL_I64, .v.i64 = -100}, {.type = ODX_VAL_I64, .v.i64 = 200}},
        {ODX_VAL_I64, 2U, &b_i16, {.type = ODX_VAL_I64, .v.i64 = 300}, {.type = ODX_VAL_I64, .v.i64 = 40000}},
        {ODX_VAL_I64, 4U, &b_i32, {.type = ODX_VAL_I64, .v.i64 = -50000}, {.type = ODX_VAL_I64, .v.i64 = 5000000000LL}},
        {ODX_VAL_I64, 8U, &b_i64, {.type = ODX_VAL_I64, .v.i64 = 5000000000LL}, {.type = ODX_VAL_I64, .v.i64 = 0}},
        {ODX_VAL_U64, 1U, &b_u8, {.type = ODX_VAL_U64, .v.u64 = 250ULL}, {.type = ODX_VAL_U64, .v.u64 = 300ULL}},
        {ODX_VAL_U64, 2U, &b_u16, {.type = ODX_VAL_U64, .v.u64 = 50000ULL}, {.type = ODX_VAL_U64, .v.u64 = 70000ULL}},
        {ODX_VAL_U64,
         4U,
         &b_u32,
         {.type = ODX_VAL_U64, .v.u64 = 3500000000ULL},
         {.type = ODX_VAL_U64, .v.u64 = 5000000000ULL}},
        {ODX_VAL_U64, 8U, &b_u64, {.type = ODX_VAL_U64, .v.u64 = 6000000000ULL}, {.type = ODX_VAL_U64, .v.u64 = 0}},
    };

    for (size_t i = 0U; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        odx_link_entry_t e;
        memset(&e, 0, sizeof(e));
        e.val_type = cases[i].vt;
        e.bound_size = cases[i].bs;
        e.bound_ptr = cases[i].ptr;
        odx_link_val_t out;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_entry_read_val(&e, &out));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_entry_write_val(&e, &cases[i].ok));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_entry_read_val(&e, &out));
        if (cases[i].vt == ODX_VAL_I64) {
            TEST_ASSERT_EQUAL_INT64(cases[i].ok.v.i64, out.v.i64);
        } else {
            TEST_ASSERT_EQUAL_UINT64(cases[i].ok.v.u64, out.v.u64);
        }
        if (cases[i].bs < 8U) {
            TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_link_entry_write_val(&e, &cases[i].bad));
        }
    }

    /* Invalid bound_size 3 on narrow read/write, and out-of-range 8->4 read into I32/U32 */
    int64_t wide_i = (int64_t)INT32_MAX + 10LL;
    uint64_t wide_u = (uint64_t)UINT32_MAX + 10ULL;
    odx_link_entry_t e_bad;
    memset(&e_bad, 0, sizeof(e_bad));
    e_bad.val_type = ODX_VAL_I32;
    e_bad.bound_size = 8U;
    e_bad.bound_ptr = &wide_i;
    odx_link_val_t ov = {0};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_link_entry_read_val(&e_bad, &ov));
    e_bad.val_type = ODX_VAL_U32;
    e_bad.bound_ptr = &wide_u;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_link_entry_read_val(&e_bad, &ov));
    e_bad.bound_size = 3U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_entry_read_val(&e_bad, &ov));
    ov.type = ODX_VAL_F32;
    ov.v.f32 = 1.0F;
    e_bad.val_type = ODX_VAL_F32;
    e_bad.bound_size = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_entry_check_limits(&e_bad, &ov));

    /* Enum check_limits on I64, U64 (> INT64_MAX & negative desc), and non-int F32 */
    odx_link_entry_t ee;
    memset(&ee, 0, sizeof(ee));
    ee.enum_desc = &i64_desc;
    ee.val_type = ODX_VAL_I64;
    odx_link_val_t vi = {.type = ODX_VAL_I64, .v.i64 = 5000000000LL};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_entry_check_limits(&ee, &vi));
    ee.val_type = ODX_VAL_U64;
    odx_link_val_t vu = {.type = ODX_VAL_U64, .v.u64 = 5000000000ULL};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_entry_check_limits(&ee, &vu));
    vu.v.u64 = (uint64_t)INT64_MAX + 1ULL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_link_entry_check_limits(&ee, &vu));
    ee.val_type = ODX_VAL_F32;
    odx_link_val_t vf = {.type = ODX_VAL_F32, .v.f32 = 1.0F};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_link_entry_check_limits(&ee, &vf));
}

static bool fail_atomic_rw(void *ptr, bool write, odx_link_val_t *val) {
    (void)ptr;
    (void)write;
    (void)val;
    return false;
}

static bool nan_atomic_rw(void *ptr, bool write, odx_link_val_t *val) {
    (void)ptr;
    (void)write;
    val->type = ODX_VAL_F32;
    val->v.f32 = NAN;
    return true;
}

static void test_types_narrow_i32_u32_and_null_atomic_guards(void) {
    odx_link_val_t ov = {0};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_entry_read_val(NULL, &ov));
    odx_link_entry_t e;
    memset(&e, 0, sizeof(e));
    e.val_type = ODX_VAL_I32;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_entry_read_val(&e, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_entry_write_val(NULL, &ov));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_entry_write_val(&e, NULL));
    ov.type = ODX_VAL_F32;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_entry_write_val(&e, &ov));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_entry_check_limits(NULL, &ov));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_entry_check_limits(&e, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_entry_check_limits(&e, &ov));

    /* I32 / U32 narrow range extremes & invalid bound_size */
    int32_t dummy = 0;
    e.bound_ptr = &dummy;
    e.bound_size = 1U;
    ov.type = ODX_VAL_I32;
    ov.v.i32 = 200;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_link_entry_check_limits(&e, &ov));
    ov.v.i32 = -200;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_link_entry_check_limits(&e, &ov));
    e.bound_size = 2U;
    ov.v.i32 = 40000;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_link_entry_check_limits(&e, &ov));
    ov.v.i32 = -40000;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_link_entry_check_limits(&e, &ov));
    e.bound_size = 3U;
    ov.v.i32 = 1;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_entry_check_limits(&e, &ov));

    e.val_type = ODX_VAL_U32;
    ov.type = ODX_VAL_U32;
    e.bound_size = 2U;
    ov.v.u32 = 70000U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_link_entry_check_limits(&e, &ov));
    e.bound_size = 3U;
    ov.v.u32 = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_entry_check_limits(&e, &ov));

    /* atomic_rw failure and NaN */
    memset(&e, 0, sizeof(e));
    float f = 1.0F;
    e.val_type = ODX_VAL_F32;
    e.bound_ptr = &f;
    e.atomic_rw = fail_atomic_rw;
    ov.type = ODX_VAL_F32;
    ov.v.f32 = 2.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_entry_read_val(&e, &ov));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_entry_write_val(&e, &ov));
    e.atomic_rw = nan_atomic_rw;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_link_entry_read_val(&e, &ov));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_types_val_convert_matrix);
    RUN_TEST(test_types_val_convert_saturation_and_type_errors);
    RUN_TEST(test_types_i64_u64_narrow_bound_and_enum_limits);
    RUN_TEST(test_types_narrow_i32_u32_and_null_atomic_guards);
    return UNITY_END();
}
