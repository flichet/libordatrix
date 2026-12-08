/* SPDX-License-Identifier: Apache-2.0 */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "mock_io.h"
#include "ordatrix/odx_blob.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/odx_schema.h"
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
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

#if ODX_MOD_PERSIST
typedef struct {
    uint8_t slot[2][256];
    uint32_t erase_calls;
} sec_nv_t;

static odx_status_t sec_nv_read(void *c, uint8_t s, uint32_t off, uint8_t *d, size_t n) {
    memcpy(d, ((const sec_nv_t *)c)->slot[s] + off, n);
    return ODX_OK;
}
static odx_status_t sec_nv_write(void *c, uint8_t s, const uint8_t *src, size_t n) {
    sec_nv_t *nv = (sec_nv_t *)c;
    nv->erase_calls++;
    memcpy(nv->slot[s], src, n);
    return ODX_OK;
}

static uint32_t g_param_changed_hits = 0U;
static void on_pchanged(void *ctx, uint16_t pid, const odx_link_val_t *v) {
    (void)ctx;
    if ((pid == 1U) && (v != NULL) && (v->type == ODX_VAL_F32)) { g_param_changed_hits++; }
}

static void test_persist_null_ptr_pre_erase_and_dup_pid(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    odx_link_entry_t entries[4];
    odx_link_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_param_changed = on_pchanged;
    uint8_t dtx[512], prx[1024], ptx[1024];
    odx_link_cfg_t lcfg;
    memset(&lcfg, 0, sizeof(lcfg));
    lcfg.dgram_tx_buf = dtx;
    lcfg.dgram_tx_buf_cap = (uint16_t)sizeof(dtx);
    lcfg.pipe_rx_buf = prx;
    lcfg.pipe_rx_buf_cap = sizeof(prx);
    lcfg.pipe_tx_buf = ptx;
    lcfg.pipe_tx_buf_cap = sizeof(ptx);
    lcfg.entries = entries;
    lcfg.entries_cap = 4U;
    lcfg.callbacks = &cbs;
    lcfg.node_id = 1U;
    lcfg.boot_id = 0x11U;
    lcfg.expected_node_id = 2U;
    lcfg.pipe_sbo_ttl_ms = ODX_SBO_DEFAULT_TTL_MS;
    lcfg.pipe_req_timeout_ms = 500U;
    lcfg.transport = &bus.transport_a;
    lcfg.transport_ctx = &bus.ctx_a;
    lcfg.crc_profile = ODX_CRC32C;
    odx_link_t link;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&link, &lcfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f32(&link, 1U, "kp", NULL, 0.0F, 10.0F, ODX_RW));
    entries[0].storage.v.f32 = 4.5F;

    sec_nv_t nv;
    memset(&nv, 0, sizeof(nv));
    uint8_t scratch[256];
    const odx_persist_nv_io_t nvio = {sec_nv_read, sec_nv_write, NULL};
    odx_persist_cfg_t pcfg = {&nvio, &nv, scratch, sizeof(scratch), 0U};
    odx_persist_t ps;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_init(&ps, &pcfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_save(&ps, &link));
    TEST_ASSERT_EQUAL_UINT32(1U, nv.erase_calls);

    entries[0].storage.v.f32 = NAN;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_persist_save(&ps, &link));
    TEST_ASSERT_EQUAL_UINT32(1U, nv.erase_calls);

    entries[0].storage.v.f32 = 99.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_persist_save(&ps, &link));
    TEST_ASSERT_EQUAL_UINT32(1U, nv.erase_calls);

    g_param_changed_hits = 0U;
    odx_persist_report_t rep;
    memset(&rep, 0, sizeof(rep));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_load(&ps, &link, &rep));
    TEST_ASSERT_EQUAL_UINT16(1U, rep.restored_count);
    TEST_ASSERT_EQUAL_UINT32(1U, g_param_changed_hits);
    TEST_ASSERT_FLOAT_WITHIN(1e-5F, 4.5F, entries[0].storage.v.f32);

    /* Duplicate PID inside CRC-valid NV slot must be rejected */
    uint8_t bad[64];
    memset(bad, 0, sizeof(bad));
    odx_le_write_u32(&bad[0], ODX_PERSIST_MAGIC);
    odx_le_write_u16(&bad[4], 1U);
    odx_le_write_u16(&bad[6], 2U);
    odx_le_write_u32(&bad[8], 99U);
    odx_le_write_u16(&bad[20], 16U);
    for (size_t r = 0U; r < 2U; ++r) {
        size_t o = 24U + (r * 8U);
        odx_le_write_u16(&bad[o], 1U);
        bad[o + 2U] = ODX_VAL_U32;
        bad[o + 3U] = 4U;
    }
    odx_le_write_u32(&bad[40], odx_crc32c(bad, 40U));
    memcpy(nv.slot[0], bad, 44U);
    memcpy(nv.slot[1], bad, 44U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FOUND, odx_persist_load(&ps, &link, &rep));

    /* bound_ptr != NULL syncs e->storage on load and stores 0/1 byte for ODX_VAL_BOOL; dup PARAM ID
     * fails pre-erase */
    bool flag_b = true;
    uint32_t erase_snap = nv.erase_calls;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_bool(&link, 2U, "en", &flag_b, ODX_RW));
    TEST_ASSERT_TRUE(entries[1].id == 2U);
    entries[0].storage.v.f32 = 3.25F;
    /* Entries[2] is a duplicate PID=1 created directly on entries[2] to verify pre-erase guard */
    entries[2].id = 1U;
    entries[2].kind = ODX_LINK_KIND_PARAM;
    entries[2].val_type = ODX_VAL_F32;
    entries[2].flags = ODX_RW;
    entries[2].bound_ptr = NULL;
    entries[2].storage.type = ODX_VAL_F32;
    entries[2].storage.v.f32 = 2.0F;
    link.entry_count = 3U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_persist_save(&ps, &link));
    TEST_ASSERT_EQUAL_UINT32(erase_snap, nv.erase_calls);

    entries[2].flags = ODX_RO; /* read-only no longer collides among writable PIDs */
    flag_b = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_save(&ps, &link));
    flag_b = false;
    entries[1].storage.v.b = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_persist_load(&ps, &link, &rep));
    TEST_ASSERT_TRUE(flag_b);
    TEST_ASSERT_TRUE(entries[1].storage.v.b);
}
#endif /* ODX_MOD_PERSIST */

typedef struct {
    float x;
    float y;
} test_pt_t;

static odx_status_t on_prep_blob_state(void *ctx, uint16_t cmd_id, const uint8_t *arg, uint16_t len) {
    (void)ctx;
    (void)cmd_id;
    (void)arg;
    (void)len;
    return ODX_ERR_BLOB_STATE;
}

static uint16_t g_last_nack_reason = 0U;
static void on_sbo_done(void *ctx, const odx_cmd_result_t *res) {
    (void)ctx;
    if (res != NULL) { g_last_nack_reason = res->nack_reason; }
}

static void test_scope_schema_and_blob_guards(void) {
#if ODX_MOD_SCOPE
    uint8_t sbuf[16U * 32U];
    odx_scope_t sc;
    odx_scope_cfg_t scfg = {sbuf, sizeof(sbuf), 8U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_init(&sc, &scfg));
    float ch0 = 1.0F, ch1 = 2.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_add_channel(&sc, 10U, ODX_VAL_F32, &ch0));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_scope_add_channel(&sc, 10U, ODX_VAL_F32, &ch1));
    odx_scope_trig_cfg_t tcfg = {ODX_SCOPE_TRIG_MANUAL, 0U, 0.0, 0.0, 1U, 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_arm(&sc, &tcfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_force_trigger(&sc));
    for (uint32_t i = 0U; i < 8U; ++i) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_tick(&sc, i));
    }
    TEST_ASSERT_EQUAL_INT(ODX_SCOPE_STATE_CAPTURED, sc.state);
    TEST_ASSERT_TRUE(odx_scope_export_size(&sc) > 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_scope_add_channel(&sc, 11U, ODX_VAL_F32, &ch1));
    TEST_ASSERT_EQUAL_INT(ODX_SCOPE_STATE_IDLE, sc.state);
    TEST_ASSERT_EQUAL_UINT32(0U, odx_scope_export_size(&sc));
#endif

    static const odx_field_desc_t dup_fields[2] = {ODX_FIELD_NAMED(test_pt_t, x, 1U, ODX_FIELD_F32, "dup"),
                                                   ODX_FIELD_NAMED(test_pt_t, y, 2U, ODX_FIELD_F32, "dup")};
    odx_schema_desc_t sd;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, ODX_SCHEMA_INIT_FOR(&sd, test_pt_t, dup_fields));

    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    odx_app_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    uint8_t rxb[512], txb[512], bdata[8] = {1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};
    odx_session_cfg_t sess_cfg = {
        &bus.pipe_io_a,         &bus.ctx_a, &cbs, NULL, rxb,  sizeof(rxb), txb,  sizeof(txb), 1U, 1U, 2U,
        ODX_SBO_DEFAULT_TTL_MS, 500U,       0U,   0U,   128U, false,       NULL, 0U};
    odx_session_t sess;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&sess, &sess_cfg));
    odx_blob_tx_t btx;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_init(&btx, &sess, 9U, bdata, sizeof(bdata), 0U));
    TEST_ASSERT_TRUE(btx.chunk_size > 0U);

    /* on_cmd_prepare returning ODX_ERR_BLOB_STATE maps to ODX_NACK_BLOB_STATE */
    odx_app_callbacks_t scbs;
    memset(&scbs, 0, sizeof(scbs));
    scbs.on_cmd_prepare = on_prep_blob_state;
    uint8_t srv_rx[512], srv_tx[512];
    odx_session_cfg_t srv_cfg = {&bus.pipe_io_b,
                                 &bus.ctx_b,
                                 &scbs,
                                 NULL,
                                 srv_rx,
                                 sizeof(srv_rx),
                                 srv_tx,
                                 sizeof(srv_tx),
                                 2U,
                                 2U,
                                 1U,
                                 ODX_SBO_DEFAULT_TTL_MS,
                                 500U,
                                 0U,
                                 0U,
                                 128U,
                                 false,
                                 NULL,
                                 0U};
    odx_session_t srv;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&srv, &srv_cfg));
    g_last_nack_reason = ODX_NACK_NONE;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec_sbo(&sess, 7U, NULL, 0U, 200U, on_sbo_done, NULL, NULL));
    uint8_t wire[512];
    for (int iter = 0; iter < 4; ++iter) {
        size_t n1 = odx_mock_pipe_pop(&bus.pipe_a_to_b, wire, sizeof(wire));
        if (n1 > 0U) { (void)odx_session_feed(&srv, wire, n1); }
        size_t n2 = odx_mock_pipe_pop(&bus.pipe_b_to_a, wire, sizeof(wire));
        if (n2 > 0U) { (void)odx_session_feed(&sess, wire, n2); }
    }
    TEST_ASSERT_EQUAL_UINT16(ODX_NACK_BLOB_STATE, g_last_nack_reason);
}

int main(void) {
    UNITY_BEGIN();
#if ODX_MOD_PERSIST
    RUN_TEST(test_persist_null_ptr_pre_erase_and_dup_pid);
#endif
    RUN_TEST(test_scope_schema_and_blob_guards);
    return UNITY_END();
}
