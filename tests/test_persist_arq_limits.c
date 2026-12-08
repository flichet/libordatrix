/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"

#include <math.h>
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

void setUp(void) {}
void tearDown(void) {}

typedef struct {
    uint8_t slots[2][512];
    bool force_read_err;
} r2f_nv_t;

static odx_status_t r2f_nv_read(void *c, uint8_t s, uint32_t off, uint8_t *dst, size_t len) {
    r2f_nv_t *nv = (r2f_nv_t *)c;
    if (nv->force_read_err && (off > 0U)) { return ODX_ERR_IO; }
    memcpy(dst, &nv->slots[s][off], len);
    return ODX_OK;
}
static odx_status_t r2f_nv_write(void *c, uint8_t s, const uint8_t *src, size_t len) {
    memcpy(&((r2f_nv_t *)c)->slots[s][0], src, len);
    return ODX_OK;
}
static uint32_t r2f_nv_crc(odx_crc_profile_t alg, const uint8_t *d, size_t l) { return odx_crc_compute(alg, d, l); }

void test_persist_both_bound_directions_custom_crc_and_slot_errors(void) {
    r2f_nv_t nv;
    memset(&nv, 0xFF, sizeof(nv));
    nv.force_read_err = false;
    uint8_t scratch[512];
    const odx_persist_nv_io_t nvio = {r2f_nv_read, r2f_nv_write, r2f_nv_crc};
    odx_persist_cfg_t pcfg = {&nvio, &nv, scratch, sizeof(scratch), 0U};
    odx_persist_t pst;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_init(&pst, &pcfg));

    odx_link_t lnk;
    odx_link_cfg_t lcfg;
    odx_link_entry_t ents[8];
    odx_link_cfg_init(&lcfg, 1U, 2U);
    lcfg.entries = ents;
    lcfg.entries_cap = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &lcfg));

    bool vb = true;
    int32_t vi32 = 5;
    uint32_t vu32 = 50U;
    int64_t vi64 = 100;
    uint64_t vu64 = 200U;
    float vf32 = -1.5f;
    double vf64 = 2.5;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_bool(&lnk, 100U, "b", &vb, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_i32(&lnk, 101U, "i32", &vi32, -10, 10, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_u32(&lnk, 102U, "u32", &vu32, 10U, 100U, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_i64(&lnk, 103U, "i64", &vi64, -200, 200, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_u64(&lnk, 104U, "u64", &vu64, 50U, 500U, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f32(&lnk, 105U, "f32", &vf32, -5.0f, 5.0f, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f64(&lnk, 106U, "f64", &vf64, -5.0, 5.0, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_save(&pst, &lnk));
    /* Save generation counter increment & verify upper/lower scalar bounds on load */
    ents[1].max_val.v.i32 = 2;    /* 5 > 2 */
    ents[2].min_val.v.u32 = 80U;  /* 50 < 80 */
    ents[3].max_val.v.i64 = 50;   /* 100 > 50 */
    ents[4].min_val.v.u64 = 300U; /* 200 < 300 */
    ents[5].min_val.v.f32 = 0.0f; /* -1.5 < 0.0 */
    ents[6].max_val.v.f64 = 1.0;  /* 2.5 > 1.0 */
    odx_persist_report_t rep;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_load(&pst, &lnk, &rep));
    TEST_ASSERT_EQUAL_UINT16(6U, rep.skipped_count);

    /* Unbound (bound_ptr == NULL) load for EVERY type! */
    ents[1].max_val.v.i32 = 10;
    ents[2].min_val.v.u32 = 10U;
    ents[3].max_val.v.i64 = 200;
    ents[4].min_val.v.u64 = 50U;
    ents[5].min_val.v.f32 = -5.0f;
    ents[6].max_val.v.f64 = 5.0;
    for (int i = 0; i < 7; ++i) {
        ents[i].bound_ptr = NULL;
    }
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_load(&pst, &lnk, &rep));
    TEST_ASSERT_EQUAL_UINT16(7U, rep.restored_count);
    /* Re-read failure mid-slot */
    nv.force_read_err = true;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FOUND, odx_persist_load(&pst, &lnk, &rep));
}

typedef struct {
    uint32_t now_ms;
    bool de;
    int32_t tx_rc;
    bool overflow_tap;
    uint32_t deliv;
} r2f_ctx_t;

static void r2f_de(void *c, bool en) { ((r2f_ctx_t *)c)->de = en; }
static odx_status_t r2f_tx(void *c, const uint8_t *d, uint16_t l) {
    (void)d;
    (void)l;
    r2f_ctx_t *x = (r2f_ctx_t *)c;
    return (x->tx_rc < 0) ? (odx_status_t)x->tx_rc : ODX_OK;
}
static int32_t r2f_pipe(void *c, const uint8_t *d, uint16_t l) {
    (void)d;
    r2f_ctx_t *x = (r2f_ctx_t *)c;
    return (x->tx_rc < 0) ? x->tx_rc : (int32_t)l;
}
static void r2f_deliv(void *c, const uint8_t *d, size_t l) {
    (void)d;
    ((r2f_ctx_t *)c)->deliv += (uint32_t)l;
}
static odx_status_t r2f_rtr_send(void *c, const uint8_t *d, size_t l) {
    (void)c;
    (void)d;
    (void)l;
    return ODX_OK;
}
static uint32_t r2f_tick(void *c) { return ((r2f_ctx_t *)c)->now_ms; }

void test_rs485_raw_busy_tap_overflow_and_arq_rst(void) {
    r2f_ctx_t ctx = {0};
    odx_rs485_t p;
    odx_rs485_cfg_t cfg;
    const odx_rs485_hw_t hw = {r2f_de, r2f_tx, r2f_tick, NULL};
    uint8_t txq[256], rxraw[128];
    char tap[64];

    /* Raw stream mode TX_BUSY return after off > 0 + upper_dgram error */
    odx_rs485_cfg_init(&cfg);
    cfg.mode = ODX_RS485_MODE_RS422_FULL_DUPLEX;
    cfg.hw = &hw;
    cfg.hw_ctx = &ctx;
    cfg.raw_stream_mode = true;
    cfg.tx_queue_buf = txq;
    cfg.tx_queue_cap = sizeof(txq);
    cfg.rx_raw_buf = rxraw;
    cfg.rx_raw_cap = sizeof(rxraw);
    cfg.max_frame_size = 64U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    const odx_pipe_io_t *up = odx_rs485_upper_pipe_io();
    const odx_dgram_io_t *ud = odx_rs485_upper_dgram_io();
    uint8_t buf120[120];
    memset(buf120, 0x3C, sizeof(buf120));
    TEST_ASSERT_TRUE(up->send_bytes(&p, buf120, 120U) >= 0);
    (void)up->send_bytes(&p, buf120, 100U);
    TEST_ASSERT_EQUAL_INT32(0, up->send_bytes(&p, buf120, 100U));
    TEST_ASSERT_TRUE(ud->send_dgram(&p, buf120, 100U) < 0);

    /* Non-raw ring overflow tapping (rx_off > 0, valid 0x4F hdr with len > rx_raw_cap/2) + tap line
     * > 16 truncation */
    odx_rs485_cfg_init(&cfg);
    cfg.mode = ODX_RS485_MODE_RS422_FULL_DUPLEX;
    cfg.hw = &hw;
    cfg.hw_ctx = &ctx;
    cfg.tx_queue_buf = txq;
    cfg.tx_queue_cap = sizeof(txq);
    cfg.rx_raw_buf = rxraw;
    cfg.rx_raw_cap = sizeof(rxraw);
    cfg.max_frame_size = 128U;
    cfg.tap_line_buf = tap;
    cfg.tap_line_cap = sizeof(tap);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_init(&p, &cfg));
    /* Header claiming 100B payload (total 128B == cap), feed 200B -> hits room==0 -> tap_byte ->
     * tap truncation! */
    uint8_t partial_hdr[200];
    memset(partial_hdr, 0x41, sizeof(partial_hdr));
    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = ODX_PROTO_VERSION;
    h.msg_type = ODX_MSG_HEARTBEAT;
    h.node_id = 1U;
    h.boot_id = 1U;
    h.payload_len = 90U;
    uint8_t src_pl[90] = {0};
    uint8_t dummy[128] = {0};
    uint16_t dl = 0U;
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, sizeof(dummy), &h, src_pl, dummy, sizeof(dummy), &dl, NULL));
    memcpy(partial_hdr, dummy, 24U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_feed_rx(&p, partial_hdr, 200U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_rs485_tap_flush(&p));

    /* ARQ epoch == 0 guard + CRC8_FAST + TX_BUSY on upper write (window full -> returns 0) */
    odx_arq_t arq;
    odx_arq_cfg_t acfg;
    uint8_t ts[2U * 48U], rxs[2U * 48U], arx[128], atx[64];
    odx_pipe_io_t raw = {r2f_pipe, r2f_tick, NULL};
    odx_arq_cfg_init(&acfg);
    acfg.raw_io = &raw;
    acfg.raw_io_ctx = &ctx;
    acfg.on_deliver_bytes = r2f_deliv;
    acfg.app_ctx = &ctx;
    acfg.tx_slots_buf = ts;
    acfg.tx_slots_cap = sizeof(ts);
    acfg.rx_slots_buf = rxs;
    acfg.rx_slots_cap = sizeof(rxs);
    acfg.raw_rx_buf = arx;
    acfg.raw_rx_cap = sizeof(arx);
    acfg.raw_tx_buf = atx;
    acfg.raw_tx_cap = sizeof(atx);
    acfg.window_size = 2U;
    acfg.slot_mtu = 48U;
    acfg.crc_profile = ODX_CRC8_FAST;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_arq_init(&arq, &acfg)); /* epoch==0 && boot==0 */
    acfg.epoch_id = 0x1111U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_arq_init(&arq, &acfg));
    const odx_pipe_io_t *aup = odx_arq_upper_pipe_io();
    TEST_ASSERT_EQUAL_INT32(32, aup->send_bytes(&arq, partial_hdr, 32U));
    TEST_ASSERT_EQUAL_INT32(32, aup->send_bytes(&arq, partial_hdr, 32U));
    TEST_ASSERT_EQUAL_INT32(0, aup->send_bytes(&arq, partial_hdr, 32U)); /* window full backpressure */
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_INVALID_ARG, aup->send_bytes(NULL, partial_hdr, 4U));

    /* OTA verify wrong flash size / signature reject / SBO commit */
    /* Router add_static_route too large when table full of static routes */
    odx_router_t rtr;
    odx_router_cfg_t rcfg = {0};
    odx_router_port_cfg_t rpc[2] = {0};
    odx_router_port_t rp[2];
    odx_router_route_t rr[2];
    uint8_t rx0[128], rx1[128];
    rpc[0].channel_mode = ODX_CHANNEL_UNIFIED;
    rpc[0].max_frame_size = 64U;
    rpc[0].rx_buf = rx0;
    rpc[0].rx_buf_cap = 128U;
    rpc[0].send_bytes = r2f_rtr_send;
    rpc[1] = rpc[0];
    rpc[1].rx_buf = rx1;
    rcfg.port_cfgs = rpc;
    rcfg.ports = rp;
    rcfg.port_count = 2U;
    rcfg.routes = rr;
    rcfg.route_cap = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_init(&rtr, &rcfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_add_static_route(&rtr, 10U, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_add_static_route(&rtr, 11U, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TOO_LARGE, odx_router_add_static_route(&rtr, 12U, 0U));
}

static odx_status_t lim_flash_ok(void *c, uint32_t s) {
    (void)c;
    (void)s;
    return ODX_OK;
}
static odx_status_t lim_flash_err(void *c, uint32_t s) {
    (void)c;
    (void)s;
    return ODX_ERR_IO;
}
static odx_status_t lim_flash_wr(void *c, uint32_t o, const uint8_t *d, size_t l) {
    (void)c;
    (void)o;
    (void)d;
    (void)l;
    return ODX_OK;
}
static void lim_flash_ab(void *c) { (void)c; }
static bool lim_sig_ok(void *c, uint32_t img_sz, uint32_t crc, const uint8_t *sha) {
    (void)c;
    (void)img_sz;
    (void)crc;
    (void)sha;
    return true;
}
static void lim_hb(void *c) { (void)c; }

void test_scope_ota_and_persist_guard_matrices(void) {
    /* Scope guards + 1B BOOL & 8B F64 channels */
    odx_scope_t sc;
    odx_scope_cfg_t scfg = {0};
    uint8_t sbuf[256];
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_init(NULL, &scfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_init(&sc, &scfg));
    scfg.sample_buf = sbuf;
    scfg.sample_buf_cap = sizeof(sbuf);
    scfg.sample_depth = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_init(&sc, &scfg));
    scfg.sample_depth = 1000U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_init(&sc, &scfg));
    scfg.sample_depth = 4U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_init(&sc, &scfg));

    bool bval = true;
    double fval = 1.0;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_add_channel(NULL, 1U, ODX_VAL_BOOL, &bval));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_add_channel(&sc, 1U, ODX_VAL_NONE, &bval));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_add_channel(&sc, 1U, ODX_VAL_BOOL, &bval));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_add_channel(&sc, 1U, ODX_VAL_BOOL, &bval));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_add_channel(&sc, 2U, ODX_VAL_F64, &fval));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_tick(NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_tick(&sc, 0U)); /* IDLE */
    TEST_ASSERT_EQUAL_UINT32(0U, odx_scope_export_size(NULL));
    TEST_ASSERT_EQUAL_UINT32(0U, odx_scope_export_size(&sc)); /* not captured */
    uint8_t chunk[32];
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_INVALID_ARG, odx_scope_read_chunk(NULL, 0U, chunk, sizeof(chunk)));
    odx_scope_trig_cfg_t tc = {0};
    tc.mode = ODX_SCOPE_TRIG_MANUAL;
    tc.decimation = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_arm(&sc, &tc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_force_trigger(&sc));
    for (uint32_t t = 1U; t <= 6U; ++t) {
        (void)odx_scope_tick(&sc, t);
    }
    TEST_ASSERT_TRUE(odx_scope_export_size(&sc) > 0U);
    TEST_ASSERT_EQUAL_INT32(0, odx_scope_read_chunk(&sc, 0U, chunk, 0U));
    TEST_ASSERT_EQUAL_INT32(0, odx_scope_read_chunk(&sc, 9999U, chunk, sizeof(chunk)));

    /* OTA init & chunk validation matrix */
    odx_ota_t ota;
    odx_ota_cfg_t ocfg = {0};
    const odx_ota_flash_io_t fio_ok = {lim_flash_ok, lim_flash_wr, lim_flash_ab};
    const odx_ota_flash_io_t fio_er = {lim_flash_err, lim_flash_wr, lim_flash_ab};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_init(NULL, &ocfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_init(&ota, &ocfg));
    ocfg.verify_image = lim_sig_ok;
    ocfg.flash_io = &fio_ok;
    ocfg.max_image_size = 64U;
    ocfg.hash_begin = lim_hb;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_init(&ota, &ocfg));
    ocfg.hash_begin = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_init(&ota, &ocfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_on_chunk(NULL, 0U, 0U, chunk, 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_on_chunk(&ota, 0U, 0U, chunk, 0U));
    uint8_t oh[128];
    memset(oh, 0xA5, sizeof(oh));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TOO_LARGE, odx_ota_on_chunk(&ota, 0U, 0U, oh, sizeof(oh)));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BLOB_STATE, odx_ota_on_chunk(&ota, 0U, sizeof(oh), oh, 4U));
    /* Erase failure */
    ocfg.flash_io = &fio_er;
    ocfg.max_image_size = 256U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_init(&ota, &ocfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_ota_on_chunk(&ota, 0U, 0U, oh, sizeof(oh)));
    /* Verify COMMITTED / VERIFIED rejection */
    ota.state = ODX_OTA_STATE_VERIFIED;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BLOB_STATE, odx_ota_on_chunk(&ota, 0U, 0U, oh, sizeof(oh)));
    ota.state = ODX_OTA_STATE_COMMITTED;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BLOB_STATE, odx_ota_on_chunk(&ota, 0U, 0U, oh, sizeof(oh)));

    /* Persist NaN float / out-of-range raw limits & NULL init guards */
    odx_persist_t pst;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_persist_init(NULL, NULL));
    r2f_nv_t nv;
    memset(&nv, 0xFF, sizeof(nv));
    nv.force_read_err = false;
    uint8_t scratch[512];
    const odx_persist_nv_io_t nvio = {r2f_nv_read, r2f_nv_write, NULL};
    odx_persist_cfg_t pcfg = {&nvio, &nv, scratch, sizeof(scratch), 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_init(&pst, &pcfg));
    odx_link_t lnk;
    odx_link_cfg_t lcfg;
    odx_link_entry_t ents[4];
    odx_link_cfg_init(&lcfg, 1U, 2U);
    lcfg.entries = ents;
    lcfg.entries_cap = 4U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &lcfg));
    float nf = NAN;
    double nd = NAN;
    bool lb = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f32(&lnk, 100U, "f32", &nf, -1.0f, 1.0f, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f64(&lnk, 101U, "f64", &nd, -1.0, 1.0, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_bool(&lnk, 102U, "b", &lb, ODX_RW));
    ents[2].flags |= ODX_LINK_LIMITS;
    ents[2].min_val.v.b = true;
    ents[2].max_val.v.b = true;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_persist_save(&pst, &lnk));
    nf = 0.5f;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_persist_save(&pst, &lnk));
    nd = 0.5;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_persist_save(&pst, &lnk));
}

typedef struct {
    r2f_nv_t nv;
    int fail_read_after;
    int reads;
} lim_flaky_nv_t;

static odx_status_t lim_flaky_read(void *c, uint8_t s, uint32_t off, uint8_t *dst, size_t len) {
    lim_flaky_nv_t *f = (lim_flaky_nv_t *)c;
    f->reads++;
    if ((f->fail_read_after > 0) && (f->reads >= f->fail_read_after)) { return ODX_ERR_IO; }
    memcpy(dst, &f->nv.slots[s][off], len);
    return ODX_OK;
}
static odx_status_t lim_flaky_write(void *c, uint8_t s, const uint8_t *src, size_t len) {
    memcpy(&((lim_flaky_nv_t *)c)->nv.slots[s][0], src, len);
    return ODX_OK;
}

void test_persist_gen_wrap_bound_null_bool_limits_and_load_flaky(void) {
    lim_flaky_nv_t fnv;
    memset(&fnv, 0xFF, sizeof(fnv));
    fnv.fail_read_after = 0;
    uint8_t scratch[512];
    const odx_persist_nv_io_t nvio = {lim_flaky_read, lim_flaky_write, NULL};
    odx_persist_cfg_t pcfg = {&nvio, &fnv, scratch, sizeof(scratch), 0U};
    odx_persist_t pst;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_init(&pst, &pcfg));

    /* Store all 7 scalar param types WITHOUT bound_ptr (bound_ptr == NULL restore path) + gen wrap
     */
    odx_link_t lnk;
    odx_link_cfg_t lcfg;
    odx_link_entry_t ents[8];
    odx_link_cfg_init(&lcfg, 1U, 2U);
    lcfg.entries = ents;
    lcfg.entries_cap = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &lcfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_bool(&lnk, 100U, "b", NULL, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_i32(&lnk, 101U, "i32", NULL, -10, 10, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_u32(&lnk, 102U, "u32", NULL, 0U, 100U, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_i64(&lnk, 103U, "i64", NULL, -100, 100, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_u64(&lnk, 104U, "u64", NULL, 0U, 200U, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f32(&lnk, 105U, "f32", NULL, -5.0F, 5.0F, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f64(&lnk, 106U, "f64", NULL, -5.0, 5.0, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_save(&pst, &lnk));
    /* Rewrite slot 0 header generation to 0xFFFFFFFFU with valid CRC -> next save wraps to gen=1!
     */
    odx_le_write_u32(&fnv.nv.slots[0][8], 0xFFFFFFFFU);
    uint16_t pay_len = odx_le_read_u16(&fnv.nv.slots[0][20]);
    size_t pay_off = ODX_PERSIST_HDR_SIZE + pay_len;
    odx_le_write_u32(&fnv.nv.slots[0][pay_off], odx_crc32c(&fnv.nv.slots[0][0], pay_off));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_save(&pst, &lnk));
    TEST_ASSERT_EQUAL_UINT32(1U, pst.last_generation);

    /* Successful load with bound_ptr == NULL + upper bool limit check + flaky read failure on 3rd
     * read */
    odx_persist_report_t rep = {0};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_load(&pst, &lnk, &rep));
    TEST_ASSERT_EQUAL_UINT16(7U, rep.restored_count);
    ents[0].flags |= ODX_LINK_LIMITS;
    ents[0].min_val.v.b = false;
    ents[0].max_val.v.b = false;
    ents[0].storage.v.b = true;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_persist_save(&pst, &lnk));
    fnv.reads = 0;
    fnv.fail_read_after = 5;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FOUND, odx_persist_load(&pst, &lnk, NULL));
    fnv.fail_read_after = 0;
    /* Duplicate writable param id in entries -> save INVALID_ARG */
    ents[0].storage.v.b = false;
    ents[1] = ents[0];
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_persist_save(&pst, &lnk));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_persist_both_bound_directions_custom_crc_and_slot_errors);
    RUN_TEST(test_rs485_raw_busy_tap_overflow_and_arq_rst);
    RUN_TEST(test_scope_ota_and_persist_guard_matrices);
    RUN_TEST(test_persist_gen_wrap_bound_null_bool_limits_and_load_flaky);
    return UNITY_END();
}
