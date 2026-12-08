/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"

#include <math.h>
#include <string.h>

#include "mock_io.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/odx_units.h"
#include "ordatrix/odx_xfer.h"
#include "ordatrix/ordatrix.h"

void setUp(void) {}
void tearDown(void) {}

static void edge_cmd_cb(void *ctx, const odx_cmd_result_t *r) {
    odx_cmd_result_t *out = (odx_cmd_result_t *)ctx;
    *out = *r;
}

static void edge_browse_item_cb(void *ctx, const odx_link_remote_item_t *it) {
    (void)ctx;
    (void)it;
}

static void edge_browse_done_cb(void *ctx, odx_status_t st, uint16_t tot, uint16_t next) {
    (void)ctx;
    (void)st;
    (void)tot;
    (void)next;
}

static odx_status_t edge_blob_chunk(void *ctx, uint16_t id, uint32_t off, const uint8_t *d, uint16_t len) {
    (void)id;
    (void)off;
    (void)d;
    (void)len;
    (*(uint32_t *)ctx)++;
    return ODX_OK;
}

static odx_status_t edge_blob_commit(void *ctx, uint16_t id, uint32_t tot, uint32_t crc) {
    (void)id;
    (void)tot;
    (void)crc;
    (*(uint32_t *)ctx) += 100U;
    return ODX_OK;
}

static void edge_blob_abort(void *ctx, uint16_t id, odx_status_t reason) {
    (void)id;
    (void)reason;
    (*(uint32_t *)ctx) += 1000U;
}

static int32_t edge_reader_err(void *ctx, uint32_t off, uint8_t *dst, uint16_t len) {
    (void)ctx;
    (void)off;
    (void)dst;
    (void)len;
    return (int32_t)ODX_ERR_IO;
}

static int32_t edge_reader_short(void *ctx, uint32_t off, uint8_t *dst, uint16_t len) {
    (void)ctx;
    (void)off;
    if (len > 0U) { dst[0] = 0x5AU; }
    return (len > 1U) ? (int32_t)(len - 1U) : 0;
}

static void init_edge_link(odx_link_t *lnk, odx_mock_bus_t *bus, bool dir_b, uint8_t *utx, uint16_t utx_cap,
                           uint8_t *trx, size_t trx_cap, uint8_t *ttx, size_t ttx_cap, odx_link_entry_t *entries,
                           uint16_t entries_cap, odx_link_rx_sample_t *rxc, uint16_t rxc_cap, bool dgram_only,
                           bool unified) {
    static const odx_link_callbacks_t cbs = {NULL, NULL, NULL, NULL, NULL, NULL, NULL};
    memset(lnk, 0, sizeof(*lnk));
    odx_link_cfg_t cfg;
    odx_link_cfg_init(&cfg, dir_b ? 2U : 1U, dir_b ? 0x22U : 0x11U);
    cfg.expected_node_id = dir_b ? 1U : 2U;
    if (!unified) {
        cfg.dgram_io = dir_b ? &bus->dgram_io_b : &bus->dgram_io_a;
        cfg.dgram_io_ctx = dir_b ? &bus->ctx_b : &bus->ctx_a;
        cfg.dgram_tx_buf = utx;
        cfg.dgram_tx_buf_cap = utx_cap;
        cfg.dgram_max_frame = 256U;
    }
    if (!dgram_only) {
        cfg.pipe_io = dir_b ? &bus->pipe_io_b : &bus->pipe_io_a;
        cfg.pipe_io_ctx = dir_b ? &bus->ctx_b : &bus->ctx_a;
        cfg.pipe_rx_buf = trx;
        cfg.pipe_rx_buf_cap = trx_cap;
        cfg.pipe_tx_buf = ttx;
        cfg.pipe_tx_buf_cap = ttx_cap;
        cfg.pipe_max_frame = 256U;
    }
    cfg.entries = entries;
    cfg.entries_cap = entries_cap;
    cfg.rx_cache = rxc;
    cfg.rx_cache_cap = rxc_cap;
    cfg.callbacks = &cbs;
    cfg.pipe_sbo_ttl_ms = 200U;
    cfg.pipe_req_timeout_ms = 200U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(lnk, &cfg));
}

static void pump_edge_links(odx_mock_bus_t *bus, odx_link_t *a, odx_link_t *b, int n) {
    uint8_t d[ODX_MAX_FRAME_SIZE + 16U];
    uint16_t dl = 0U;
    uint8_t p[2048];
    for (int i = 0; i < n; ++i) {
        bus->now_ms += 5U;
        while (odx_mock_dgram_pop(&bus->dgram_a_to_b, d, &dl)) {
            (void)odx_link_feed_dgram(b, d, dl, bus->now_ms);
        }
        while (odx_mock_dgram_pop(&bus->dgram_b_to_a, d, &dl)) {
            (void)odx_link_feed_dgram(a, d, dl, bus->now_ms);
        }
        size_t pr = odx_mock_pipe_pop(&bus->pipe_a_to_b, p, sizeof(p));
        if (pr > 0U) { (void)odx_link_feed_pipe(b, p, pr); }
        pr = odx_mock_pipe_pop(&bus->pipe_b_to_a, p, sizeof(p));
        if (pr > 0U) { (void)odx_link_feed_pipe(a, p, pr); }
        (void)odx_link_poll(a, bus->now_ms);
        (void)odx_link_poll(b, bus->now_ms);
    }
}

void test_units_all_codes_and_si_prefixes(void) {
    TEST_ASSERT_FALSE(odx_si_prefix_valid((int8_t)-25));
    TEST_ASSERT_TRUE(odx_si_prefix_valid(ODX_SI_YOCTO));
    TEST_ASSERT_TRUE(odx_si_prefix_valid(ODX_SI_YOTTA));
    TEST_ASSERT_FALSE(odx_si_prefix_valid((int8_t)25));
    for (int e = -25; e <= 25; ++e) {
        TEST_ASSERT_NOT_NULL(odx_si_prefix_symbol((int8_t)e));
    }
    TEST_ASSERT_EQUAL_STRING("y", odx_si_prefix_symbol(ODX_SI_YOCTO));
    TEST_ASSERT_EQUAL_STRING("da", odx_si_prefix_symbol(ODX_SI_DECA));
    TEST_ASSERT_EQUAL_STRING("Y", odx_si_prefix_symbol(ODX_SI_YOTTA));
    TEST_ASSERT_EQUAL_STRING("", odx_si_prefix_symbol((int8_t)7));
    for (uint16_t u = 0U; u <= 100U; ++u) {
        TEST_ASSERT_NOT_NULL(odx_unit_symbol(u));
    }
    TEST_ASSERT_EQUAL_STRING("", odx_unit_symbol(ODX_UNIT_NONE));
    TEST_ASSERT_EQUAL_STRING("1", odx_unit_symbol(ODX_UNIT_ONE));
    TEST_ASSERT_EQUAL_STRING("ppm", odx_unit_symbol(ODX_UNIT_PPM));
    TEST_ASSERT_EQUAL_STRING("rpm", odx_unit_symbol(ODX_UNIT_RPM));
    TEST_ASSERT_EQUAL_STRING("V", odx_unit_symbol(ODX_UNIT_VOLT));
    TEST_ASSERT_EQUAL_STRING("B/s", odx_unit_symbol(ODX_UNIT_BYTE_PER_SEC));
    TEST_ASSERT_EQUAL_STRING("", odx_unit_symbol(ODX_UNIT_USER_MIN));
}

void test_legacy_transport_bridge_and_io_guards(void) {
    TEST_ASSERT_EQUAL_UINT32(0U, odx_transport_now_ms(NULL, NULL));
    TEST_ASSERT_FALSE(odx_transport_is_ready(NULL, NULL));

    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    odx_link_t lnk;
    uint8_t utx[256], trx[1024], ttx[1024];
    odx_link_entry_t entries[8];
    odx_link_rx_sample_t rxc[4];
    init_edge_link(&lnk, &bus, false, utx, sizeof(utx), trx, sizeof(trx), ttx, sizeof(ttx), entries, 8U, rxc, 4U, false,
                   false);
    const odx_transport_t *lt = &lnk.transport_bridge;
    TEST_ASSERT_FALSE(lt->is_ready(NULL));
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_IO, lt->send_fast(NULL, (const uint8_t *)"x", 1U));
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_IO, lt->send_reliable(NULL, (const uint8_t *)"x", 1U));
    TEST_ASSERT_EQUAL_UINT32(0U, lt->get_tick_ms(NULL));

    bus.now_ms = 123U;
    TEST_ASSERT_TRUE(lt->is_ready(lnk.active_transport_ctx));
    TEST_ASSERT_EQUAL_UINT32(123U, lt->get_tick_ms(lnk.active_transport_ctx));
    TEST_ASSERT_EQUAL_INT32(1, lt->send_fast(lnk.active_transport_ctx, (const uint8_t *)"a", 1U));
    TEST_ASSERT_EQUAL_INT32(1, lt->send_reliable(lnk.active_transport_ctx, (const uint8_t *)"b", 1U));

    odx_link_t dlnk;
    init_edge_link(&dlnk, &bus, false, utx, sizeof(utx), NULL, 0U, NULL, 0U, entries, 8U, rxc, 4U, true, false);
    const odx_transport_t *dt = &dlnk.transport_bridge;
    TEST_ASSERT_TRUE(dt->is_ready(dlnk.active_transport_ctx));
    TEST_ASSERT_EQUAL_UINT32(123U, dt->get_tick_ms(dlnk.active_transport_ctx));

    odx_transport_t custom_t;
    memset(&custom_t, 0, sizeof(custom_t));
    custom_t.send_fast = bus.transport_a.send_fast;
    TEST_ASSERT_TRUE(odx_transport_is_ready(&custom_t, &bus.ctx_a));
    TEST_ASSERT_EQUAL_UINT32(0U, odx_transport_now_ms(&custom_t, &bus.ctx_a));
    odx_link_t tlnk;
    odx_link_cfg_t tcfg;
    odx_link_cfg_init(&tcfg, 1U, 1U);
    tcfg.transport = &custom_t;
    tcfg.transport_ctx = &bus.ctx_a;
    tcfg.dgram_tx_buf = utx;
    tcfg.dgram_tx_buf_cap = sizeof(utx);
    tcfg.dgram_max_frame = 256U;
    tcfg.entries = entries;
    tcfg.entries_cap = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&tlnk, &tcfg));
    TEST_ASSERT_TRUE(tlnk.dgram_tx.cfg.io->get_tick_ms == NULL);
    TEST_ASSERT_EQUAL_INT32(1, tlnk.dgram_bridge_io.send_dgram(&tlnk, (const uint8_t *)"c", 1U));
}

void test_stream_deadband_scalar_types_and_next_wait(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    odx_link_t a, b;
    uint8_t utx_a[256], trx_a[2048], ttx_a[2048], utx_b[256], trx_b[2048], ttx_b[2048];
    odx_link_entry_t ent_a[16], ent_b[16];
    odx_link_rx_sample_t rxc_a[16], rxc_b[16];
    init_edge_link(&a, &bus, false, utx_a, sizeof(utx_a), trx_a, sizeof(trx_a), ttx_a, sizeof(ttx_a), ent_a, 16U, rxc_a,
                   16U, false, false);
    init_edge_link(&b, &bus, true, utx_b, sizeof(utx_b), trx_b, sizeof(trx_b), ttx_b, sizeof(ttx_b), ent_b, 16U, rxc_b,
                   16U, false, false);

    odx_link_set_dst_node_id(&a, 7U);
    TEST_ASSERT_EQUAL_UINT16(7U, odx_link_get_dst_node_id(&a));
    odx_link_select_peer(&a, 2U);
    TEST_ASSERT_EQUAL_UINT16(2U, odx_link_get_dst_node_id(&a));

    int32_t v_i32 = 10;
    uint32_t v_u32 = 20U;
    int64_t v_i64 = 30;
    uint64_t v_u64 = 40ULL;
    double v_f64 = 50.0;
    bool v_bool = false;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE,
                            odx_link_stream_bind_ex(&a, 10U, "bad_p", 10U, 20U, ODX_RW, ODX_VAL_I32, &v_i32));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex(&a, 10U, "i32", 20U, 10U, ODX_RW, ODX_VAL_I32, &v_i32));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex(&a, 11U, "u32", 20U, 10U, ODX_RW, ODX_VAL_U32, &v_u32));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex(&a, 12U, "i64", 20U, 10U, ODX_RW, ODX_VAL_I64, &v_i64));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex(&a, 13U, "u64", 20U, 10U, ODX_RW, ODX_VAL_U64, &v_u64));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex(&a, 14U, "f64", 20U, 10U, ODX_RW, ODX_VAL_F64, &v_f64));
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_link_stream_bind_ex(&a, 15U, "bl", 20U, 10U, ODX_RW | ODX_LINK_CRITICAL, ODX_VAL_BOOL, &v_bool));

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_set_deadband(&a, 10U, -1.0, 100U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, odx_link_stream_set_deadband(&a, 99U, 5.0, 100U));
    for (uint16_t id = 10U; id <= 15U; ++id) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_set_deadband(&a, id, 5.0, 500U));
    }
    pump_edge_links(&bus, &a, &b, 3);
    v_i32 = 12;
    v_u32 = 22U;
    v_i64 = 31;
    v_u64 = 41ULL;
    v_f64 = 51.0;
    v_bool = true;
    bus.now_ms += 25U;
    (void)odx_link_poll(&a, bus.now_ms);
    v_i32 = 30;
    v_u32 = 50U;
    v_i64 = 60;
    v_u64 = 70ULL;
    v_f64 = 80.0;
    v_bool = false;
    bus.now_ms += 25U;
    (void)odx_link_poll(&a, bus.now_ms);
    TEST_ASSERT_TRUE(odx_link_next_wait(&a, bus.now_ms) <= 500U);

    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_link_browse_async(&a, 0U, 200U, edge_browse_item_cb, edge_browse_done_cb, NULL));
    TEST_ASSERT_TRUE(odx_link_next_wait(&a, bus.now_ms) <= 200U);
    TEST_ASSERT_EQUAL_UINT32(ODX_WAIT_FOREVER, odx_link_next_wait(NULL, 0U));
}

void test_xfer_errors_timeouts_and_disconnect(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    odx_link_t a, b;
    uint8_t utx_a[256], trx_a[512], ttx_a[256], utx_b[256], trx_b[2048], ttx_b[2048];
    odx_link_entry_t ent_a[8], ent_b[8];
    odx_link_rx_sample_t rxc_a[4], rxc_b[4];
    init_edge_link(&a, &bus, false, utx_a, sizeof(utx_a), trx_a, sizeof(trx_a), ttx_a, sizeof(ttx_a), ent_a, 8U, rxc_a,
                   4U, false, true);
    init_edge_link(&b, &bus, true, utx_b, sizeof(utx_b), trx_b, sizeof(trx_b), ttx_b, sizeof(ttx_b), ent_b, 8U, rxc_b,
                   4U, false, false);

    uint32_t blob_hits = 0U;
    uint8_t rx_buf[128];
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_buf_bind(&b, 30U, "buf", rx_buf, sizeof(rx_buf), ODX_RW, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_bind_sink(&b, 31U, "sink", ODX_RW, edge_blob_chunk, edge_blob_commit,
                                                       edge_blob_abort, &blob_hits));

    uint8_t big_hint[16] = {1U, 2U, 3U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_send_buf(NULL, 30U, big_hint, 3U, ODX_QOS_BULK, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED,
                            odx_send_buf(&a, 30U, big_hint, ODX_MAX_BLOB_SIZE + 1U, ODX_QOS_BULK, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(
        ODX_ERR_MTU_EXCEEDED,
        odx_send_buf_reader(&a, 30U, ODX_MAX_BLOB_SIZE + 1U, edge_reader_short, NULL, ODX_QOS_BULK, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO,
                            odx_send_buf_reader(&a, 30U, 10U, edge_reader_err, NULL, ODX_QOS_BULK, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INCOMPLETE,
                            odx_send_buf_reader(&a, 30U, 10U, edge_reader_short, NULL, ODX_QOS_BULK, NULL, NULL));

    odx_cmd_result_t res_singles[5];
    for (int i = 0; i < 4; ++i) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK,
                                odx_send_buf(&a, 31U, big_hint, 3U, ODX_QOS_BULK, edge_cmd_cb, &res_singles[i]));
    }
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY,
                            odx_send_buf(&a, 31U, big_hint, 3U, ODX_QOS_BULK, edge_cmd_cb, &res_singles[4]));
    pump_edge_links(&bus, &a, &b, 6);
    TEST_ASSERT_TRUE(blob_hits >= 404U);

    odx_cmd_result_t r_to = {ODX_OK, ODX_NACK_NONE, 0U, 0U, false};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&a, 31U, big_hint, 3U, ODX_QOS_BULK, edge_cmd_cb, &r_to));
    bus.now_ms += 600U;
    (void)odx_link_poll(&a, bus.now_ms);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, r_to.status);

    odx_link_on_disconnect(NULL);
    TEST_ASSERT_EQUAL_UINT8(1U, odx_link_throttle_div(NULL));

    uint8_t long_buf[512];
    memset(long_buf, 0x33, sizeof(long_buf));
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_send_buf(&b, 30U, long_buf, sizeof(long_buf), ODX_QOS_BULK, edge_cmd_cb, &r_to));
    bus.now_ms += 10U;
    (void)odx_link_poll(&b, bus.now_ms);
    odx_link_on_disconnect(&b);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, r_to.status);

    /* Trigger long xfer timeout in odx_link_xfer_poll + reader short/error + xfer_rx errors */
    r_to.status = ODX_OK;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&a, 30U, long_buf, 300U, ODX_QOS_BULK, edge_cmd_cb, &r_to));
    bus.now_ms += 2000U;
    (void)odx_link_poll(&a, bus.now_ms);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, r_to.status);

    uint8_t rx_big[512];
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_buf_bind(&b, 34U, "big_b", rx_big, sizeof(rx_big), ODX_RW, NULL, NULL));

    r_to.status = ODX_OK;
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_send_buf_reader(&a, 34U, 300U, edge_reader_err, NULL, ODX_QOS_BULK, edge_cmd_cb, &r_to));
    pump_edge_links(&bus, &a, &b, 8);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, r_to.status);

    r_to.status = ODX_OK;
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_send_buf_reader(&a, 34U, 300U, edge_reader_short, NULL, ODX_QOS_BULK, edge_cmd_cb, &r_to));
    pump_edge_links(&bus, &a, &b, 8);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INCOMPLETE, r_to.status);

    /* Xfer RX rejection branches over live wire: unknown ID, RO buf, >rx_cap, param ID */
    uint8_t rx_ro[32];
    int32_t param_x = 1;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_buf_bind(&b, 32U, "ro_b", rx_ro, sizeof(rx_ro), ODX_RO, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i32(&b, 33U, "px", &param_x, ODX_RW));
    odx_cmd_result_t e1 = {0}, e2 = {0}, e3 = {0}, e4 = {0};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&a, 99U, big_hint, 3U, ODX_QOS_BULK, edge_cmd_cb, &e1));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&a, 32U, big_hint, 3U, ODX_QOS_BULK, edge_cmd_cb, &e2));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&a, 30U, long_buf, 200U, ODX_QOS_BULK, edge_cmd_cb, &e3));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&a, 33U, big_hint, 3U, ODX_QOS_BULK, edge_cmd_cb, &e4));
    pump_edge_links(&bus, &a, &b, 8);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, e1.status);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_READ_ONLY, e2.status);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TOO_LARGE, e3.status);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_SUPPORTED, e4.status);

    /* Remote stream_cfg handling: min-period violation, unknown stream, valid period update */
    int32_t sb_val = 7;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex_i32(&b, 40U, "st", &sb_val, 50U, 25U, ODX_RW));
    odx_cmd_result_t s1 = {0}, s2 = {0}, s3 = {0};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_set_period(&a, 40U, 10U, 200U, edge_cmd_cb, &s1));
    pump_edge_links(&bus, &a, &b, 4);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, s1.status);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_set_period(&a, 98U, 50U, 200U, edge_cmd_cb, &s2));
    pump_edge_links(&bus, &a, &b, 4);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, s2.status);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_set_period(&a, 40U, 30U, 200U, edge_cmd_cb, &s3));
    pump_edge_links(&bus, &a, &b, 4);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, s3.status);
}

void test_session_rx_wrap_and_hello_tight_caps(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, true);
    odx_link_t a, b;
    /* Tight TX=128, RX=256, CRC custom hook forces odx_session_rx_linearize + odx_buf_reverse on
     * wrap! */
    uint8_t utx_a[128], trx_a[256], ttx_a[128], utx_b[256], trx_b[2048], ttx_b[2048];
    odx_link_entry_t ent_a[4], ent_b[4];
    odx_link_rx_sample_t rxc_a[4], rxc_b[4];
    odx_link_cfg_t cfg;
    static const odx_link_callbacks_t cbs = {NULL, NULL, NULL, NULL, NULL, NULL, NULL};
    odx_link_cfg_init(&cfg, 1U, 0x101U);
    cfg.expected_node_id = 2U;
    cfg.pipe_io = &bus.pipe_io_a;
    cfg.pipe_io_ctx = &bus.ctx_a;
    cfg.pipe_rx_buf = trx_a;
    cfg.pipe_rx_buf_cap = sizeof(trx_a);
    cfg.pipe_tx_buf = ttx_a;
    cfg.pipe_tx_buf_cap = sizeof(ttx_a);
    cfg.dgram_tx_buf = utx_a;
    cfg.dgram_tx_buf_cap = sizeof(utx_a);
    cfg.pipe_max_frame = 128U;
    cfg.entries = ent_a;
    cfg.entries_cap = 4U;
    cfg.rx_cache = rxc_a;
    cfg.rx_cache_cap = 4U;
    cfg.callbacks = &cbs;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&a, &cfg));
    init_edge_link(&b, &bus, true, utx_b, sizeof(utx_b), trx_b, sizeof(trx_b), ttx_b, sizeof(ttx_b), ent_b, 4U, rxc_b,
                   4U, false, false);

    /* Advance trx_a rx_off via two 100 B frames + 20 B of 104 B frame so 256 B wraps with rx_count
     * > rx_off! */
    uint8_t pld[90];
    memset(pld, 0x42, sizeof(pld));
    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = ODX_PROTO_VERSION;
    h.msg_type = ODX_MSG_HEARTBEAT;
    h.node_id = 2U;
    h.boot_id = 0x22U;
    h.flags = odx_flags_with_crc_profile(ODX_FLAG_NONE, ODX_CRC32C);
    h.payload_len = 52U;
    uint8_t fs[128], fb[128], mix[256];
    uint16_t ls = 0U, lb = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_PIPE, 128U, &h, pld, fs, sizeof(fs), &ls, bus.pipe_io_a.crc));
    h.payload_len = 80U;
    h.seq_or_req_id = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_PIPE, 128U, &h, pld, fb, sizeof(fb), &lb, bus.pipe_io_a.crc));
    memcpy(mix, fs, ls);
    memcpy(mix + ls, fb, 20U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_pipe(&a, mix, (size_t)ls + 20U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_pipe(&a, fb + 20U, (size_t)(lb - 20U)));
    /* Repeat once more so rx_off starts at ~188 then wraps across 256! */
    h.seq_or_req_id = 3U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_PIPE, 128U, &h, pld, fb, sizeof(fb), &lb, bus.pipe_io_a.crc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_pipe(&a, fs, ls));
    memcpy(mix, fs, ls);
    memcpy(mix + ls, fb, 20U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_pipe(&a, mix, (size_t)ls + 20U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_pipe(&a, fb + 20U, (size_t)(lb - 20U)));

    /* Also exercise connect_async with tight caps */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&a, 200U, NULL, NULL));
    pump_edge_links(&bus, &a, &b, 8);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_units_all_codes_and_si_prefixes);
    RUN_TEST(test_legacy_transport_bridge_and_io_guards);
    RUN_TEST(test_stream_deadband_scalar_types_and_next_wait);
    RUN_TEST(test_xfer_errors_timeouts_and_disconnect);
    RUN_TEST(test_session_rx_wrap_and_hello_tight_caps);
    return UNITY_END();
}
