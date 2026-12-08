/* SPDX-License-Identifier: Apache-2.0 */
#include <stdlib.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ordatrix/odx_arq.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_link.h"
#include "ordatrix/odx_ota.h"
#include "ordatrix/odx_persist.h"
#include "ordatrix/odx_router.h"
#include "ordatrix/odx_rs485.h"
#include "ordatrix/odx_scope.h"
#include "ordatrix/odx_xfer.h"

#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

typedef struct {
    odx_status_t erase_rc;
    odx_status_t write_rc;
    int abort_cnt;
    bool verify_ok;
    bool hash_ok;
    int commit_cnt;
} ota_mock_t;

static odx_status_t ota_erase(void *ctx, uint32_t sz) {
    (void)sz;
    return ((ota_mock_t *)ctx)->erase_rc;
}
static odx_status_t ota_write(void *ctx, uint32_t off, const uint8_t *d, size_t n) {
    (void)off;
    (void)d;
    (void)n;
    return ((ota_mock_t *)ctx)->write_rc;
}
static void ota_abort(void *ctx) { ((ota_mock_t *)ctx)->abort_cnt++; }
static bool ota_verify(void *ctx, uint32_t img_sz, uint32_t crc, const uint8_t *sha256_or_null) {
    (void)img_sz;
    (void)crc;
    const ota_mock_t *m = (const ota_mock_t *)ctx;
    return m->verify_ok && ((sha256_or_null == NULL) || m->hash_ok);
}
static void ota_hbegin(void *ctx) { (void)ctx; }
static void ota_hupd(void *ctx, const uint8_t *d, size_t n) {
    (void)ctx;
    (void)d;
    (void)n;
}
static void ota_hfin(void *ctx, uint8_t out[32]) { memset(out, ((ota_mock_t *)ctx)->hash_ok ? 0x5AU : 0xA5U, 32U); }
static void ota_commit(void *ctx, uint32_t img_sz, uint32_t crc) {
    (void)img_sz;
    (void)crc;
    ((ota_mock_t *)ctx)->commit_cnt++;
}

static void test_ota_validation(void) {
    ota_mock_t m = {ODX_OK, ODX_OK, 0, true, true, 0};
    odx_ota_flash_io_t fio = {ota_erase, ota_write, ota_abort};
    odx_ota_t ota;
    odx_ota_cfg_t cfg;
    uint8_t img[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    uint32_t icrc = odx_crc32c(img, sizeof(img));

    memset(&cfg, 0, sizeof(cfg));
    cfg.flash_io = &fio;
    cfg.flash_ctx = &m;
    cfg.max_image_size = 256U;
    cfg.on_commit = ota_commit;
    cfg.app_ctx = &m;
    TEST_ASSERT(odx_ota_init(NULL, &cfg) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_ota_init(&ota, NULL) == ODX_ERR_INVALID_ARG);
    /* verify_image == NULL without hash hooks succeeds (external bootloader mode) */
    TEST_ASSERT(odx_ota_init(&ota, &cfg) == ODX_OK);
    for (int i = 0; i < 8; ++i) {
        odx_ota_cfg_t bad = cfg;
        odx_ota_flash_io_t bf = fio;
        if (i == 0) bad.flash_io = NULL;
        if (i == 1) {
            bf.erase = NULL;
            bad.flash_io = &bf;
        }
        if (i == 2) {
            bf.write = NULL;
            bad.flash_io = &bf;
        }
        if (i == 3) {
            bf.abort = NULL;
            bad.flash_io = &bf;
        }
        if (i == 4) {
            bad.hash_begin = ota_hbegin;
            bad.hash_update = ota_hupd;
            bad.hash_finish = ota_hfin; /* missing verify_image */
        }
        if (i == 5) bad.max_image_size = 0U;
        if (i == 6) {
            bad.verify_image = ota_verify;
            bad.hash_begin = ota_hbegin;
        }
        if (i == 7) {
            bad.verify_image = ota_verify;
            bad.hash_begin = ota_hbegin;
            bad.hash_update = ota_hupd;
        }
        TEST_ASSERT(odx_ota_init(&ota, &bad) == ODX_ERR_INVALID_ARG);
    }
    cfg.verify_image = ota_verify;
    cfg.crypto_ctx = &m;
    cfg.hash_begin = ota_hbegin;
    cfg.hash_update = ota_hupd;
    cfg.hash_finish = ota_hfin;
    cfg.require_sbo_commit = true;

    TEST_ASSERT(odx_ota_init(&ota, &cfg) == ODX_OK);
    uint8_t big[300];
    memset(big, 0x11, sizeof(big));
    TEST_ASSERT(odx_ota_on_chunk(&ota, 1U, 0U, big, sizeof(big)) == ODX_ERR_TOO_LARGE);
    TEST_ASSERT(ota.stats.size_rejections == 1U);

    TEST_ASSERT(odx_ota_init(&ota, &cfg) == ODX_OK);
    TEST_ASSERT(odx_ota_on_commit(NULL, 1U, 8U, 0U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_ota_on_chunk(&ota, 1U, 0U, img, sizeof(img)) == ODX_OK);
    TEST_ASSERT(odx_ota_on_commit(&ota, 1U, 999U, icrc) == ODX_ERR_INCOMPLETE);
    /* Re-run and finish into VERIFIED, then hit VERIFIED rejection + reset dirty + hash mismatch */
    TEST_ASSERT(odx_ota_init(&ota, &cfg) == ODX_OK);
    TEST_ASSERT(odx_ota_on_chunk(&ota, 1U, 0U, img, sizeof(img)) == ODX_OK);
    TEST_ASSERT(odx_ota_on_commit(&ota, 1U, sizeof(img), icrc) == ODX_OK);
    TEST_ASSERT(ota.image_size == sizeof(img));
    TEST_ASSERT(ota.image_crc32c == icrc);
    TEST_ASSERT(odx_ota_commit_cmd_handler(NULL, 0) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_ota_on_commit(&ota, 1U, sizeof(img), icrc) == ODX_ERR_BLOB_STATE);
    TEST_ASSERT(odx_ota_commit_cmd_handler(&ota, 0) == ODX_OK);
    TEST_ASSERT(m.commit_cnt == 1);
    TEST_ASSERT(odx_ota_on_commit(&ota, 1U, sizeof(img), icrc) == ODX_ERR_BLOB_STATE);
    TEST_ASSERT(odx_ota_reset(&ota) == ODX_OK);
    m.hash_ok = false;
    TEST_ASSERT(odx_ota_on_chunk(&ota, 1U, 0U, img, sizeof(img)) == ODX_OK);
    TEST_ASSERT(odx_ota_on_commit(&ota, 1U, sizeof(img), icrc) == ODX_ERR_ACCESS_DENIED);
    TEST_ASSERT(ota.stats.auth_failures == 1U);
    TEST_ASSERT(m.abort_cnt > 0);
}

static void test_scope_validation(void) {
    uint8_t sbuf[1024];
    odx_scope_t sc;
    odx_scope_cfg_t cfg = {sbuf, sizeof(sbuf), 8U};
    bool vb = true;
    int32_t vi32 = 1;
    uint32_t vu32 = 2U;
    int64_t vi64 = 3;
    uint64_t vu64 = 4U;
    float vf32 = 1.5f;
    double vf64 = 2.5;
    odx_scope_trig_cfg_t tr;

    TEST_ASSERT(odx_scope_init(NULL, &cfg) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_scope_init(&sc, NULL) == ODX_ERR_INVALID_ARG);
    for (int i = 0; i < 4; ++i) {
        odx_scope_cfg_t bad = cfg;
        if (i == 0) bad.sample_buf = NULL;
        if (i == 1) bad.sample_depth = 1U;
        if (i == 2) bad.sample_buf_cap = 4U;
        if (i == 3) bad.sample_buf_cap = 0U;
        TEST_ASSERT(odx_scope_init(&sc, &bad) == ODX_ERR_INVALID_ARG);
    }
    TEST_ASSERT(odx_scope_init(&sc, &cfg) == ODX_OK);
    TEST_ASSERT(odx_scope_add_channel(NULL, 1U, ODX_VAL_I32, &vi32) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_scope_add_channel(&sc, 1U, ODX_VAL_I32, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_scope_add_channel(&sc, 1U, (odx_val_type_t)99, &vi32) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_scope_add_channel(&sc, 1U, ODX_VAL_BOOL, &vb) == ODX_OK);
    TEST_ASSERT(odx_scope_add_channel(&sc, 2U, ODX_VAL_I32, &vi32) == ODX_OK);
    TEST_ASSERT(odx_scope_add_channel(&sc, 3U, ODX_VAL_U32, &vu32) == ODX_OK);
    TEST_ASSERT(odx_scope_add_channel(&sc, 4U, ODX_VAL_I64, &vi64) == ODX_OK);
    TEST_ASSERT(odx_scope_add_channel(&sc, 5U, ODX_VAL_U64, &vu64) == ODX_OK);
    TEST_ASSERT(odx_scope_add_channel(&sc, 6U, ODX_VAL_F32, &vf32) == ODX_OK);
    TEST_ASSERT(odx_scope_add_channel(&sc, 7U, ODX_VAL_F64, &vf64) == ODX_OK);
    TEST_ASSERT(odx_scope_add_channel(&sc, 8U, ODX_VAL_F64, &vf64) == ODX_OK);
    TEST_ASSERT(odx_scope_add_channel(&sc, 9U, ODX_VAL_I32, &vi32) == ODX_ERR_BUFFER_TOO_SMALL);

    memset(&tr, 0, sizeof(tr));
    tr.mode = ODX_SCOPE_TRIG_WINDOW_OUT;
    tr.channel_idx = 6U;
    tr.thresh_a = 0.0;
    tr.thresh_b = 2.0;
    tr.decimation = 1U;
    tr.pre_trigger_samples = 0U;
    TEST_ASSERT(odx_scope_arm(NULL, &tr) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_scope_arm(&sc, NULL) == ODX_ERR_INVALID_ARG);
    tr.decimation = 0U;
    TEST_ASSERT(odx_scope_arm(&sc, &tr) == ODX_ERR_INVALID_ARG);
    tr.decimation = 1U;
    tr.pre_trigger_samples = 8U;
    TEST_ASSERT(odx_scope_arm(&sc, &tr) == ODX_ERR_INVALID_ARG);
    tr.pre_trigger_samples = 0U;
    tr.thresh_a = 5.0;
    TEST_ASSERT(odx_scope_arm(&sc, &tr) == ODX_ERR_INVALID_ARG);
    tr.thresh_a = 0.0;
    tr.mode = (odx_scope_trig_mode_t)99;
    TEST_ASSERT(odx_scope_arm(&sc, &tr) == ODX_ERR_INVALID_ARG);
    tr.mode = ODX_SCOPE_TRIG_WINDOW_OUT;
    TEST_ASSERT(odx_scope_arm(&sc, &tr) == ODX_OK);
    TEST_ASSERT(odx_scope_add_channel(&sc, 10U, ODX_VAL_I32, &vi32) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_scope_export_size(&sc) == 0U);
    uint8_t rdbuf[16];
    TEST_ASSERT(odx_scope_read_chunk(&sc, 0U, rdbuf, sizeof(rdbuf)) < 0);
    odx_link_t dummy_lnk;
    memset(&dummy_lnk, 0, sizeof(dummy_lnk));
    TEST_ASSERT(odx_scope_send_via_link(&sc, &dummy_lnk, 1U, NULL, NULL) == ODX_ERR_INVALID_ARG);
    vf64 = 10.0;
    TEST_ASSERT(odx_scope_tick(NULL, 1U) == ODX_ERR_INVALID_ARG);
    for (uint32_t t = 0; t < 10U; ++t) {
        (void)odx_scope_tick(&sc, t);
    }
    TEST_ASSERT(odx_scope_export_size(&sc) > 0U);
    TEST_ASSERT(odx_scope_read_chunk(NULL, 0U, rdbuf, sizeof(rdbuf)) < 0);
    TEST_ASSERT(odx_scope_read_chunk(&sc, 0U, NULL, sizeof(rdbuf)) < 0);
    TEST_ASSERT(odx_scope_send_via_link(NULL, &dummy_lnk, 1U, NULL, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_scope_send_via_link(&sc, NULL, 1U, NULL, NULL) == ODX_ERR_INVALID_ARG);
    /* Force post_remaining == 0 branch with pre_trigger_samples = depth - 1 */
    tr.pre_trigger_samples = 7U;
    tr.mode = ODX_SCOPE_TRIG_MANUAL;
    vf64 = 1.0;
    TEST_ASSERT(odx_scope_arm(&sc, &tr) == ODX_OK);
    for (uint32_t t = 0; t < 8U; ++t) {
        TEST_ASSERT(odx_scope_tick(&sc, t) == ODX_OK);
    }
    TEST_ASSERT(odx_scope_force_trigger(&sc) == ODX_OK);
    TEST_ASSERT(odx_scope_tick(&sc, 99U) == ODX_OK);
    TEST_ASSERT(sc.state == ODX_SCOPE_STATE_CAPTURED);
}

typedef struct {
    uint8_t slots[2][512];
    bool valid[2];
    odx_status_t read_rc;
    odx_status_t write_rc;
} persist_nv_t;

static odx_status_t p_read(void *ctx, uint8_t slot, uint32_t off, uint8_t *dst, size_t len) {
    persist_nv_t *nv = (persist_nv_t *)ctx;
    if (nv->read_rc != ODX_OK) return nv->read_rc;
    if ((slot > 1U) || ((off + len) > 512U)) return ODX_ERR_INVALID_ARG;
    memcpy(dst, nv->slots[slot] + off, len);
    return ODX_OK;
}
static odx_status_t p_write(void *ctx, uint8_t slot, const uint8_t *src, size_t len) {
    persist_nv_t *nv = (persist_nv_t *)ctx;
    if (nv->write_rc != ODX_OK) return nv->write_rc;
    if ((slot > 1U) || (len > 512U)) return ODX_ERR_INVALID_ARG;
    memcpy(nv->slots[slot], src, len);
    nv->valid[slot] = true;
    return ODX_OK;
}
static uint32_t p_crc(odx_crc_profile_t alg, const uint8_t *d, size_t n) { return odx_crc_compute(alg, d, n); }

static void test_persist_validation(void) {
    persist_nv_t nv;
    uint8_t scratch[512];
    odx_persist_t ps;
    odx_persist_nv_io_t nvio = {p_read, p_write, p_crc};
    odx_persist_cfg_t pcfg = {&nvio, &nv, scratch, sizeof(scratch), 512U};
    memset(&nv, 0, sizeof(nv));
    TEST_ASSERT(odx_persist_init(NULL, &pcfg) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_persist_init(&ps, NULL) == ODX_ERR_INVALID_ARG);
    for (int i = 0; i < 7; ++i) {
        odx_persist_cfg_t bad = pcfg;
        odx_persist_nv_io_t bn = nvio;
        if (i == 0) bad.nv_io = NULL;
        if (i == 1) {
            bn.read = NULL;
            bad.nv_io = &bn;
        }
        if (i == 2) {
            bn.erase_write = NULL;
            bad.nv_io = &bn;
        }
        if (i == 3) bad.scratch_buf = NULL;
        if (i == 4) bad.scratch_cap = 16U;
        if (i == 5) bad.slot_cap = 16U;
        if (i == 6) bad.slot_cap = 1024U;
        TEST_ASSERT(odx_persist_init(&ps, &bad) == ODX_ERR_INVALID_ARG);
    }
    TEST_ASSERT(odx_persist_init(&ps, &pcfg) == ODX_OK);

    odx_link_entry_t ents[10];
    odx_link_cfg_t lcfg;
    odx_link_t lnk;
    odx_link_cfg_init(&lcfg, 1U, 100U);
    lcfg.entries = ents;
    lcfg.entries_cap = 10U;
    TEST_ASSERT(odx_link_init(&lnk, &lcfg) == ODX_OK);
    bool vb = true;
    int32_t vi32 = 5;
    uint32_t vu32 = 5U;
    int64_t vi64 = 5;
    uint64_t vu64 = 5U;
    float vf32 = 5.0f;
    double vf64 = 5.0;
    TEST_ASSERT(odx_link_param_reg_bool(&lnk, 1U, "pb", &vb, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_bind_i32(&lnk, 2U, "pi32", &vi32, 0, 10, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_bind_u32(&lnk, 3U, "pu32", &vu32, 0U, 10U, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_bind_i64(&lnk, 4U, "pi64", &vi64, 0, 10, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_bind_u64(&lnk, 5U, "pu64", &vu64, 0U, 10U, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_bind_f32(&lnk, 6U, "pf32", &vf32, 0.0f, 10.0f, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_bind_f64(&lnk, 7U, "pf64", &vf64, 0.0, 10.0, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_reg_f64(&lnk, 8U, "p_nolim", &vf64, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_reg_i32(&lnk, 9U, "p_ro", &vi32, ODX_RO) == ODX_OK);
    TEST_ASSERT(odx_persist_save(NULL, &lnk) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_persist_save(&ps, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_persist_load(NULL, &lnk, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_persist_load(&ps, NULL, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_persist_save(&ps, &lnk) == ODX_OK);
    /* Re-init with tight limits on high/low to trigger bounds skips on all 7 scalar types */
    TEST_ASSERT(odx_link_init(&lnk, &lcfg) == ODX_OK);
    TEST_ASSERT(odx_link_param_reg_bool(&lnk, 1U, "pb", &vb, ODX_RW) == ODX_OK);
    ents[0].flags |= ODX_LINK_LIMITS;
    ents[0].min_val.v.b = false;
    ents[0].max_val.v.b = false;
    TEST_ASSERT(odx_link_param_bind_i32(&lnk, 2U, "pi32", &vi32, 10, 20, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_bind_u32(&lnk, 3U, "pu32", &vu32, 10U, 20U, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_bind_i64(&lnk, 4U, "pi64", &vi64, 10, 20, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_bind_u64(&lnk, 5U, "pu64", &vu64, 10U, 20U, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_bind_f32(&lnk, 6U, "pf32", &vf32, 10.0f, 20.0f, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_bind_f64(&lnk, 7U, "pf64", &vf64, 10.0, 20.0, ODX_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_reg_f64(&lnk, 8U, "p_nolim", &vf64, ODX_RW) == ODX_OK);
    odx_persist_report_t rep;
    TEST_ASSERT(odx_persist_load(&ps, &lnk, &rep) == ODX_OK);
    TEST_ASSERT(rep.skipped_count == 7U && rep.restored_count == 1U);
    /* Corrupt record val_type=99 + low-bounds (> max) skips across all 7 scalar types */
    uint8_t *slotp = nv.slots[ps.last_slot];
    uint32_t plen_s = (uint32_t)slotp[20] | ((uint32_t)slotp[21] << 8U);
    slotp[ODX_PERSIST_HDR_SIZE + 2U] = 99U;
    odx_le_write_u32(slotp + ODX_PERSIST_HDR_SIZE + plen_s, odx_crc32c(slotp, ODX_PERSIST_HDR_SIZE + plen_s));
    (void)odx_persist_load(&ps, &lnk, &rep);
    odx_persist_cmd_binding_t b = {NULL, &lnk};
    TEST_ASSERT(odx_persist_cmd_handler(NULL, 0) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_persist_cmd_handler(&b, 0) == ODX_ERR_INVALID_ARG);
    b.persist = &ps;
    b.link = NULL;
    TEST_ASSERT(odx_persist_cmd_handler(&b, 0) == ODX_ERR_INVALID_ARG);
    b.link = &lnk;
    TEST_ASSERT(odx_persist_cmd_handler(&b, 0) == ODX_ERR_OUT_OF_RANGE);
    vb = false;
    vi32 = 15;
    vu32 = 15U;
    vi64 = 15;
    vu64 = 15U;
    vf32 = 15.0f;
    vf64 = 15.0;
    TEST_ASSERT(odx_persist_cmd_handler(&b, 0) == ODX_OK);
    TEST_ASSERT(odx_persist_cmd_handler(&b, 1) == ODX_OK);
}

typedef struct {
    int32_t send_rc;
    uint32_t tick;
    uint8_t wire[1024];
    size_t wire_len;
    int err_cnt;
    size_t rx_len;
} arq_io_t;

static int32_t arq_send(void *ctx, const uint8_t *d, uint16_t n) {
    arq_io_t *io = (arq_io_t *)ctx;
    if (io->send_rc < 0) return io->send_rc;
    if (io->send_rc == 0 && n > 0U && ((io->wire_len + n) <= sizeof(io->wire))) {
        memcpy(io->wire + io->wire_len, d, n);
        io->wire_len += n;
    }
    return (int32_t)n;
}
static uint32_t arq_tick(void *ctx) { return ((arq_io_t *)ctx)->tick; }
static void arq_rx(void *ctx, const uint8_t *d, size_t n) {
    (void)d;
    ((arq_io_t *)ctx)->rx_len += n;
}
static void arq_err(void *ctx, odx_status_t st) {
    (void)st;
    ((arq_io_t *)ctx)->err_cnt++;
}

static void test_arq_validation(void) {
    arq_io_t io = {0, 10U, {0}, 0U, 0, 0U};
    odx_pipe_io_t pio = {arq_send, arq_tick, NULL};
    uint8_t txslots[8 * 32], rxslots[8 * 32], rrx[256], rtx[128];
    odx_arq_t a;
    odx_arq_cfg_t cfg;
    odx_arq_cfg_init(&cfg);
    cfg.raw_io = &pio;
    cfg.raw_io_ctx = &io;
    cfg.on_deliver_bytes = arq_rx;
    cfg.on_error = arq_err;
    cfg.app_ctx = &io;
    cfg.tx_slots_buf = txslots;
    cfg.tx_slots_cap = sizeof(txslots);
    cfg.rx_slots_buf = rxslots;
    cfg.rx_slots_cap = sizeof(rxslots);
    cfg.raw_rx_buf = rrx;
    cfg.raw_rx_cap = sizeof(rrx);
    cfg.raw_tx_buf = rtx;
    cfg.raw_tx_cap = sizeof(rtx);
    cfg.window_size = 2U;
    cfg.slot_mtu = 32U;
    cfg.crc_profile = ODX_CRC32C;
    cfg.epoch_id = 0x1111U;
    cfg.ack_delay_ms = 5U;
    cfg.max_retries = 1U;

    for (int i = 0; i < 8; ++i) {
        odx_arq_cfg_t b = cfg;
        if (i == 0) b.tx_slots_buf = NULL;
        if (i == 1) b.rx_slots_cap = 2U;
        if (i == 2) b.raw_rx_buf = NULL;
        if (i == 3) b.raw_tx_buf = NULL;
        if (i == 4) b.raw_rx_cap = 8U;
        if (i == 5) b.raw_tx_cap = 8U;
        if (i == 6) b.slot_mtu = 4096U;
        if (i == 7) b.tx_slots_cap = 4U;
        TEST_ASSERT(odx_arq_init(&a, &b) == ODX_ERR_INVALID_ARG);
    }
    TEST_ASSERT(odx_arq_init(&a, &cfg) == ODX_OK);
    TEST_ASSERT(odx_arq_send_reset(NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_arq_write(NULL, (const uint8_t *)"x", 1U) == (int32_t)ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_arq_write(&a, NULL, 1U) == (int32_t)ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_arq_feed_raw(NULL, (const uint8_t *)"x", 1U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_arq_feed_raw(&a, NULL, 1U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_arq_poll(NULL, 10U) == ODX_ERR_INVALID_ARG);
    odx_arq_stats_t stv;
    TEST_ASSERT(odx_arq_get_stats(NULL, &stv) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_arq_get_stats(&a, NULL) == ODX_ERR_INVALID_ARG);

    /* TX_BUSY -> pending_tx + retry abort -> on_error */
    io.send_rc = (int32_t)ODX_ERR_TX_BUSY;
    TEST_ASSERT(odx_arq_write(&a, (const uint8_t *)"hi", 2U) == 2);
    TEST_ASSERT(odx_arq_poll(&a, 20U) == ODX_OK);
    io.send_rc = (int32_t)ODX_ERR_IO;
    TEST_ASSERT(odx_arq_poll(&a, 30U) == ODX_ERR_IO);
    io.send_rc = 0;
    TEST_ASSERT(odx_arq_poll(&a, 50U) == ODX_OK);
    TEST_ASSERT(odx_arq_poll(&a, 300U) == ODX_OK);
    TEST_ASSERT(odx_arq_poll(&a, 600U) == ODX_OK);
    TEST_ASSERT(io.err_cnt == 1);
    TEST_ASSERT(odx_arq_get_stats(&a, &stv) == ODX_OK);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_ota_validation);
    RUN_TEST(test_scope_validation);
    RUN_TEST(test_persist_validation);
    RUN_TEST(test_arq_validation);
    return UNITY_END();
}
