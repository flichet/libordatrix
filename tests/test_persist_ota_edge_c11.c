/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"

#include <math.h>
#include <string.h>

#include "mock_io.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/ordatrix.h"
#if !defined(ODX_HAS_MODULE_GUARDS) || defined(ODX_TEST_HAS_SCOPE)
#define ODX_MOD_SCOPE 1
#include "ordatrix/odx_scope.h"
#else
#define ODX_MOD_SCOPE 0
#endif
#if !defined(ODX_HAS_MODULE_GUARDS) || defined(ODX_TEST_HAS_PERSIST)
#define ODX_MOD_PERSIST 1
#include "ordatrix/odx_persist.h"
#else
#define ODX_MOD_PERSIST 0
#endif
#if !defined(ODX_HAS_MODULE_GUARDS) || defined(ODX_TEST_HAS_OTA)
#define ODX_MOD_OTA 1
#include "ordatrix/odx_ota.h"
#else
#define ODX_MOD_OTA 0
#endif

void setUp(void) {}
void tearDown(void) {}

#if ODX_MOD_PERSIST
typedef struct {
    uint8_t slot[2][512];
    bool fail_read;
    bool fail_write;
    uint32_t custom_crc_hits;
} e_nv_t;

static odx_status_t e_nv_read(void *ctx, uint8_t s, uint32_t off, uint8_t *dst, size_t n) {
    e_nv_t *nv = (e_nv_t *)ctx;
    if (nv->fail_read || (s > 1U) || ((size_t)off + n > sizeof(nv->slot[0]))) { return ODX_ERR_IO; }
    memcpy(dst, nv->slot[s] + off, n);
    return ODX_OK;
}

static odx_status_t e_nv_ew(void *ctx, uint8_t s, const uint8_t *src, size_t n) {
    e_nv_t *nv = (e_nv_t *)ctx;
    if (nv->fail_write || (s > 1U) || (n > sizeof(nv->slot[0]))) { return ODX_ERR_IO; }
    memcpy(nv->slot[s], src, n);
    return ODX_OK;
}

static e_nv_t *g_crc_nv = NULL;
static uint32_t e_nv_crc(odx_crc_profile_t alg, const uint8_t *data, size_t len) {
    (void)alg;
    if (g_crc_nv != NULL) { g_crc_nv->custom_crc_hits++; }
    return odx_crc32c(data, len);
}

void test_persist_all_scalar_types_bounds_and_slot_corruption(void) {
    odx_link_entry_t entries[8];
    memset(entries, 0, sizeof(entries));
    bool b = true;
    int32_t i32 = -5;
    uint32_t u32 = 50U;
    int64_t i64 = -500;
    uint64_t u64 = 500ULL;
    float f32 = 1.25F;
    double f64 = 2.5;
    odx_link_val_t loi = {.type = ODX_VAL_I32, .v = {.i32 = -10}};
    odx_link_val_t hii = {.type = ODX_VAL_I32, .v = {.i32 = 10}};
    odx_link_val_t lou = {.type = ODX_VAL_U32, .v = {.u32 = 10U}};
    odx_link_val_t hiu = {.type = ODX_VAL_U32, .v = {.u32 = 100U}};
    odx_link_val_t loi64 = {.type = ODX_VAL_I64, .v = {.i64 = -1000}};
    odx_link_val_t hii64 = {.type = ODX_VAL_I64, .v = {.i64 = 1000}};
    odx_link_val_t lou64 = {.type = ODX_VAL_U64, .v = {.u64 = 10ULL}};
    odx_link_val_t hiu64 = {.type = ODX_VAL_U64, .v = {.u64 = 1000ULL}};
    odx_link_val_t lof = {.type = ODX_VAL_F32, .v = {.f32 = 0.0F}};
    odx_link_val_t hif = {.type = ODX_VAL_F32, .v = {.f32 = 5.0F}};
    odx_link_val_t lod = {.type = ODX_VAL_F64, .v = {.f64 = 0.0}};
    odx_link_val_t hid = {.type = ODX_VAL_F64, .v = {.f64 = 10.0}};

    odx_link_t lnk;
    memset(&lnk, 0, sizeof(lnk));
    lnk.cfg.entries = entries;
    lnk.cfg.entries_cap = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_link_param_bind_val(&lnk, 1U, "b", ODX_VAL_BOOL, &b, false, NULL, NULL, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_link_param_bind_val(&lnk, 2U, "i32", ODX_VAL_I32, &i32, true, &loi, &hii, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_link_param_bind_val(&lnk, 3U, "u32", ODX_VAL_U32, &u32, true, &lou, &hiu, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_link_param_bind_val(&lnk, 4U, "i64", ODX_VAL_I64, &i64, true, &loi64, &hii64, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_link_param_bind_val(&lnk, 5U, "u64", ODX_VAL_U64, &u64, true, &lou64, &hiu64, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_link_param_bind_val(&lnk, 6U, "f32", ODX_VAL_F32, &f32, true, &lof, &hif, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_link_param_bind_val(&lnk, 7U, "f64", ODX_VAL_F64, &f64, true, &lod, &hid, ODX_RW));

    e_nv_t nv;
    memset(&nv, 0xFF, sizeof(nv));
    nv.fail_read = false;
    nv.fail_write = false;
    nv.custom_crc_hits = 0U;
    g_crc_nv = &nv;
    uint8_t scratch[512];
    const odx_persist_nv_io_t nvio = {e_nv_read, e_nv_ew, e_nv_crc};
    odx_persist_cfg_t cfg = {&nvio, &nv, scratch, sizeof(scratch), sizeof(nv.slot[0])};
    odx_persist_t ps;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_persist_init(NULL, &cfg));
    cfg.scratch_cap = 32U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_persist_init(&ps, &cfg));
    cfg.scratch_cap = sizeof(scratch);
    cfg.slot_cap = 32U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_persist_init(&ps, &cfg));
    cfg.slot_cap = 64U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_init(&ps, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TOO_LARGE, odx_persist_save(&ps, &lnk));
    cfg.slot_cap = sizeof(nv.slot[0]);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_init(&ps, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_persist_save(&ps, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_save(&ps, &lnk));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_save(&ps, &lnk));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_save(&ps, &lnk));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_save(&ps, &lnk));
    TEST_ASSERT_TRUE(nv.custom_crc_hits >= 2U);

    b = false;
    i32 = 0;
    u32 = 0U;
    i64 = 0;
    u64 = 0ULL;
    f32 = 0.0F;
    f64 = 0.0;
    odx_persist_report_t rep;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_load(&ps, &lnk, &rep));
    TEST_ASSERT_EQUAL_UINT16(7U, rep.restored_count);
    TEST_ASSERT_EQUAL_DOUBLE(2.5, f64);

    i32 = 99;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_persist_save(&ps, &lnk));
    i32 = -5;
    u32 = 999U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_persist_save(&ps, &lnk));
    u32 = 50U;
    i64 = 9999;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_persist_save(&ps, &lnk));
    i64 = -500;
    u64 = 9999ULL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_persist_save(&ps, &lnk));
    u64 = 500ULL;
    f64 = NAN;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_persist_save(&ps, &lnk));
    f64 = 99.0;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_persist_save(&ps, &lnk));
    f64 = 2.5;

    nv.fail_read = true;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FOUND, odx_persist_load(&ps, &lnk, &rep));
    nv.fail_read = false;
    nv.fail_write = true;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_persist_save(&ps, &lnk));
    nv.fail_write = false;

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_persist_cmd_handler(NULL, 0));
    odx_persist_cmd_binding_t bad_bnd = {NULL, &lnk};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_persist_cmd_handler(&bad_bnd, 0));
}
#endif

#if ODX_MOD_SCOPE
void test_scope_all_scalar_types_and_guards(void) {
    uint8_t sbuf[2048];
    odx_scope_t sc;
    odx_scope_cfg_t scfg = {sbuf, sizeof(sbuf), 8U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_init(NULL, &scfg));
    scfg.sample_depth = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_init(&sc, &scfg));
    scfg.sample_depth = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_init(&sc, &scfg));

    bool vb = true;
    int32_t vi32 = -1;
    uint32_t vu32 = 2U;
    int64_t vi64 = -3;
    uint64_t vu64 = 4ULL;
    float vf32 = 1.5F;
    double vf64 = 2.5;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_add_channel(&sc, 1U, ODX_VAL_BOOL, &vb));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_add_channel(&sc, 2U, ODX_VAL_I32, &vi32));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_add_channel(&sc, 3U, ODX_VAL_U32, &vu32));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_add_channel(&sc, 4U, ODX_VAL_I64, &vi64));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_add_channel(&sc, 5U, ODX_VAL_U64, &vu64));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_add_channel(&sc, 6U, ODX_VAL_F32, &vf32));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_add_channel(&sc, 7U, ODX_VAL_F64, &vf64));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_add_channel(&sc, 8U, (odx_val_type_t)99, &vb));

    for (uint8_t idx = 0U; idx < 7U; ++idx) {
        odx_scope_trig_cfg_t tcfg = {ODX_SCOPE_TRIG_RISING, idx, -10.0, 10.0, 1U, 1U};
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_arm(&sc, &tcfg));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_tick(&sc, 10U));
    }
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_force_trigger(&sc));
    for (uint32_t t = 0U; t < 8U; ++t) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_tick(&sc, 20U + t));
    }
    uint8_t out[64];
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_INVALID_ARG, odx_scope_read_chunk(&sc, 0U, NULL, 1U));
    TEST_ASSERT_EQUAL_INT32(0, odx_scope_read_chunk(&sc, 99999U, out, sizeof(out)));
    TEST_ASSERT_TRUE(odx_scope_read_chunk(&sc, 0U, out, sizeof(out)) > 0);

    odx_scope_t sc0;
    memset(&sc0, 0, sizeof(sc0));
    odx_scope_trig_cfg_t t0 = {ODX_SCOPE_TRIG_RISING, 0U, -1.0, 1.0, 1U, 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_add_channel(&sc0, 1U, ODX_VAL_I32, &vi32));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_arm(&sc0, &t0));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_force_trigger(&sc0));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_tick(&sc0, 0U));
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_INVALID_ARG, odx_scope_read_chunk(&sc0, 0U, out, sizeof(out)));
    sc0.initialized = true;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_arm(&sc0, &t0)); /* channel_count == 0 */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_arm(&sc, &t0));               /* post_samples == 0 */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_force_trigger(&sc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_arm(&sc, &t0));
    sc.trig.channel_idx = 99U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_tick(&sc, 99U));
}
#endif

#if ODX_MOD_OTA
typedef struct {
    bool fail_erase;
    bool fail_write;
    uint32_t commits;
} e_ota_ctx_t;

static odx_status_t e_ota_erase(void *c, uint32_t sz) {
    (void)sz;
    return ((e_ota_ctx_t *)c)->fail_erase ? ODX_ERR_IO : ODX_OK;
}
static odx_status_t e_ota_write(void *c, uint32_t off, const uint8_t *d, size_t n) {
    (void)off;
    (void)d;
    (void)n;
    return ((e_ota_ctx_t *)c)->fail_write ? ODX_ERR_IO : ODX_OK;
}
static void e_ota_abort(void *c) { (void)c; }
static bool e_ota_verify(void *c, uint32_t img_sz, uint32_t crc, const uint8_t *sha) {
    (void)c;
    (void)crc;
    (void)sha;
    return img_sz > 0U;
}
static void e_ota_commit(void *c, uint32_t img_sz, uint32_t crc) {
    (void)img_sz;
    (void)crc;
    ((e_ota_ctx_t *)c)->commits++;
}

void test_ota_io_failures_and_header_guards(void) {
    e_ota_ctx_t ctx = {true, false, 0U};
    const odx_ota_flash_io_t fio = {e_ota_erase, e_ota_write, e_ota_abort};
    odx_ota_cfg_t cfg = {&fio, &ctx, 512U, false, e_ota_verify, NULL, NULL, NULL, &ctx, e_ota_commit, &ctx};
    odx_ota_t ota;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_init(&ota, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_reset(NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_commit_cmd_handler(NULL, 0));

    uint8_t pkt[32];
    memset(pkt, 0x11, sizeof(pkt));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_ota_on_chunk(&ota, 1U, 0U, pkt, 16U));
    TEST_ASSERT_EQUAL_INT(ODX_OTA_STATE_ABORTED, ota.state);

    ctx.fail_erase = false;
    ctx.fail_write = true;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_ota_on_chunk(&ota, 1U, 0U, pkt, 16U));
    TEST_ASSERT_EQUAL_INT(ODX_OTA_STATE_ABORTED, ota.state);

    ctx.fail_write = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_on_chunk(&ota, 1U, 0U, pkt, 16U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BLOB_OFFSET, odx_ota_on_chunk(&ota, 1U, 999U, pkt, 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_on_chunk(&ota, 1U, 0U, pkt, 16U));
    uint8_t big_chunk[600];
    memset(big_chunk, 0x22, sizeof(big_chunk));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TOO_LARGE, odx_ota_on_chunk(&ota, 1U, 16U, big_chunk, sizeof(big_chunk)));

    /* Auto-commit path (require_sbo_commit = false), incomplete/bad-crc/bind guards */
    uint32_t pcrc = odx_crc32c(pkt, 16U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_on_commit(NULL, 1U, 0U, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_on_chunk(&ota, 1U, 0U, pkt, 8U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INCOMPLETE, odx_ota_on_commit(&ota, 1U, 16U, pcrc));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BLOB_STATE, odx_ota_on_commit(&ota, 1U, 16U, pcrc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_on_chunk(&ota, 1U, 0U, pkt, 16U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_CRC, odx_ota_on_commit(&ota, 1U, 16U, pcrc ^ 0x55U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_on_chunk(&ota, 1U, 0U, pkt, 16U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_on_commit(&ota, 1U, 16U, pcrc));
    TEST_ASSERT_EQUAL_INT(ODX_OTA_STATE_COMMITTED, ota.state);
    TEST_ASSERT_EQUAL_UINT32(1U, ctx.commits);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BLOB_STATE, odx_ota_on_commit(&ota, 1U, 16U, pcrc));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_bind_link(NULL, NULL, 1U, "x"));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_bind_commit_cmd(NULL, NULL, 2U, "y"));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_bind(NULL, NULL, "x", ODX_MODE_READ_WRITE));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_bind_commit(NULL, NULL, "y"));
    TEST_ASSERT_NOT_NULL(odx_ota_blob_sink());

    /* Bound link BLOB total_len > max_image_size, BUF_SINGLE > max_image_size, and expected_size mismatch */
    odx_link_t blink;
    odx_link_entry_t bents[8];
    odx_link_cfg_t blc;
    odx_link_cfg_init(&blc, 1U, 1U);
    blc.entries = bents;
    blc.entries_cap = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&blink, &blc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_reset(&ota));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_bind(&ota, &blink, "ota_b", ODX_MODE_READ_WRITE));
    uint16_t bid = odx_link_name_id("ota_b");
    blink.rx_xfer.active = true;
    blink.rx_xfer.is_blob_sink = true;
    blink.rx_xfer.entry_id = bid;
    blink.rx_xfer.total_len = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_on_chunk(&ota, bid, 0U, pkt, 4U));
    blink.rx_xfer.total_len = 1024U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TOO_LARGE, odx_ota_on_chunk(&ota, bid, 0U, pkt, 4U));
    blink.rx_xfer.total_len = 32U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_on_chunk(&ota, bid, 0U, pkt, 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INCOMPLETE, odx_ota_on_commit(&ota, bid, 4U, 0U));
    blink.rx_xfer.active = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_reset(&ota));
    uint8_t huge[600];
    memset(huge, 0x33, sizeof(huge));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TOO_LARGE, odx_ota_on_chunk(&ota, bid, 0U, huge, sizeof(huge)));

    /* Flat C11 odx_buf / odx_blob / odx_send / odx_send_reader branch coverage */
    uint32_t pv = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_param(&blink, &pv, "p_x", ODX_MODE_READ_WRITE));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_buf(&blink, NULL, huge, 8U, ODX_MODE_READ_WRITE, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_blob(&blink, "bad_b", ODX_MODE_SBO, NULL, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_send(&blink, NULL, huge, 4U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_send(&blink, "", huge, 4U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_send_reader(&blink, "", 4U, NULL, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_buf(&blink, "b_ro", NULL, 0U, ODX_MODE_READ_ONLY, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_send(&blink, "p_x", huge, 4U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_send(&blink, "b_ro", huge, 4U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_send_reader(&blink, "ota_b", 4U, NULL, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_flat(&blink, "s_zero", ODX_VAL_I32, &pv, 0U, 0U, ODX_MODE_FAST));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_stream_rx(&blink, &pv, "s_rx_z"));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_stream_rx(&blink, &pv, "s_rx_z"));

    /* Long xfer poll_tx + odx_scope_send / odx_persist_bind / odx_ota_bind guard branches */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_bind(&ota, &blink, "ota_sbo", ODX_MODE_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_bind_commit(&ota, &blink, "ota_c"));
    ota.state = ODX_OTA_STATE_ABORTED;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BLOB_STATE, odx_ota_on_chunk(&ota, bid, 4U, pkt, 4U));
#if ODX_MOD_SCOPE
    odx_scope_t sc_idle;
    memset(&sc_idle, 0, sizeof(sc_idle));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_send(NULL, &blink, "s", NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_send(&sc_idle, NULL, "s", NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_send(&sc_idle, &blink, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_send(&sc_idle, &blink, "s", NULL, NULL));
#endif
#if ODX_MOD_PERSIST
    odx_persist_t pst_uninit;
    odx_persist_cmd_binding_t pbind;
    memset(&pst_uninit, 0, sizeof(pst_uninit));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_persist_bind(NULL, &pst_uninit, &blink, "p", ODX_MODE_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_persist_bind(&pbind, NULL, &blink, "p", ODX_MODE_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_persist_bind(&pbind, &pst_uninit, &blink, "p", ODX_MODE_SBO));
    pst_uninit.initialized = true;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_persist_bind(&pbind, &pst_uninit, NULL, "p", ODX_MODE_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_persist_bind(&pbind, &pst_uninit, &blink, NULL, ODX_MODE_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_bind(&pbind, &pst_uninit, &blink, "p_ok", ODX_MODE_SBO));
#endif
}
#endif

#if ODX_MOD_PERSIST
static odx_status_t pe_stale_read(void *c, uint8_t s, uint32_t off, uint8_t *dst, size_t len) {
    e_nv_t *nv = (e_nv_t *)c;
    memcpy(dst, &nv->slot[s][off], len);
    return ODX_OK;
}
static odx_status_t pe_ok_write(void *c, uint8_t s, const uint8_t *src, size_t len) {
    memcpy(&((e_nv_t *)c)->slot[s][0], src, len);
    return ODX_OK;
}
static odx_status_t pe_stale_write(void *c, uint8_t s, const uint8_t *src, size_t len) {
    (void)c;
    (void)s;
    (void)src;
    (void)len;
    return ODX_OK; /* Intentionally drop write so readback sees older valid generation! */
}

static void test_persist_nolim_bool_nan_and_gen_mismatch(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    static uint8_t rx[1024], tx[1024], scratch[512];
    odx_link_entry_t ents[8];
    odx_link_t lnk;
    odx_link_cfg_t lc;
    odx_link_cfg_init(&lc, 1U, 10U);
    lc.pipe_io = &bus.pipe_io_a;
    lc.pipe_io_ctx = &bus.ctx_a;
    lc.pipe_rx_buf = rx;
    lc.pipe_rx_buf_cap = sizeof(rx);
    lc.pipe_tx_buf = tx;
    lc.pipe_tx_buf_cap = sizeof(tx);
    lc.entries = ents;
    lc.entries_cap = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &lc));

    int32_t vi32 = 12;
    int64_t vi64 = -34;
    uint64_t vu64 = 56ULL;
    float vf32 = 1.5F;
    double vf64 = 2.5;
    bool vb = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i32(&lnk, 1U, "i32", &vi32, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i64(&lnk, 2U, "i64", &vi64, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_u64(&lnk, 3U, "u64", &vu64, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_f32(&lnk, 4U, "f32", &vf32, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_f64(&lnk, 5U, "f64", &vf64, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_bool(&lnk, 6U, "b", &vb, ODX_RW));

    e_nv_t nv;
    memset(&nv, 0, sizeof(nv));
    odx_persist_nv_io_t nvio = {pe_stale_read, pe_ok_write, NULL};
    odx_persist_cfg_t pc = {&nvio, &nv, scratch, sizeof(scratch), 512U};
    odx_persist_t ps;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_init(&ps, &pc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_save(&ps, &lnk));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_save(&ps, &lnk)); /* populates both slots A & B */
    odx_persist_report_t rep;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_load(&ps, &lnk, &rep));

    /* Test generation mismatch when silent write drop leaves older valid generation on NV */
    odx_persist_nv_io_t drop_io = {pe_stale_read, pe_stale_write, NULL};
    pc.nv_io = &drop_io;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_init(&ps, &pc));
    ps.last_generation = 2U;
    ps.last_slot = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_CRC, odx_persist_save(&ps, &lnk));
}
#endif

int main(void) {
    UNITY_BEGIN();
#if ODX_MOD_PERSIST
    RUN_TEST(test_persist_all_scalar_types_bounds_and_slot_corruption);
    RUN_TEST(test_persist_nolim_bool_nan_and_gen_mismatch);
#endif
#if ODX_MOD_SCOPE
    RUN_TEST(test_scope_all_scalar_types_and_guards);
#endif
#if ODX_MOD_OTA
    RUN_TEST(test_ota_io_failures_and_header_guards);
#endif
    return UNITY_END();
}
