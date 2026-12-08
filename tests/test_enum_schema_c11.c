/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"

#include <stdio.h>
#include <string.h>

#include "fixtures/shared_enum_defs.h"
#include "mock_io.h"
#include "ordatrix/ordatrix.h"
#if !defined(ODX_HAS_MODULE_GUARDS) || defined(ODX_TEST_HAS_PERSIST)
#define ODX_ENUM_TEST_PERSIST 1
#include "ordatrix/odx_persist.h"
#else
#define ODX_ENUM_TEST_PERSIST 0
#endif

int odx_enum_shared_tu2_anchor(void);
void odx_run_enum_edge_tests(void);

typedef enum { U16_MODE_STOP = 0, U16_MODE_READY = 1, U16_MODE_BOOST = 2, U16_MODE_HOLD = 3 } u16_stage_mode_t;
ODX_ENUM(u16_stage_mode_t, U16_MODE_STOP, U16_MODE_READY, U16_MODE_BOOST, U16_MODE_HOLD);

typedef enum {
    C32_E0 = 0,
    C32_E1,
    C32_E2,
    C32_E3,
    C32_E4,
    C32_E5,
    C32_E6,
    C32_E7,
    C32_E8,
    C32_E9,
    C32_E10,
    C32_E11,
    C32_E12,
    C32_E13,
    C32_E14,
    C32_E15,
    C32_E16,
    C32_E17,
    C32_E18,
    C32_E19,
    C32_E20,
    C32_E21,
    C32_E22,
    C32_E23,
    C32_E24,
    C32_E25,
    C32_E26,
    C32_E27,
    C32_E28,
    C32_E29,
    C32_E30,
    C32_E31
} c32_full_enum_t;
ODX_ENUM(c32_full_enum_t, C32_E0, C32_E1, C32_E2, C32_E3, C32_E4, C32_E5, C32_E6, C32_E7, C32_E8, C32_E9, C32_E10,
         C32_E11, C32_E12, C32_E13, C32_E14, C32_E15, C32_E16, C32_E17, C32_E18, C32_E19, C32_E20, C32_E21, C32_E22,
         C32_E23, C32_E24, C32_E25, C32_E26, C32_E27, C32_E28, C32_E29, C32_E30, C32_E31);

void setUp(void) {}
void tearDown(void) {}

typedef struct {
    odx_mock_bus_t bus;
    uint8_t dev_dtx[512];
    uint8_t dev_prx[1024];
    uint8_t dev_ptx[1024];
    odx_link_entry_t dev_entries[16];
    odx_link_t dev;
    uint8_t cli_dtx[512];
    uint8_t cli_prx[1024];
    uint8_t cli_ptx[1024];
    odx_link_entry_t cli_entries[16];
    odx_link_rx_sample_t cli_rx[8];
    odx_link_t cli;
} enum_c11_rig_t;

static void pump_links(enum_c11_rig_t *r, uint32_t ticks) {
    for (uint32_t i = 0U; i < ticks; ++i) {
        odx_mock_bus_advance_ms(&r->bus, 2U);
        (void)odx_link_poll(&r->dev, r->bus.now_ms);
        (void)odx_link_poll(&r->cli, r->bus.now_ms);
        uint8_t pkt[ODX_MAX_FRAME_SIZE + 16U];
        uint16_t plen = 0U;
        size_t n = 0U;
        while ((n = odx_mock_pipe_pop(&r->bus.pipe_a_to_b, pkt, sizeof(pkt))) > 0U) {
            (void)odx_link_feed_bytes(&r->cli, pkt, n);
        }
        while ((n = odx_mock_pipe_pop(&r->bus.pipe_b_to_a, pkt, sizeof(pkt))) > 0U) {
            (void)odx_link_feed_bytes(&r->dev, pkt, n);
        }
        while (odx_mock_dgram_pop(&r->bus.dgram_a_to_b, pkt, &plen)) {
            (void)odx_link_feed_dgram(&r->cli, pkt, plen, r->bus.now_ms);
        }
        while (odx_mock_dgram_pop(&r->bus.dgram_b_to_a, pkt, &plen)) {
            (void)odx_link_feed_dgram(&r->dev, pkt, plen, r->bus.now_ms);
        }
        (void)odx_link_poll(&r->dev, r->bus.now_ms);
        (void)odx_link_poll(&r->cli, r->bus.now_ms);
    }
}

static void init_rig(enum_c11_rig_t *r) {
    memset(r, 0, sizeof(*r));
    odx_mock_bus_init(&r->bus, false);
    odx_link_cfg_t dcfg = {0};
    dcfg.dgram_io = &r->bus.dgram_io_a;
    dcfg.dgram_io_ctx = &r->bus.ctx_a;
    dcfg.pipe_io = &r->bus.pipe_io_a;
    dcfg.pipe_io_ctx = &r->bus.ctx_a;
    dcfg.dgram_tx_buf = r->dev_dtx;
    dcfg.dgram_tx_buf_cap = sizeof(r->dev_dtx);
    dcfg.pipe_rx_buf = r->dev_prx;
    dcfg.pipe_rx_buf_cap = sizeof(r->dev_prx);
    dcfg.pipe_tx_buf = r->dev_ptx;
    dcfg.pipe_tx_buf_cap = sizeof(r->dev_ptx);
    dcfg.entries = r->dev_entries;
    dcfg.entries_cap = 16U;
    dcfg.node_id = 10U;
    dcfg.boot_id = 101U;
    dcfg.expected_node_id = 20U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_init(&r->dev, &dcfg));

    odx_link_cfg_t ccfg = {0};
    ccfg.dgram_io = &r->bus.dgram_io_b;
    ccfg.dgram_io_ctx = &r->bus.ctx_b;
    ccfg.pipe_io = &r->bus.pipe_io_b;
    ccfg.pipe_io_ctx = &r->bus.ctx_b;
    ccfg.dgram_tx_buf = r->cli_dtx;
    ccfg.dgram_tx_buf_cap = sizeof(r->cli_dtx);
    ccfg.pipe_rx_buf = r->cli_prx;
    ccfg.pipe_rx_buf_cap = sizeof(r->cli_prx);
    ccfg.pipe_tx_buf = r->cli_ptx;
    ccfg.pipe_tx_buf_cap = sizeof(r->cli_ptx);
    ccfg.entries = r->cli_entries;
    ccfg.entries_cap = 16U;
    ccfg.rx_cache = r->cli_rx;
    ccfg.rx_cache_cap = 8U;
    ccfg.node_id = 20U;
    ccfg.boot_id = 202U;
    ccfg.expected_node_id = 10U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_init(&r->cli, &ccfg));
}

typedef struct {
    odx_link_remote_item_t items[8];
    uint16_t count;
    bool done;
    odx_status_t st;
} browse_cap_t;

static void on_browse_item_cap(void *ctx, const odx_link_remote_item_t *it) {
    browse_cap_t *c = (browse_cap_t *)ctx;
    if (c->count < 8U) { c->items[c->count++] = *it; }
}

static void on_browse_done_cap(void *ctx, odx_status_t st, uint16_t total, uint16_t next) {
    (void)total;
    (void)next;
    browse_cap_t *c = (browse_cap_t *)ctx;
    c->st = st;
    c->done = true;
}

typedef struct {
    int64_t vals[32];
    char names[32][ODX_LINK_REMOTE_NAME_MAX];
    char type_name[ODX_ENUM_NAME_MAX];
    uint8_t item_calls;
    uint8_t done_count;
    bool done;
    odx_status_t st;
    uint16_t enum_id;
} enum_cap_t;

static void on_enum_item_cap(void *ctx, uint16_t eid, int64_t val, const char *name, size_t nlen) {
    (void)eid;
    enum_cap_t *c = (enum_cap_t *)ctx;
    if (c->item_calls < 32U) {
        c->vals[c->item_calls] = val;
        size_t copy_n = (nlen < (ODX_LINK_REMOTE_NAME_MAX - 1U)) ? nlen : (ODX_LINK_REMOTE_NAME_MAX - 1U);
        memcpy(c->names[c->item_calls], name, copy_n);
        c->names[c->item_calls][copy_n] = '\0';
        c->item_calls++;
    }
}

static void on_enum_done_cap(void *ctx, odx_status_t st, uint16_t eid, const char *tname, size_t tlen, uint8_t cnt) {
    enum_cap_t *c = (enum_cap_t *)ctx;
    c->st = st;
    c->enum_id = eid;
    c->done_count = cnt;
    c->done = true;
    if (tname != NULL) {
        size_t copy_n = (tlen < (ODX_ENUM_NAME_MAX - 1U)) ? tlen : (ODX_ENUM_NAME_MAX - 1U);
        memcpy(c->type_name, tname, copy_n);
        c->type_name[copy_n] = '\0';
    }
}

typedef struct {
    bool done;
    odx_cmd_result_t res;
} cmd_cap_t;

static void on_cmd_cap(void *ctx, const odx_cmd_result_t *r) {
    cmd_cap_t *c = (cmd_cap_t *)ctx;
    c->res = *r;
    c->done = true;
}

typedef struct {
    uint32_t canary_pre;
    int8_t mode_i8;
    uint8_t pad0;
    uint16_t stage_u16;
    uint32_t canary_post;
    int8_t rx_i8;
    uint32_t canary_rx_post;
} guarded_ram_t;

void test_enum_dedup_browse_schema_and_sbo_guards(void) {
    TEST_ASSERT_EQUAL_INT((int)ODX_SM_RUN, odx_enum_shared_tu2_anchor());

    enum_c11_rig_t rig;
    init_rig(&rig);

    guarded_ram_t ram;
    memset(&ram, 0, sizeof(ram));
    ram.canary_pre = 0xDEADBEEFU;
    ram.mode_i8 = (int8_t)ODX_SM_IDLE;
    ram.pad0 = 0xA5U;
    ram.stage_u16 = (uint16_t)U16_MODE_READY;
    ram.canary_post = 0xCAFEBABEU;
    ram.rx_i8 = (int8_t)ODX_SM_FAULT;
    ram.canary_rx_post = 0x12345678U;

    static const odx_enum_item_t equiv_items[] = {
        {(int64_t)ODX_SM_FAULT, "ODX_SM_FAULT"},
        {(int64_t)ODX_SM_IDLE, "ODX_SM_IDLE"},
        {(int64_t)ODX_SM_RUN, "ODX_SM_RUN"},
    };
    static const odx_enum_desc_t equiv_desc = {"shared_motor_mode_t", equiv_items, 3U};

    int32_t cur_mode_val = (int32_t)ODX_SM_IDLE;
    odx_param_opts_t p1 = {0};
    p1.id = 1U;
    p1.enum_def = odx_enum_desc_ptr_shared_motor_mode_t();
    p1.bound_size = 1U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_add(&rig.dev, "prev_mode", ODX_VAL_I32, &ram.mode_i8, &p1));

    odx_stream_opts_t s1 = {0};
    s1.id = 2U;
    s1.period_ms = 20U;
    s1.enum_def = &equiv_desc; /* Distinct pointer, identical content -> deduplicates to enum_id = 1 */
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_add(&rig.dev, "cur_mode", ODX_VAL_I32, &cur_mode_val, &s1));

    odx_param_opts_t p2 = {0};
    p2.id = 3U;
    p2.sbo = true;
    p2.enum_def = odx_enum_desc_ptr_shared_motor_mode_t();
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_add(&rig.dev, "mode_req", ODX_VAL_I32, NULL, &p2));

    odx_param_opts_t p3 = {0};
    p3.id = 4U;
    p3.sbo = true;
    p3.enum_def = &odx_enum_desc_u16_stage_mode_t;
    p3.bound_size = 2U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_add(&rig.dev, "stage", ODX_VAL_U32, &ram.stage_u16, &p3));

    TEST_ASSERT_EQUAL_UINT(1U, rig.dev.cfg.entries[0].enum_id);
    TEST_ASSERT_EQUAL_UINT(1U, rig.dev.cfg.entries[1].enum_id);
    TEST_ASSERT_EQUAL_UINT(1U, rig.dev.cfg.entries[2].enum_id);
    TEST_ASSERT_EQUAL_UINT(2U, rig.dev.cfg.entries[3].enum_id);

    /* Client canary RX stream binding on 1 B signed enum */
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_rx_add_sized(&rig.cli, "cur_mode", ODX_VAL_I32, &ram.rx_i8, 2U, 1U));

    browse_cap_t bc = {0};
    TEST_ASSERT_EQUAL_INT(ODX_OK,
                          odx_link_browse_async(&rig.cli, 0U, 500U, on_browse_item_cap, on_browse_done_cap, &bc));
    pump_links(&rig, 30U);
    TEST_ASSERT_TRUE(bc.done);
    TEST_ASSERT_EQUAL_INT(ODX_OK, bc.st);
    TEST_ASSERT_EQUAL_UINT(4U, bc.count);
    TEST_ASSERT_EQUAL_UINT(1U, bc.items[0].enum_id);
    TEST_ASSERT_EQUAL_UINT(1U, bc.items[1].enum_id);
    TEST_ASSERT_EQUAL_UINT(1U, bc.items[2].enum_id);
    TEST_ASSERT_EQUAL_UINT(2U, bc.items[3].enum_id);

    enum_cap_t ec = {0};
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_enum_get_async(&rig.cli, 1U, 500U, on_enum_item_cap, on_enum_done_cap, &ec));
    pump_links(&rig, 30U);
    TEST_ASSERT_TRUE(ec.done);
    TEST_ASSERT_EQUAL_INT(ODX_OK, ec.st);
    TEST_ASSERT_EQUAL_STRING("shared_motor_mode_t", ec.type_name);
    TEST_ASSERT_EQUAL_UINT(3U, ec.done_count);
    TEST_ASSERT_EQUAL_UINT(3U, ec.item_calls);
    TEST_ASSERT_EQUAL_INT64(-1, ec.vals[0]);
    TEST_ASSERT_EQUAL_STRING("ODX_SM_FAULT", ec.names[0]);
    TEST_ASSERT_EQUAL_INT64(0, ec.vals[1]);
    TEST_ASSERT_EQUAL_STRING("ODX_SM_IDLE", ec.names[1]);
    TEST_ASSERT_EQUAL_INT64(1, ec.vals[2]);
    TEST_ASSERT_EQUAL_STRING("ODX_SM_RUN", ec.names[2]);

    /* 0xFE00 / unregistered 0xFE03 / browse cursor > 0x7DFF rejected cleanly */
    uint8_t out_buf[256];
    uint16_t out_len = sizeof(out_buf);
    TEST_ASSERT_NOT_NULL(rig.dev.session.cfg.callbacks);
    TEST_ASSERT_NOT_NULL(rig.dev.session.cfg.callbacks->on_schema_read);
    TEST_ASSERT_EQUAL_INT(ODX_ERR_SCHEMA_UNKNOWN, rig.dev.session.cfg.callbacks->on_schema_read(
                                                      rig.dev.session.cfg.app_ctx, 0xFE00U, out_buf, &out_len));
    out_len = sizeof(out_buf);
    TEST_ASSERT_EQUAL_INT(ODX_ERR_SCHEMA_UNKNOWN, rig.dev.session.cfg.callbacks->on_schema_read(
                                                      rig.dev.session.cfg.app_ctx, 0xFE03U, out_buf, &out_len));
    out_len = sizeof(out_buf);
    TEST_ASSERT_EQUAL_INT(ODX_ERR_SCHEMA_UNKNOWN, rig.dev.session.cfg.callbacks->on_schema_read(
                                                      rig.dev.session.cfg.app_ctx, 0xFF05U, out_buf, &out_len));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG,
                          odx_link_browse_async(&rig.cli, 0x7E00U, 500U, on_browse_item_cap, on_browse_done_cap, &bc));

    /* Direct CMD_EXEC invalid enum -> ODX_ERR_OUT_OF_RANGE / ODX_NACK_OUT_OF_RANGE; RAM/canaries untouched */
    cmd_cap_t cc = {0};
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_set_i32(&rig.cli, 1U, 99, false, 500U, on_cmd_cap, &cc));
    pump_links(&rig, 30U);
    TEST_ASSERT_TRUE(cc.done);
    TEST_ASSERT_EQUAL_INT(ODX_ERR_OUT_OF_RANGE, cc.res.status);
    TEST_ASSERT_EQUAL_UINT(ODX_NACK_OUT_OF_RANGE, cc.res.nack_reason);
    TEST_ASSERT_EQUAL_INT8((int8_t)ODX_SM_IDLE, ram.mode_i8);

    /* Valid negative enum value on 1 B canary-guarded int8_t */
    memset(&cc, 0, sizeof(cc));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_set_i32(&rig.cli, 1U, -1, false, 500U, on_cmd_cap, &cc));
    pump_links(&rig, 30U);
    TEST_ASSERT_TRUE(cc.done);
    TEST_ASSERT_EQUAL_INT(ODX_OK, cc.res.status);
    TEST_ASSERT_EQUAL_INT8(-1, ram.mode_i8);
    TEST_ASSERT_EQUAL_UINT8(0xA5U, ram.pad0);

    /* SBO CMD_PREPARE invalid -> ODX_NACK_OUT_OF_RANGE; valid -> ODX_OK writing 2 B exact */
    memset(&cc, 0, sizeof(cc));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_set_u32(&rig.cli, 4U, 999U, true, 500U, on_cmd_cap, &cc));
    pump_links(&rig, 30U);
    TEST_ASSERT_TRUE(cc.done);
    TEST_ASSERT_EQUAL_INT(ODX_ERR_OUT_OF_RANGE, cc.res.status);
    TEST_ASSERT_EQUAL_UINT(ODX_NACK_OUT_OF_RANGE, cc.res.nack_reason);

    memset(&cc, 0, sizeof(cc));
    TEST_ASSERT_EQUAL_INT(ODX_OK,
                          odx_link_param_set_u32(&rig.cli, 4U, (uint32_t)U16_MODE_HOLD, true, 500U, on_cmd_cap, &cc));
    pump_links(&rig, 30U);
    TEST_ASSERT_TRUE(cc.done);
    TEST_ASSERT_EQUAL_INT(ODX_OK, cc.res.status);
    TEST_ASSERT_EQUAL_UINT16((uint16_t)U16_MODE_HOLD, ram.stage_u16);

    /* Stream RX 1 B write without canary corruption */
    cur_mode_val = (int32_t)ODX_SM_RUN;
    pump_links(&rig, 20U);
    TEST_ASSERT_EQUAL_INT8((int8_t)ODX_SM_RUN, ram.rx_i8);

    TEST_ASSERT_EQUAL_HEX32(0xDEADBEEFU, ram.canary_pre);
    TEST_ASSERT_EQUAL_HEX8(0xA5U, ram.pad0);
    TEST_ASSERT_EQUAL_HEX32(0xCAFEBABEU, ram.canary_post);
    TEST_ASSERT_EQUAL_HEX32(0x12345678U, ram.canary_rx_post);
}

void test_enum_max_255_dedup_hash_and_32_items(void) {
    odx_link_entry_t entries[260];
    odx_link_t link;
    odx_link_cfg_t cfg = {0};
    cfg.entries = entries;
    cfg.entries_cap = 260U;
    cfg.node_id = 1U;
    cfg.boot_id = 1U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_init(&link, &cfg));

    odx_enum_item_t items[256];
    char names[256][16];
    odx_enum_desc_t descs[256];
    for (uint16_t i = 0U; i < 256U; ++i) {
        (void)snprintf(names[i], sizeof(names[i]), "ET_%u", (unsigned)i);
        items[i].val = (int64_t)i;
        items[i].name = "V";
        descs[i].type_name = names[i];
        descs[i].items = &items[i];
        descs[i].count = 1U;

        odx_param_opts_t opt = {0};
        opt.id = (uint16_t)(i + 1U);
        opt.enum_def = &descs[i];
        odx_status_t st = odx_link_param_add(&link, names[i], ODX_VAL_I32, NULL, &opt);
        if (i < 255U) {
            TEST_ASSERT_EQUAL_INT(ODX_OK, st);
            TEST_ASSERT_EQUAL_UINT((uint8_t)(i + 1U), entries[i].enum_id);
        } else {
            TEST_ASSERT_EQUAL_INT(ODX_ERR_TOO_LARGE, st);
            TEST_ASSERT_EQUAL_UINT16(255U, link.entry_count);
            TEST_ASSERT_EQUAL_UINT16(255U, link.pub_count);
        }
    }

    /* Verify hash sensitivity + 32-item ODX_ENUM encoding */
    entries[0].enum_desc = &odx_enum_desc_c32_full_enum_t;
    uint64_t h1 = odx_link_catalog_hash(&link);
    static const odx_enum_item_t alt_item = {0, "V2"};
    static const odx_enum_desc_t alt_desc = {"ET_0", &alt_item, 1U};
    entries[0].enum_desc = &alt_desc;
    uint64_t h2 = odx_link_catalog_hash(&link);
    TEST_ASSERT_NOT_EQUAL_UINT64(h1, h2);
}

#if ODX_ENUM_TEST_PERSIST
typedef struct {
    uint8_t slot[2][512];
} persist_nv_t;

static odx_status_t p_nv_read(void *ctx, uint8_t s, uint32_t off, uint8_t *dst, size_t n) {
    persist_nv_t *nv = (persist_nv_t *)ctx;
    memcpy(dst, nv->slot[s] + off, n);
    return ODX_OK;
}

static odx_status_t p_nv_ew(void *ctx, uint8_t s, const uint8_t *src, size_t n) {
    persist_nv_t *nv = (persist_nv_t *)ctx;
    memcpy(nv->slot[s], src, n);
    return ODX_OK;
}

void test_enum_persist_narrow_and_validation(void) {
    persist_nv_t nv = {0};
    uint8_t scratch[512] = {0};
    odx_persist_nv_io_t nvio = {p_nv_read, p_nv_ew, NULL};
    odx_persist_t persist;
    odx_persist_cfg_t pcfg = {&nvio, &nv, scratch, sizeof(scratch), sizeof(scratch)};
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_persist_init(&persist, &pcfg));

    odx_link_entry_t entries[4];
    odx_link_t link;
    odx_link_cfg_t lcfg = {0};
    lcfg.entries = entries;
    lcfg.entries_cap = 4U;
    lcfg.node_id = 1U;
    lcfg.boot_id = 1U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_init(&link, &lcfg));

    guarded_ram_t ram = {0x11223344U, (int8_t)ODX_SM_FAULT, 0x5AU, (uint16_t)U16_MODE_BOOST, 0x99887766U, 0, 0};
    odx_param_opts_t p1 = {0};
    p1.id = 1U;
    p1.enum_def = odx_enum_desc_ptr_shared_motor_mode_t();
    p1.bound_size = 1U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_add(&link, "m8", ODX_VAL_I32, &ram.mode_i8, &p1));

    odx_param_opts_t p2 = {0};
    p2.id = 2U;
    p2.enum_def = &odx_enum_desc_u16_stage_mode_t;
    p2.bound_size = 2U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_add(&link, "s16", ODX_VAL_U32, &ram.stage_u16, &p2));

    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_persist_save(&persist, &link));

    ram.mode_i8 = (int8_t)ODX_SM_RUN;
    ram.stage_u16 = (uint16_t)U16_MODE_STOP;
    odx_persist_report_t rep = {0};
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_persist_load(&persist, &link, &rep));
    TEST_ASSERT_EQUAL_UINT16(2U, rep.restored_count);
    TEST_ASSERT_EQUAL_INT8((int8_t)ODX_SM_FAULT, ram.mode_i8);
    TEST_ASSERT_EQUAL_UINT16((uint16_t)U16_MODE_BOOST, ram.stage_u16);
    TEST_ASSERT_EQUAL_HEX32(0x11223344U, ram.canary_pre);
    TEST_ASSERT_EQUAL_HEX8(0x5AU, ram.pad0);
    TEST_ASSERT_EQUAL_HEX32(0x99887766U, ram.canary_post);

    /* Invalid RAM enum rejects save cleanly */
    ram.mode_i8 = 42;
    TEST_ASSERT_EQUAL_INT(ODX_ERR_OUT_OF_RANGE, odx_persist_save(&persist, &link));

    /* Swapping descriptor without old value skips stale saved value without corrupting RAM */
    ram.mode_i8 = (int8_t)ODX_SM_RUN;
    static const odx_enum_item_t no_fault_items[] = {{0, "ODX_SM_IDLE"}, {1, "ODX_SM_RUN"}};
    static const odx_enum_desc_t no_fault_desc = {"shared_motor_mode_t", no_fault_items, 2U};
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_set_enum(&link, 1U, ODX_LINK_KIND_PARAM, &no_fault_desc, 1U));
    memset(&rep, 0, sizeof(rep));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_persist_load(&persist, &link, &rep));
    TEST_ASSERT_EQUAL_UINT16(1U, rep.restored_count);
    TEST_ASSERT_EQUAL_UINT16(1U, rep.skipped_count);
    TEST_ASSERT_EQUAL_INT8((int8_t)ODX_SM_RUN, ram.mode_i8);
}
#endif

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_enum_dedup_browse_schema_and_sbo_guards);
    RUN_TEST(test_enum_max_255_dedup_hash_and_32_items);
#if ODX_ENUM_TEST_PERSIST
    RUN_TEST(test_enum_persist_narrow_and_validation);
#endif
    RUN_TEST(odx_run_enum_edge_tests);
    return UNITY_END();
}
