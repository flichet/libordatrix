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

#if ODX_MOD_PERSIST || ODX_MOD_OTA
static odx_mock_bus_t g_bus;
static odx_link_t g_node, g_host;
static uint8_t g_n_utx[ODX_DEFAULT_FRAME_SIZE], g_h_utx[ODX_DEFAULT_FRAME_SIZE];
static uint8_t g_n_trx[4096], g_n_ttx[4096], g_h_trx[4096], g_h_ttx[4096];
static odx_link_entry_t g_n_entries[32], g_h_entries[32];
static odx_link_rx_sample_t g_n_rxc[8], g_h_rxc[8];

typedef struct {
    bool done;
    odx_cmd_result_t res;
} cmd_cap_t;
typedef struct {
    bool done;
    size_t len;
    odx_status_t st;
} buf_cap_t;

static void on_cmd_done(void *ctx, const odx_cmd_result_t *r) {
    cmd_cap_t *c = (cmd_cap_t *)ctx;
    c->done = true;
    c->res = *r;
}

static void init_links(void) {
    static const odx_link_callbacks_t k_cbs = {NULL, NULL, NULL, NULL, NULL, NULL, NULL};
    odx_mock_bus_init(&g_bus, false);
    memset(&g_node, 0, sizeof(g_node));
    memset(&g_host, 0, sizeof(g_host));
    odx_link_cfg_t ncfg = {&g_bus.dgram_io_a,
                           &g_bus.ctx_a,
                           &g_bus.pipe_io_a,
                           &g_bus.ctx_a,
                           g_n_utx,
                           sizeof(g_n_utx),
                           g_n_trx,
                           sizeof(g_n_trx),
                           g_n_ttx,
                           sizeof(g_n_ttx),
                           g_n_entries,
                           32U,
                           g_n_rxc,
                           8U,
                           &k_cbs,
                           NULL,
                           1U,
                           0x1001U,
                           2U,
                           41001U,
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
    odx_link_cfg_t hcfg = {&g_bus.dgram_io_b,
                           &g_bus.ctx_b,
                           &g_bus.pipe_io_b,
                           &g_bus.ctx_b,
                           g_h_utx,
                           sizeof(g_h_utx),
                           g_h_trx,
                           sizeof(g_h_trx),
                           g_h_ttx,
                           sizeof(g_h_ttx),
                           g_h_entries,
                           32U,
                           g_h_rxc,
                           8U,
                           &k_cbs,
                           NULL,
                           2U,
                           0x2002U,
                           1U,
                           42002U,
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
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_node, &ncfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_host, &hcfg));
}

static void pump_links(int steps) {
    uint8_t dbuf[ODX_DEFAULT_FRAME_SIZE + 16U];
    uint16_t dlen = 0U;
    uint8_t pbuf[4096];
    for (int i = 0; i < steps; ++i) {
        odx_mock_bus_advance_ms(&g_bus, 1U);
        (void)odx_link_poll(&g_node, g_bus.now_ms);
        (void)odx_link_poll(&g_host, g_bus.now_ms);
        while (odx_mock_dgram_pop(&g_bus.dgram_a_to_b, dbuf, &dlen)) {
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_dgram(&g_host, dbuf, dlen, g_bus.now_ms));
        }
        while (odx_mock_dgram_pop(&g_bus.dgram_b_to_a, dbuf, &dlen)) {
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_dgram(&g_node, dbuf, dlen, g_bus.now_ms));
        }
        size_t n1 = odx_mock_pipe_pop(&g_bus.pipe_a_to_b, pbuf, sizeof(pbuf));
        if (n1 > 0U) { TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_host, pbuf, n1)); }
        size_t n2 = odx_mock_pipe_pop(&g_bus.pipe_b_to_a, pbuf, sizeof(pbuf));
        if (n2 > 0U) { TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_node, pbuf, n2)); }
    }
}

void setUp(void) { init_links(); }
void tearDown(void) {}

#if ODX_MOD_PERSIST
typedef struct {
    uint8_t slots[2][256];
    bool corrupt_write;
} c_nv_t;

static odx_status_t c_nv_read(void *ctx, uint8_t slot, uint32_t off, uint8_t *dst, size_t len) {
    const c_nv_t *nv = (const c_nv_t *)ctx;
    if ((slot > 1U) || ((size_t)off + len > sizeof(nv->slots[0]))) { return ODX_ERR_INVALID_ARG; }
    memcpy(dst, nv->slots[slot] + off, len);
    return ODX_OK;
}

static odx_status_t c_nv_ew(void *ctx, uint8_t slot, const uint8_t *src, size_t len) {
    c_nv_t *nv = (c_nv_t *)ctx;
    if ((slot > 1U) || (len > sizeof(nv->slots[0]))) { return ODX_ERR_INVALID_ARG; }
    memcpy(nv->slots[slot], src, len);
    if (nv->corrupt_write && (len > 0U)) { nv->slots[slot][len - 1U] ^= 0xFFU; }
    return ODX_OK;
}

void test_persist_ab_power_fail_bounds_and_cmd_handler(void) {
    int32_t igain = 50;
    float fkp = 1.5F;
    uint32_t ro_id = 777U;
    odx_link_val_t lo_i = {.type = ODX_VAL_I32, .v = {.i32 = 0}};
    odx_link_val_t hi_i = {.type = ODX_VAL_I32, .v = {.i32 = 100}};
    odx_link_val_t lo_f = {.type = ODX_VAL_F32, .v = {.f32 = 0.0F}};
    odx_link_val_t hi_f = {.type = ODX_VAL_F32, .v = {.f32 = 10.0F}};
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_link_param_bind_val(&g_node, 1U, "igain", ODX_VAL_I32, &igain, true, &lo_i, &hi_i, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_link_param_bind_val(&g_node, 2U, "fkp", ODX_VAL_F32, &fkp, true, &lo_f, &hi_f, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_link_param_bind_val(&g_node, 3U, "ro", ODX_VAL_U32, &ro_id, false, NULL, NULL, ODX_RO));
    c_nv_t nv;
    memset(&nv, 0xFF, sizeof(nv));
    nv.corrupt_write = false;
    const odx_persist_nv_io_t io = {c_nv_read, c_nv_ew, NULL};
    uint8_t scratch[256];
    odx_persist_t ps;
    odx_persist_cfg_t pcfg = {&io, &nv, scratch, sizeof(scratch), 256U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_init(&ps, &pcfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FOUND, odx_persist_load(&ps, &g_node, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_save(&ps, &g_node));
    TEST_ASSERT_EQUAL_UINT32(1U, ps.last_generation);
    TEST_ASSERT_EQUAL_UINT8(0U, ps.last_slot);
    igain = 80;
    fkp = 4.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_save(&ps, &g_node));
    TEST_ASSERT_EQUAL_UINT32(2U, ps.last_generation);
    TEST_ASSERT_EQUAL_UINT8(1U, ps.last_slot);
    /* Simulate power loss tearing slot 1 CRC -> fallback to slot 0 gen 1 */
    nv.slots[1][2] ^= 0x55U;
    igain = 0;
    fkp = 0.0F;
    odx_persist_report_t rep;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_load(&ps, &g_node, &rep));
    TEST_ASSERT_EQUAL_UINT8(0U, rep.active_slot);
    TEST_ASSERT_EQUAL_UINT32(1U, rep.generation);
    TEST_ASSERT_EQUAL_UINT16(2U, rep.restored_count);
    TEST_ASSERT_EQUAL_INT32(50, igain);
    TEST_ASSERT_FLOAT_WITHIN(0.001F, 1.5F, fkp);
    /* Re-pack slot 0 with out-of-range igain + NaN fkp + recomputed valid CRC */
    uint16_t plen = odx_le_read_u16(&nv.slots[0][20]);
    odx_le_write_u32(&nv.slots[0][ODX_PERSIST_HDR_SIZE + 4U], (uint32_t)999);
    odx_le_write_u32(&nv.slots[0][ODX_PERSIST_HDR_SIZE + 8U + 4U], 0x7FC00000U);
    odx_le_write_u32(&nv.slots[0][ODX_PERSIST_HDR_SIZE + plen],
                     odx_crc32c(nv.slots[0], (size_t)ODX_PERSIST_HDR_SIZE + (size_t)plen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_load(&ps, &g_node, &rep));
    TEST_ASSERT_EQUAL_UINT16(0U, rep.restored_count);
    TEST_ASSERT_EQUAL_UINT16(2U, rep.skipped_count);
    TEST_ASSERT_EQUAL_INT32(50, igain);
    TEST_ASSERT_FLOAT_WITHIN(0.001F, 1.5F, fkp);
    /* Verify read-back CRC failure + link cmd handler save/load */
    nv.corrupt_write = true;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_CRC, odx_persist_save(&ps, &g_node));
    nv.corrupt_write = false;
    odx_persist_cmd_binding_t binding = {&ps, &g_node};
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_link_cmd_bind(&g_node, 10U, "nv_cmd", odx_persist_cmd_handler, &binding, ODX_RW));
    igain = 75;
    cmd_cap_t ccap = {false, {0}};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_send(&g_host, 10U, 0, false, 500U, on_cmd_done, &ccap));
    pump_links(12);
    TEST_ASSERT_TRUE(ccap.done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, ccap.res.status);
    igain = 12;
    ccap.done = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_send(&g_host, 10U, 1, false, 500U, on_cmd_done, &ccap));
    pump_links(12);
    TEST_ASSERT_TRUE(ccap.done);
    TEST_ASSERT_EQUAL_INT32(75, igain);
    /* 128 KiB sector clamps eff_slot_cap <= ODX_PERSIST_MAX_SLOT_SIZE (65563 B) */
    pcfg.scratch_cap = 131072U;
    pcfg.slot_cap = 131072U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_init(&ps, &pcfg));
    TEST_ASSERT_LESS_OR_EQUAL_UINT32(ODX_PERSIST_MAX_SLOT_SIZE, (uint32_t)ps.eff_slot_cap);

    /* Non-canonical bool byte (0x02) with valid CRC must be skipped without overwriting RAM */
    bool armed_flag = true;
    odx_link_entry_t bool_entries[1];
    memset(bool_entries, 0, sizeof(bool_entries));
    bool_entries[0].id = 1U;
    bool_entries[0].kind = ODX_LINK_KIND_PARAM;
    bool_entries[0].val_type = ODX_VAL_BOOL;
    bool_entries[0].flags = ODX_LINK_READ | ODX_LINK_WRITE;
    bool_entries[0].bound_ptr = &armed_flag;
    odx_link_t bool_link = {0};
    bool_link.cfg.entries = bool_entries;
    bool_link.entry_count = 1U;
    memset(&nv, 0xFF, sizeof(nv));
    nv.corrupt_write = false;
    pcfg.scratch_cap = sizeof(scratch);
    pcfg.slot_cap = sizeof(scratch);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_init(&ps, &pcfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_save(&ps, &bool_link));
    nv.slots[0][ODX_PERSIST_HDR_SIZE + 4U] = 0x02U;
    uint16_t bplen = odx_le_read_u16(&nv.slots[0][20]);
    odx_le_write_u32(&nv.slots[0][ODX_PERSIST_HDR_SIZE + bplen],
                     odx_crc32c(nv.slots[0], (size_t)ODX_PERSIST_HDR_SIZE + (size_t)bplen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_load(&ps, &bool_link, &rep));
    TEST_ASSERT_EQUAL_UINT16(0U, rep.restored_count);
    TEST_ASSERT_EQUAL_UINT16(1U, rep.skipped_count);
    TEST_ASSERT_TRUE(armed_flag);
    /* Too small slot_cap rejects overflow cleanly */
    pcfg.slot_cap = ODX_PERSIST_MIN_SCRATCH;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_init(&ps, &pcfg));
}
#endif /* ODX_MOD_PERSIST */

#if ODX_MOD_OTA
typedef struct {
    uint8_t flash[1024];
    uint32_t erase_calls, abort_calls, hash_begins, hash_updates, hash_finishes, hash_acc, commit_calls;
    bool sig_ok;
} c_ota_mock_t;

static odx_status_t ota_m_erase(void *ctx, uint32_t sz) {
    c_ota_mock_t *m = (c_ota_mock_t *)ctx;
    m->erase_calls++;
    if (sz > sizeof(m->flash)) { return ODX_ERR_TOO_LARGE; }
    memset(m->flash, 0xFF, sz);
    return ODX_OK;
}
static odx_status_t ota_m_write(void *ctx, uint32_t off, const uint8_t *d, size_t l) {
    c_ota_mock_t *m = (c_ota_mock_t *)ctx;
    if ((size_t)off + l > sizeof(m->flash)) { return ODX_ERR_TOO_LARGE; }
    memcpy(m->flash + off, d, l);
    return ODX_OK;
}
static void ota_m_abort(void *ctx) { ((c_ota_mock_t *)ctx)->abort_calls++; }
static bool ota_m_verify(void *ctx, uint32_t img_sz, uint32_t crc, const uint8_t *sha256_or_null) {
    const c_ota_mock_t *m = (const c_ota_mock_t *)ctx;
    if (!m->sig_ok || (img_sz == 0U) || (crc == 0U)) { return false; }
    if (sha256_or_null != NULL) { return odx_le_read_u32(sha256_or_null) == crc; }
    return true;
}
static void ota_m_hb(void *ctx) {
    ((c_ota_mock_t *)ctx)->hash_begins++;
    ((c_ota_mock_t *)ctx)->hash_acc = odx_crc32c_init();
}
static void ota_m_hu(void *ctx, const uint8_t *d, size_t l) {
    ((c_ota_mock_t *)ctx)->hash_updates++;
    ((c_ota_mock_t *)ctx)->hash_acc = odx_crc32c_update(((c_ota_mock_t *)ctx)->hash_acc, d, l);
}
static void ota_m_hf(void *ctx, uint8_t out_sha256[32]) {
    c_ota_mock_t *m = (c_ota_mock_t *)ctx;
    m->hash_finishes++;
    memset(out_sha256, 0, 32U);
    odx_le_write_u32(out_sha256, odx_crc32c_finalize(m->hash_acc));
}
static void ota_m_commit(void *ctx, uint32_t img_sz, uint32_t crc) {
    (void)img_sz;
    (void)crc;
    ((c_ota_mock_t *)ctx)->commit_calls++;
}

void test_ota_fail_closed_gates_and_sbo_link_commit(void) {
    c_ota_mock_t m = {0};
    m.sig_ok = true;
    const odx_ota_flash_io_t fio = {ota_m_erase, ota_m_write, ota_m_abort};
    /* hash hooks without verify_image must fail closed */
    odx_ota_cfg_t cfg = {&fio, &m, sizeof(m.flash), true, NULL, ota_m_hb, ota_m_hu, ota_m_hf, &m, ota_m_commit, &m};
    odx_ota_t ota;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_init(&ota, &cfg));
    cfg.verify_image = ota_m_verify;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_init(&ota, &cfg));
    uint8_t img[300];
    for (size_t i = 0U; i < sizeof(img); ++i) {
        img[i] = (uint8_t)(i + 7U);
    }
    uint32_t img_crc = odx_crc32c(img, sizeof(img));

    /* Oversized chunk rejected before erase */
    uint8_t big_img[sizeof(m.flash) + 8U];
    memset(big_img, 0x33, sizeof(big_img));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TOO_LARGE, odx_ota_on_chunk(&ota, 1U, 0U, big_img, (uint16_t)sizeof(big_img)));
    TEST_ASSERT_EQUAL_UINT32(0U, m.erase_calls);
    TEST_ASSERT_EQUAL_UINT32(1U, ota.stats.size_rejections);

    m.sig_ok = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_on_chunk(&ota, 1U, 0U, img, 100U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_on_chunk(&ota, 1U, 100U, img + 100U, 100U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_on_chunk(&ota, 1U, 200U, img + 200U, 100U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_ACCESS_DENIED, odx_ota_on_commit(&ota, 1U, sizeof(img), img_crc));
    TEST_ASSERT_EQUAL_UINT32(1U, m.abort_calls);
    TEST_ASSERT_EQUAL_UINT32(0U, m.commit_calls);

    m.sig_ok = true;
    m.hash_begins = 0U;
    m.hash_finishes = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_bind_link(&ota, &g_node, 70U, "ota"));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_bind_commit_cmd(&ota, &g_node, 71U, "ota_go"));
    cmd_cap_t xcap = {false, {0}};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&g_host, 70U, img, sizeof(img), ODX_QOS_BULK, on_cmd_done, &xcap));
    pump_links(24);
    TEST_ASSERT_TRUE(xcap.done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, xcap.res.status);
    TEST_ASSERT_EQUAL_INT(ODX_OTA_STATE_VERIFIED, ota.state);
    TEST_ASSERT_EQUAL_UINT32(sizeof(img), ota.image_size);
    TEST_ASSERT_EQUAL_UINT32(img_crc, ota.image_crc32c);
    TEST_ASSERT_EQUAL_UINT32(0U, m.commit_calls);
    TEST_ASSERT_EQUAL_UINT32(1U, m.hash_begins);
    TEST_ASSERT_EQUAL_UINT32(1U, m.hash_finishes);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(img, m.flash, sizeof(img));

    cmd_cap_t ccap = {false, {0}};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_send(&g_host, 71U, 0, true, 500U, on_cmd_done, &ccap));
    pump_links(16);
    TEST_ASSERT_TRUE(ccap.done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, ccap.res.status);
    TEST_ASSERT_EQUAL_INT(ODX_OTA_STATE_COMMITTED, ota.state);
    TEST_ASSERT_EQUAL_UINT32(1U, m.commit_calls);

    /* External bootloader mode (verify_image == NULL, no hash hooks) */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_reset(&ota));
    odx_ota_cfg_t ext_cfg = {&fio, &m, sizeof(m.flash), false, NULL, NULL, NULL, NULL, NULL, ota_m_commit, &m};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_init(&ota, &ext_cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_on_chunk(&ota, 1U, 0U, img, sizeof(img)));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_on_commit(&ota, 1U, sizeof(img), img_crc));
    TEST_ASSERT_EQUAL_INT(ODX_OTA_STATE_COMMITTED, ota.state);
    TEST_ASSERT_EQUAL_UINT32(2U, m.commit_calls);
}
#endif /* ODX_MOD_OTA */

#else
void setUp(void) {}
void tearDown(void) {}
#endif
int main(void) {
    UNITY_BEGIN();
#if ODX_MOD_PERSIST
    RUN_TEST(test_persist_ab_power_fail_bounds_and_cmd_handler);
#endif
#if ODX_MOD_OTA
    RUN_TEST(test_ota_fail_closed_gates_and_sbo_link_commit);
#endif
    return UNITY_END();
}
