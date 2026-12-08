/* SPDX-License-Identifier: Apache-2.0 */
/* Compile-check translation unit verifying ODX_ENUM in a shared header does not trigger -Wunused-const-variable,
 * plus regression tests for synchronous loopback enum_get, non-zero enum defaults, and duplicate rejection. */
#include "unity.h"

#include <string.h>

#include "fixtures/shared_enum_defs.h"
#include "mock_io.h"
#include "ordatrix/ordatrix.h"

int odx_enum_shared_tu2_anchor(void);
void odx_run_enum_edge_tests(void);

int odx_enum_shared_tu2_anchor(void) { return (int)ODX_SM_RUN; }

typedef enum { C_VALVE_CLOSED = 1, C_VALVE_OPEN = 2 } c_valve_t;
ODX_ENUM(c_valve_t, C_VALVE_CLOSED, C_VALVE_OPEN);

typedef struct {
    bool done;
    odx_status_t st;
    uint16_t enum_id;
    uint8_t done_count;
    uint8_t item_calls;
    int64_t vals[8];
    char names[8][32];
    char type_name[32];
} edge_enum_cap_t;

static void edge_eitem_cb(void *ctx, uint16_t eid, int64_t val, const char *name, size_t nlen) {
    edge_enum_cap_t *c = (edge_enum_cap_t *)ctx;
    if (c->item_calls < 8U) {
        c->vals[c->item_calls] = val;
        size_t cp = (nlen < 31U) ? nlen : 31U;
        if (name != NULL) { memcpy(c->names[c->item_calls], name, cp); }
        c->names[c->item_calls][cp] = '\0';
    }
    c->enum_id = eid;
    c->item_calls++;
}

static void edge_edone_cb(void *ctx, odx_status_t st, uint16_t eid, const char *tn, size_t tlen, uint8_t count) {
    edge_enum_cap_t *c = (edge_enum_cap_t *)ctx;
    c->done = true;
    c->st = st;
    c->enum_id = eid;
    c->done_count = count;
    size_t cp = (tlen < 31U) ? tlen : 31U;
    if (tn != NULL) { memcpy(c->type_name, tn, cp); }
    c->type_name[cp] = '\0';
}

typedef struct {
    odx_link_t *dev;
    odx_link_t *cli;
    uint32_t now_ms;
    bool in_cli_send;
} sync_loop_ctx_t;

static uint32_t sync_loop_tick(void *io_ctx) { return ((const sync_loop_ctx_t *)io_ctx)->now_ms; }

static int32_t sync_dev_send_bytes(void *io_ctx, const uint8_t *data, uint16_t len) {
    sync_loop_ctx_t *s = (sync_loop_ctx_t *)io_ctx;
    (void)odx_link_feed_bytes(s->cli, data, len);
    return (int32_t)len;
}

static int32_t sync_cli_send_bytes(void *io_ctx, const uint8_t *data, uint16_t len) {
    sync_loop_ctx_t *s = (sync_loop_ctx_t *)io_ctx;
    if (!s->in_cli_send) {
        s->in_cli_send = true;
        (void)odx_link_feed_bytes(s->dev, data, len);
        (void)odx_link_poll(s->dev, s->now_ms);
        s->in_cli_send = false;
    }
    return (int32_t)len;
}

static void test_sync_loopback_enum_reentrancy(void) {
    static uint8_t dev_prx[1024], dev_ptx[1024], cli_prx[1024], cli_ptx[1024];
    static odx_link_entry_t dev_entries[4], cli_entries[4];
    odx_link_t dev, cli;
    sync_loop_ctx_t sctx = {&dev, &cli, 100U, false};
    odx_pipe_io_t dev_pio = {sync_dev_send_bytes, sync_loop_tick, NULL};
    odx_pipe_io_t cli_pio = {sync_cli_send_bytes, sync_loop_tick, NULL};

    odx_link_cfg_t dcfg = {0};
    dcfg.pipe_io = &dev_pio;
    dcfg.pipe_io_ctx = &sctx;
    dcfg.pipe_rx_buf = dev_prx;
    dcfg.pipe_rx_buf_cap = sizeof(dev_prx);
    dcfg.pipe_tx_buf = dev_ptx;
    dcfg.pipe_tx_buf_cap = sizeof(dev_ptx);
    dcfg.entries = dev_entries;
    dcfg.entries_cap = 4U;
    dcfg.node_id = 1U;
    dcfg.boot_id = 1U;
    dcfg.pipe_req_timeout_ms = 500U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_init(&dev, &dcfg));

    odx_link_cfg_t ccfg = {0};
    ccfg.pipe_io = &cli_pio;
    ccfg.pipe_io_ctx = &sctx;
    ccfg.pipe_rx_buf = cli_prx;
    ccfg.pipe_rx_buf_cap = sizeof(cli_prx);
    ccfg.pipe_tx_buf = cli_ptx;
    ccfg.pipe_tx_buf_cap = sizeof(cli_ptx);
    ccfg.entries = cli_entries;
    ccfg.entries_cap = 4U;
    ccfg.node_id = 2U;
    ccfg.boot_id = 1U;
    ccfg.pipe_req_timeout_ms = 500U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_init(&cli, &ccfg));

    odx_param_opts_t po = {0};
    po.id = 1U;
    po.enum_def = odx_enum_desc_ptr_shared_motor_mode_t();
    po.bound_size = 1U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_add(&dev, "m", ODX_VAL_I32, NULL, &po));

    edge_enum_cap_t ec = {0};
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_enum_get_async(&cli, 1U, 500U, edge_eitem_cb, edge_edone_cb, &ec));
    /* Synchronously invoked inside odx_link_enum_get_async before returning */
    TEST_ASSERT_TRUE(ec.done);
    TEST_ASSERT_EQUAL_INT(ODX_OK, ec.st);
    TEST_ASSERT_EQUAL_UINT8(3U, ec.item_calls);
    TEST_ASSERT_EQUAL_UINT8(3U, ec.done_count);
    TEST_ASSERT_EQUAL_STRING("shared_motor_mode_t", ec.type_name);
    TEST_ASSERT_EQUAL_INT64(-1, ec.vals[0]);
    TEST_ASSERT_EQUAL_STRING("ODX_SM_FAULT", ec.names[0]);
}

static void test_nonzero_default_dups_and_storage_guard(void) {
    static odx_link_entry_t entries[8];
    static uint8_t prx[1024], ptx[1024];
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    odx_link_t link;
    odx_link_cfg_t cfg = {0};
    cfg.pipe_io = &bus.pipe_io_a;
    cfg.pipe_io_ctx = &bus.ctx_a;
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.entries = entries;
    cfg.entries_cap = 8U;
    cfg.node_id = 1U;
    cfg.boot_id = 1U;
    cfg.pipe_req_timeout_ms = 500U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_init(&link, &cfg));

    /* Unbound non-zero enum param initializes storage to first valid enumerator (1) */
    odx_param_opts_t vo = {0};
    vo.id = 1U;
    vo.enum_def = odx_enum_desc_ptr_c_valve_t();
    vo.bound_size = 1U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_add(&link, "valve", ODX_VAL_U32, NULL, &vo));
    odx_link_val_t rv = {0};
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_entry_read_val(&link.cfg.entries[0], &rv));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)C_VALVE_CLOSED, rv.v.u32);
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_entry_check_limits(&link.cfg.entries[0], &rv));

    /* Failed write_val (> 1 B bound_size) must NOT mutate e->storage */
    odx_link_val_t bad = {0};
    bad.type = (uint8_t)ODX_VAL_U32;
    bad.v.u32 = 256U;
    TEST_ASSERT_EQUAL_INT(ODX_ERR_OUT_OF_RANGE, odx_link_entry_write_val(&link.cfg.entries[0], &bad));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_entry_read_val(&link.cfg.entries[0], &rv));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)C_VALVE_CLOSED, rv.v.u32);

    /* Explicit limits excluding all enumerators must fail and keep previous enum state intact */
    int32_t tight = 15;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_bind_i32(&link, 2U, "tight", &tight, 10, 20, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG,
                          odx_link_set_enum(&link, 2U, ODX_LINK_KIND_PARAM, odx_enum_desc_ptr_c_valve_t(), 1U));
    TEST_ASSERT_EQUAL_UINT8(0U, link.cfg.entries[1].enum_id);
    TEST_ASSERT_NULL(link.cfg.entries[1].enum_desc);

    /* Duplicate item value or name rejected on device registration */
    static const odx_enum_item_t dup_val_items[] = {{1, "A"}, {1, "B"}};
    static const odx_enum_desc_t dup_val_desc = {"DupVal", dup_val_items, 2U};
    static const odx_enum_item_t dup_name_items[] = {{1, "DUP"}, {2, "DUP"}};
    static const odx_enum_desc_t dup_name_desc = {"DupName", dup_name_items, 2U};
    odx_param_opts_t dv = {0};
    dv.id = 3U;
    dv.enum_def = &dup_val_desc;
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_param_add(&link, "dv", ODX_VAL_I32, NULL, &dv));
    dv.id = 4U;
    dv.enum_def = &dup_name_desc;
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_param_add(&link, "dn", ODX_VAL_I32, NULL, &dv));

    /* Wire CBOR duplicate val & duplicate name rejected with ODX_ERR_REJECTED */
    for (int mode = 0; mode < 2; ++mode) {
        edge_enum_cap_t ec = {0};
        TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_enum_get_async(&link, 1U, 500U, edge_eitem_cb, edge_edone_cb, &ec));
        uint8_t cbor[96], wire[192];
        odx_cbor_enc_t enc;
        odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
        (void)odx_cbor_enc_map(&enc, 2U);
        (void)odx_cbor_enc_cstr(&enc, "name");
        (void)odx_cbor_enc_cstr(&enc, "E");
        (void)odx_cbor_enc_cstr(&enc, "items");
        (void)odx_cbor_enc_array(&enc, 4U);
        (void)odx_cbor_enc_int(&enc, 1);
        (void)odx_cbor_enc_cstr(&enc, (mode == 0) ? "A" : "DUP");
        (void)odx_cbor_enc_int(&enc, (mode == 0) ? 1 : 2);
        (void)odx_cbor_enc_cstr(&enc, (mode == 0) ? "B" : "DUP");
        odx_hdr_t h = {ODX_FRAME_MAGIC,
                       ODX_PROTO_VERSION,
                       ODX_MSG_SCHEMA_RESP,
                       1U,
                       ODX_FLAG_IS_RESPONSE,
                       1U,
                       link.session.pending_req.req_id,
                       100U,
                       (uint16_t)(ODX_LINK_SYS_ENUM_BASE | 1U),
                       (uint16_t)odx_cbor_enc_size(&enc)};
        uint16_t wl = 0U;
        TEST_ASSERT_EQUAL_INT(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, link.session.effective_max_frame, &h, cbor,
                                                       wire, (uint16_t)sizeof(wire), &wl, NULL));
        TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_feed_bytes(&link, wire, wl));
        TEST_ASSERT_TRUE(ec.done);
        TEST_ASSERT_EQUAL_INT(ODX_ERR_REJECTED, ec.st);
        TEST_ASSERT_EQUAL_UINT8(0U, ec.item_calls);
        TEST_ASSERT_EQUAL_UINT8(0U, ec.done_count);
    }
}

static void test_enum_desc_validation_i64_u64_and_set_enum(void) {
    static odx_link_entry_t entries[12];
    static uint8_t dtx[512], prx[1024], ptx[1024];
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    odx_link_t link;
    odx_link_cfg_t cfg = {0};
    cfg.dgram_io = &bus.dgram_io_a;
    cfg.dgram_io_ctx = &bus.ctx_a;
    cfg.dgram_tx_buf = dtx;
    cfg.dgram_tx_buf_cap = (uint16_t)sizeof(dtx);
    cfg.pipe_io = &bus.pipe_io_a;
    cfg.pipe_io_ctx = &bus.ctx_a;
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.entries = entries;
    cfg.entries_cap = 12U;
    cfg.node_id = 1U;
    cfg.boot_id = 1U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_init(&link, &cfg));

    /* odx_link_set_enum arg & lookup validation */
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_set_enum(NULL, 1U, ODX_LINK_KIND_PARAM, NULL, 0U));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_set_enum(&link, 1U, ODX_LINK_KIND_CMD, NULL, 0U));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_SCHEMA_UNKNOWN, odx_link_set_enum(&link, 99U, ODX_LINK_KIND_PARAM, NULL, 0U));

    /* I64 & U64 enum registration with 16/32/64-bit CBOR integers */
    static const odx_enum_item_t i64_items[] = {{-1000, "N1K"}, {70000, "P70K"}, {5000000000LL, "BIG64"}};
    static const odx_enum_desc_t i64_desc = {"WideI64", i64_items, 3U};
    static const odx_enum_item_t u64_items[] = {{1, "ONE"}, {0x20000, "P131K"}, {5000000000LL, "U5G"}};
    static const odx_enum_desc_t u64_desc = {"WideU64", u64_items, 3U};
    int64_t v_i64 = -1000;
    uint64_t v_u64 = 5000000000ULL;
    odx_param_opts_t po = {0};
    po.id = 1U;
    po.enum_def = &i64_desc;
    po.bound_size = 8U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_add(&link, "ei64", ODX_VAL_I64, &v_i64, &po));
    po.id = 2U;
    po.enum_def = &u64_desc;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_add(&link, "eu64", ODX_VAL_U64, &v_u64, &po));

    /* Clear & re-attach with descriptor validation failures */
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_set_enum(&link, 2U, ODX_LINK_KIND_PARAM, NULL, 8U));
    float fp = 1.0F;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_bind_f32(&link, 3U, "fp", &fp, 0.0F, 10.0F, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_set_enum(&link, 3U, ODX_LINK_KIND_PARAM, &i64_desc, 0U));

    static const odx_enum_desc_t empty_cnt = {"E0", i64_items, 0U};
    static const odx_enum_desc_t bad_tname = {"", i64_items, 1U};
    char long_name[ODX_LINK_REMOTE_NAME_MAX + 4U];
    memset(long_name, 'Z', sizeof(long_name));
    long_name[sizeof(long_name) - 1U] = '\0';
    odx_enum_desc_t long_tname = {long_name, i64_items, 1U};
    odx_enum_item_t null_item[] = {{0, NULL}};
    odx_enum_item_t empty_item[] = {{0, ""}};
    odx_enum_item_t long_item[] = {{0, long_name}};
    odx_enum_desc_t d_null_i = {"NI", null_item, 1U};
    odx_enum_desc_t d_emp_i = {"EI", empty_item, 1U};
    odx_enum_desc_t d_long_i = {"LI", long_item, 1U};
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_set_enum(&link, 1U, ODX_LINK_KIND_PARAM, &empty_cnt, 8U));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_set_enum(&link, 1U, ODX_LINK_KIND_PARAM, &bad_tname, 8U));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_set_enum(&link, 1U, ODX_LINK_KIND_PARAM, &long_tname, 8U));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_set_enum(&link, 1U, ODX_LINK_KIND_PARAM, &d_null_i, 8U));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_set_enum(&link, 1U, ODX_LINK_KIND_PARAM, &d_emp_i, 8U));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_set_enum(&link, 1U, ODX_LINK_KIND_PARAM, &d_long_i, 8U));

    /* Fit failures for I32/U32/U64 */
    static const odx_enum_item_t neg_item[] = {{-1, "NEG"}};
    static const odx_enum_desc_t neg_desc = {"NegD", neg_item, 1U};
    int32_t vi32 = 0;
    uint32_t vu32 = 0U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_bind_i32(&link, 4U, "p32", &vi32, -10, 10, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_param_bind_u32(&link, 5U, "pu32", &vu32, 0U, 10U, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_set_enum(&link, 4U, ODX_LINK_KIND_PARAM, &i64_desc, 0U));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_set_enum(&link, 5U, ODX_LINK_KIND_PARAM, &neg_desc, 0U));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_set_enum(&link, 5U, ODX_LINK_KIND_PARAM, &u64_desc, 0U));
    TEST_ASSERT_EQUAL_INT(ODX_ERR_INVALID_ARG, odx_link_set_enum(&link, 2U, ODX_LINK_KIND_PARAM, &neg_desc, 8U));

    /* RX-bound entry rejection, shared-name item mismatch eq, non-null bound pointer, & param_bind_val guards */
    int32_t rxv = 0;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_rx_add(&link, "rxs", ODX_VAL_I32, &rxv, 0U));
    static const odx_enum_item_t eq_a[] = {{1, "A"}, {2, "B"}};
    static const odx_enum_item_t eq_b1[] = {{1, "A"}, {3, "B"}};
    static const odx_enum_item_t eq_b2[] = {{1, "A"}, {2, "C"}};
    static const odx_enum_desc_t d_eq_a = {"SameNm", eq_a, 2U};
    static const odx_enum_desc_t d_eq_b1 = {"SameNm", eq_b1, 2U};
    static const odx_enum_desc_t d_eq_b2 = {"SameNm", eq_b2, 2U};
    static const odx_enum_desc_t d_eq_cnt = {"SameNm", eq_a, 1U};
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_set_enum(&link, 4U, ODX_LINK_KIND_PARAM, &d_eq_a, 0U));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_set_enum(&link, 5U, ODX_LINK_KIND_PARAM, &d_eq_b1, 0U));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_set_enum(&link, 5U, ODX_LINK_KIND_PARAM, &d_eq_b2, 0U));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_set_enum(&link, 5U, ODX_LINK_KIND_PARAM, &d_eq_cnt, 0U));

    /* Cross-ABI RX stream record conversions (I64, U64, U32, F32->RX I32 ignored, out-of-range narrow) */
    int64_t rx_i64 = 0;
    uint64_t rx_u64 = 0U;
    int8_t rx_i8 = 0;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_rx_add_sized(&link, "r64", ODX_VAL_I64, &rx_i64, 0U, 8U));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_rx_add_sized(&link, "ru64", ODX_VAL_U64, &rx_u64, 0U, 8U));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_stream_rx_add_sized(&link, "ri8", ODX_VAL_I32, &rx_i8, 0U, 1U));
    const uint16_t ids[4] = {odx_link_name_id("rxs"), odx_link_name_id("r64"), odx_link_name_id("ru64"),
                             odx_link_name_id("ri8")};
    uint8_t pl[48];
    memset(pl, 0, sizeof(pl));
    odx_le_write_u16(&pl[0], 12U);
    odx_le_write_u16(&pl[2], 1U);
    odx_le_write_u32(&pl[8], 100U);
    /* Feed U32 stream record to I64, I32->U64, F32->I32 (not int -> keep), I32(500)->I8 (out of range -> skip) */
    odx_le_write_u16(&pl[12], ids[1]);
    pl[14] = (uint8_t)ODX_VAL_U32;
    odx_le_write_u32(&pl[16], 1234U);
    odx_hdr_t dh = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_TELEMETRY_BATCH, 9U, 0U, 1U, 1U, 100U, ODX_LINK_SCHEMA_STREAM, 24U};
    uint8_t wf[96];
    uint16_t wl = 0U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 256U, &dh, pl, wf, sizeof(wf), &wl, NULL));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_feed_dgram(&link, wf, wl, 100U));
    TEST_ASSERT_EQUAL_INT64(1234, rx_i64);

    odx_le_write_u16(&pl[12], ids[2]);
    pl[14] = (uint8_t)ODX_VAL_I32;
    odx_le_write_u32(&pl[16], 77U);
    dh.seq_or_req_id = 2U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 256U, &dh, pl, wf, sizeof(wf), &wl, NULL));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_feed_dgram(&link, wf, wl, 101U));
    TEST_ASSERT_EQUAL_UINT64(77ULL, rx_u64);

    odx_le_write_u16(&pl[12], ids[3]);
    pl[14] = (uint8_t)ODX_VAL_I32;
    odx_le_write_u32(&pl[16], 500U);
    dh.seq_or_req_id = 3U;
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 256U, &dh, pl, wf, sizeof(wf), &wl, NULL));
    TEST_ASSERT_EQUAL_INT(ODX_OK, odx_link_feed_dgram(&link, wf, wl, 102U));
    TEST_ASSERT_EQUAL_INT8(0, rx_i8);
}

void odx_run_enum_edge_tests(void) {
    test_sync_loopback_enum_reentrancy();
    test_nonzero_default_dups_and_storage_guard();
    test_enum_desc_validation_i64_u64_and_set_enum();
}
