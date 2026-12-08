/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include <string.h>
#include "mock_io.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_xfer.h"
#include "ordatrix/ordatrix.h"

void setUp(void) {}

void tearDown(void) {}

static void sd_cmd_cb(void *ctx, const odx_cmd_result_t *r) { *(odx_cmd_result_t *)ctx = *r; }

static void sd_hello_cb(void *ctx, odx_status_t st, const odx_link_hello_info_t *info) {
    (void)info;
    *(odx_status_t *)ctx = st;
}

void test_dgram_and_session_api_guards(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    uint8_t txbuf[256], rxb[256];

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_tx_init(NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_rx_init(NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_tx_configure_mtu(NULL, 128U, ODX_CRC32C, false));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_flush(NULL));
    odx_dgram_tx_set_dst_node_id(NULL, 5U);
    odx_dgram_rx_set_local_node_id(NULL, 5U);

    odx_dgram_tx_t dtx;
    odx_dgram_tx_cfg_t tcfg;
    memset(&tcfg, 0, sizeof(tcfg));
    tcfg.io = &bus.dgram_io_a;
    tcfg.io_ctx = &bus.ctx_a;
    tcfg.tx_buf = txbuf;
    tcfg.tx_buf_cap = sizeof(txbuf);
    tcfg.node_id = 1U;
    tcfg.boot_id = 1U;
    tcfg.max_frame_size = 128U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_init(&dtx, &tcfg));
    odx_dgram_tx_set_dst_node_id(&dtx, 2U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_tx_configure_mtu(&dtx, 0U, (odx_crc_profile_t)99, false));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_tx_configure_mtu(&dtx, 10U, ODX_CRC32C, false));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_dgram_tx_configure_mtu(&dtx, 512U, ODX_CRC32C, false));
    const uint8_t rec[8] = {1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_push_record(&dtx, 10U, 0U, rec, sizeof(rec)));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_configure_mtu(&dtx, 192U, ODX_CRC16_K4, false));

    odx_dgram_rx_t drx;
    odx_dgram_rx_cfg_t rcfg;
    memset(&rcfg, 0, sizeof(rcfg));
    rcfg.io = &bus.dgram_io_b;
    rcfg.reasm_buf = rxb;
    rcfg.reasm_buf_cap = sizeof(rxb);
    rcfg.max_frame_size = 128U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_init(&drx, &rcfg));
    odx_dgram_rx_set_local_node_id(&drx, 2U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_rx_configure_mtu(NULL, 128U, ODX_CRC32C, false));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_rx_configure_mtu(&drx, 128U, (odx_crc_profile_t)99, false));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_rx_configure_mtu(&drx, 10U, ODX_CRC32C, false));

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_init(NULL, NULL));
    odx_session_t sess;
    uint8_t srx[256], stx[128];
    odx_app_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    odx_session_cfg_t scfg;
    memset(&scfg, 0, sizeof(scfg));
    scfg.io = &bus.pipe_io_a;
    scfg.io_ctx = &bus.ctx_a;
    scfg.callbacks = &cbs;
    scfg.rx_buf = srx;
    scfg.rx_buf_cap = sizeof(srx);
    scfg.tx_buf = stx;
    scfg.tx_buf_cap = sizeof(stx);
    scfg.node_id = 1U;
    scfg.boot_id = 1U;
    scfg.max_frame_size = 128U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&sess, &scfg));
    odx_session_set_dst_node_id(NULL, 0U);
    odx_session_set_dst_node_id(&sess, 3U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_exec(NULL, 1U, NULL, 0U, 100U, NULL, NULL, NULL));
    uint8_t huge[256] = {0};
    TEST_ASSERT_TRUE(odx_session_exec(&sess, 1U, huge, sizeof(huge), 100U, NULL, NULL, NULL) != ODX_OK);
}

void test_hello_caps_clamping_and_pipe_stall(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    odx_link_t a, b;
    /* dgram_tx=128, pipe_tx=128, pipe_rx=256 with max_frame=0 (512 default) exercises clamping! */
    uint8_t utx_a[128], trx_a[256], ttx_a[128], utx_b[512], trx_b[2048], ttx_b[2048];
    odx_link_entry_t ent_a[8], ent_b[8];
    odx_link_rx_sample_t rxc_a[4], rxc_b[4];
    static const odx_link_callbacks_t cbs = {NULL, NULL, NULL, NULL, NULL, NULL, NULL};

    odx_link_cfg_t ca;
    odx_link_cfg_init(&ca, 1U, 0x101U);
    ca.expected_node_id = 2U;
    ca.dgram_io = &bus.dgram_io_a;
    ca.dgram_io_ctx = &bus.ctx_a;
    ca.dgram_tx_buf = utx_a;
    ca.dgram_tx_buf_cap = sizeof(utx_a);
    ca.dgram_max_frame = 128U;
    ca.pipe_io = &bus.pipe_io_a;
    ca.pipe_io_ctx = &bus.ctx_a;
    ca.pipe_rx_buf = trx_a;
    ca.pipe_rx_buf_cap = sizeof(trx_a);
    ca.pipe_tx_buf = ttx_a;
    ca.pipe_tx_buf_cap = sizeof(ttx_a);
    ca.pipe_max_frame = 128U;
    ca.entries = ent_a;
    ca.entries_cap = 8U;
    ca.rx_cache = rxc_a;
    ca.rx_cache_cap = 4U;
    ca.callbacks = &cbs;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&a, &ca));

    odx_link_cfg_t cb;
    odx_link_cfg_init(&cb, 2U, 0x202U);
    cb.expected_node_id = 1U;
    cb.dgram_io = &bus.dgram_io_b;
    cb.dgram_io_ctx = &bus.ctx_b;
    cb.dgram_tx_buf = utx_b;
    cb.dgram_tx_buf_cap = sizeof(utx_b);
    cb.pipe_io = &bus.pipe_io_b;
    cb.pipe_io_ctx = &bus.ctx_b;
    cb.pipe_rx_buf = trx_b;
    cb.pipe_rx_buf_cap = sizeof(trx_b);
    cb.pipe_tx_buf = ttx_b;
    cb.pipe_tx_buf_cap = sizeof(ttx_b);
    cb.entries = ent_b;
    cb.entries_cap = 8U;
    cb.rx_cache = rxc_b;
    cb.rx_cache_cap = 4U;
    cb.callbacks = &cbs;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&b, &cb));

    odx_status_t hst = ODX_ERR_TIMEOUT;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_connect_async(NULL, 200U, sd_hello_cb, &hst));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&a, 200U, sd_hello_cb, &hst));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_link_connect_async(&a, 200U, sd_hello_cb, &hst));

    uint8_t d[ODX_MAX_FRAME_SIZE], p[1024];
    uint16_t dl = 0U;
    for (int i = 0; i < 8; ++i) {
        bus.now_ms += 10U;
        while (odx_mock_dgram_pop(&bus.dgram_a_to_b, d, &dl)) {
            (void)odx_link_feed_dgram(&b, d, dl, bus.now_ms);
        }
        while (odx_mock_dgram_pop(&bus.dgram_b_to_a, d, &dl)) {
            (void)odx_link_feed_dgram(&a, d, dl, bus.now_ms);
        }
        size_t pr = odx_mock_pipe_pop(&bus.pipe_a_to_b, p, sizeof(p));
        if (pr > 0U) { (void)odx_link_feed_pipe(&b, p, pr); }
        pr = odx_mock_pipe_pop(&bus.pipe_b_to_a, p, sizeof(p));
        if (pr > 0U) { (void)odx_link_feed_pipe(&a, p, pr); }
        (void)odx_link_poll(&a, bus.now_ms);
        (void)odx_link_poll(&b, bus.now_ms);
    }
    TEST_ASSERT_EQUAL_INT32(ODX_OK, hst);
    TEST_ASSERT_LESS_OR_EQUAL_UINT16(128U, a.negotiated_dgram_mtu);
    TEST_ASSERT_LESS_OR_EQUAL_UINT16(128U, a.negotiated_pipe_mtu);

    /* Pipe backpressure + TX_BUSY chunked xfer retry + congestion throttling */
    uint8_t rx_big[512];
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_buf_bind(&b, 30U, "big", rx_big, sizeof(rx_big), ODX_RW, NULL, NULL));
    uint8_t pay[300];
    memset(pay, 0x77, sizeof(pay));
    odx_cmd_result_t xres = {0};
    bus.pipe_a_to_b.max_send_chunk = 32U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&a, 30U, pay, sizeof(pay), ODX_QOS_BULK, sd_cmd_cb, &xres));
    for (int i = 0; i < 30; ++i) {
        bus.now_ms += 2U;
        size_t pr = odx_mock_pipe_pop(&bus.pipe_a_to_b, p, sizeof(p));
        if (pr > 0U) { (void)odx_link_feed_pipe(&b, p, pr); }
        pr = odx_mock_pipe_pop(&bus.pipe_b_to_a, p, sizeof(p));
        if (pr > 0U) { (void)odx_link_feed_pipe(&a, p, pr); }
        (void)odx_link_poll(&a, bus.now_ms);
        (void)odx_link_poll(&b, bus.now_ms);
        (void)odx_link_next_wait(&a, bus.now_ms);
    }
    TEST_ASSERT_EQUAL_INT32(ODX_OK, xres.status);
}

static void sd_br_item(void *c, const odx_link_remote_item_t *it) {
    (void)c;
    (void)it;
}
static void sd_br_done(void *c, odx_status_t st, uint16_t tot, uint16_t nxt) {
    (void)c;
    (void)st;
    (void)tot;
    (void)nxt;
}

static void sd_feed_browse_one(odx_link_t *lnk, const uint8_t *item_cbor, size_t item_len) {
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(lnk, 0U, 0U, sd_br_item, sd_br_done, NULL));
    uint8_t resp[96];
    odx_cbor_enc_t e;
    odx_cbor_enc_init(&e, resp, sizeof(resp));
    (void)odx_cbor_enc_map(&e, 3U);
    (void)odx_cbor_enc_cstr(&e, "total");
    (void)odx_cbor_enc_uint(&e, 1U);
    (void)odx_cbor_enc_cstr(&e, "next");
    (void)odx_cbor_enc_uint(&e, 1U);
    (void)odx_cbor_enc_cstr(&e, "items");
    (void)odx_cbor_enc_array(&e, 1U);
    size_t hlen = odx_cbor_enc_size(&e);
    memcpy(resp + hlen, item_cbor, item_len);
    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = ODX_PROTO_VERSION;
    h.msg_type = ODX_MSG_SCHEMA_RESP;
    h.flags = ODX_FLAG_IS_RESPONSE;
    h.seq_or_req_id = lnk->pending_schema_req_id;
    h.schema_or_cmd = ODX_LINK_SYS_BROWSE_MASK;
    lnk->pipe_cbs.on_schema_resp(lnk, &h, resp, (uint16_t)(hlen + item_len));
    lnk->session.pending_req.active = false;
}

static uint32_t sd_fail_dgram_flag = 0U;
static int32_t sd_custom_dgram(void *c, const uint8_t *f, uint16_t l) {
    (void)f;
    if (sd_fail_dgram_flag != 0U) { return (int32_t)ODX_ERR_IO; }
    (void)c;
    return (int32_t)l;
}
static uint32_t sd_custom_tick(void *c) {
    (void)c;
    return 123U;
}

void test_transport_poll_hello_browse_limits_and_xfer_slots(void) {
    static odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    static uint8_t dtx[256], prx[512], ptx[512];
    static odx_link_entry_t ent[4];

    /* Legacy dgram-only link clock & is_ready bridge + reliable stream skipped + dgram loss !has_pipe */
    odx_dgram_io_t dio = {sd_custom_dgram, sd_custom_tick, NULL};
    odx_link_cfg_t cfg;
    odx_link_cfg_init(&cfg, 1U, 1U);
    cfg.dgram_io = &dio;
    cfg.dgram_tx_buf = dtx;
    cfg.dgram_tx_buf_cap = sizeof(dtx);
    cfg.dgram_max_frame = 128U;
    cfg.entries = ent;
    cfg.entries_cap = 4U;
    static odx_link_t lnk;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    TEST_ASSERT_TRUE(lnk.transport_bridge.is_ready(&lnk));
    TEST_ASSERT_EQUAL_UINT32(123U, lnk.transport_bridge.get_tick_ms(&lnk));
    TEST_ASSERT_FALSE(lnk.transport_bridge.is_ready(NULL));
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_IO, lnk.transport_bridge.send_fast(NULL, dtx, 4U));
    uint32_t sv = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex_u32(&lnk, 10U, "rel", &sv, 10U, 10U, ODX_LINK_RELIABLE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_u32(&lnk, 11U, "be", &sv, 10U));
    lnk.dgram_rx.stats.packets_lost = 4U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 10U));
    /* Induce dgram congestion -> throttle_div > 1 -> recover after 8 healthy non-critical TX ticks */
    sd_fail_dgram_flag = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_link_poll(&lnk, 20U));
    sd_fail_dgram_flag = 0U;
    uint32_t t = 50U;
    for (int i = 0; i < 10; ++i) {
        sv++;
        t += 100U;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, t));
    }

    /* Full dual link: reliable stream EVENT_PUSH skip-while-pending + HELLO cmd errors + browse coerce limits */
    odx_link_cfg_init(&cfg, 1U, 2U);
    cfg.dgram_io = &bus.dgram_io_a;
    cfg.dgram_io_ctx = &bus.ctx_a;
    cfg.pipe_io = &bus.pipe_io_a;
    cfg.pipe_io_ctx = &bus.ctx_a;
    cfg.dgram_tx_buf = dtx;
    cfg.dgram_tx_buf_cap = sizeof(dtx);
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.pipe_max_frame = 256U;
    cfg.dgram_max_frame = 128U;
    cfg.entries = ent;
    cfg.entries_cap = 4U;
    cfg.transport_caps = ODX_TRANSPORT_CAP_NONE;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_IO, lnk.transport_bridge.send_reliable(NULL, dtx, 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex_u32(&lnk, 10U, "rel", &sv, 10U, 10U, ODX_LINK_RELIABLE));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 10U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 25U)); /* skips while event_pending */
    lnk.dgram_rx.stats.packets_lost = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 30U));
    lnk.dgram_rx.stats.packets_lost = 5U;
    lnk.circuit_tripped = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 35U));
    lnk.circuit_tripped = false;

    /* HELLO command error paths (unknown key, dup ep/crc, crc > K6, missing ep, trailing) */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, lnk.pipe_cbs.on_cmd_exec(&lnk, ODX_LINK_SYS_HELLO, NULL, 0U));
    uint8_t hb[32];
    odx_cbor_enc_t he;
    odx_cbor_enc_init(&he, hb, sizeof(hb));
    (void)odx_cbor_enc_map(&he, 2U);
    (void)odx_cbor_enc_cstr(&he, "x");
    (void)odx_cbor_enc_uint(&he, 1U);
    (void)odx_cbor_enc_cstr(&he, "crc");
    (void)odx_cbor_enc_uint(&he, 99U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED,
                            lnk.pipe_cbs.on_cmd_exec(&lnk, ODX_LINK_SYS_HELLO, hb, (uint16_t)odx_cbor_enc_size(&he)));
    odx_cbor_enc_init(&he, hb, sizeof(hb));
    (void)odx_cbor_enc_map(&he, 1U);
    (void)odx_cbor_enc_cstr(&he, "crc");
    (void)odx_cbor_enc_uint(&he, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_MISSING,
                            lnk.pipe_cbs.on_cmd_exec(&lnk, ODX_LINK_SYS_HELLO, hb, (uint16_t)odx_cbor_enc_size(&he)));
    odx_cbor_enc_init(&he, hb, sizeof(hb));
    (void)odx_cbor_enc_map(&he, 2U);
    (void)odx_cbor_enc_cstr(&he, "dgram_ep");
    (void)odx_cbor_enc_uint(&he, 1U);
    (void)odx_cbor_enc_cstr(&he, "dgram_ep");
    (void)odx_cbor_enc_uint(&he, 2U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_SYNTAX,
                            lnk.pipe_cbs.on_cmd_exec(&lnk, ODX_LINK_SYS_HELLO, hb, (uint16_t)odx_cbor_enc_size(&he)));

    /* Small MTU connect_async budget fallback (with and without local_dgram_ep) */
    cfg.pipe_max_frame = 64U;
    cfg.local_dgram_ep = 55U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&lnk, 10U, sd_hello_cb, NULL));
    lnk.pending_schema_kind = 0U;
    lnk.session.pending_req.active = false;
    /* Restore bigger MTU for browse limit coercion error sweep + xfer single slots full */
    cfg.pipe_max_frame = 256U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    static const struct {
        uint8_t vtype;
        int mode;
    } bcases[] = {
        {ODX_VAL_F32, 0}, {ODX_VAL_F32, 1}, {ODX_VAL_F32, 2}, {ODX_VAL_F32, 3},  {ODX_VAL_F64, 4},
        {ODX_VAL_U32, 5}, {ODX_VAL_U32, 6}, {ODX_VAL_I32, 7}, {ODX_VAL_NONE, 8},
    };
    for (size_t k = 0U; k < sizeof(bcases) / sizeof(bcases[0]); ++k) {
        uint8_t ic[48];
        odx_cbor_enc_t ie;
        odx_cbor_enc_init(&ie, ic, sizeof(ic));
        (void)odx_cbor_enc_map(&ie, 3U);
        (void)odx_cbor_enc_cstr(&ie, "id");
        (void)odx_cbor_enc_uint(&ie, 10U);
        (void)odx_cbor_enc_cstr(&ie, "type");
        (void)odx_cbor_enc_uint(&ie, bcases[k].vtype);
        (void)odx_cbor_enc_cstr(&ie, "min");
        if (bcases[k].mode == 0) {
            (void)odx_cbor_enc_int(&ie, -10);
        } else if (bcases[k].mode == 1) {
            (void)odx_cbor_enc_uint(&ie, 10U);
        } else if (bcases[k].mode == 2) {
            (void)odx_cbor_enc_cstr(&ie, "bad");
        } else if (bcases[k].mode == 3) {
            (void)odx_cbor_enc_f64(&ie, -1e100);
        } else if (bcases[k].mode == 4) {
            uint8_t inf64[9] = {0xFBU, 0x7FU, 0xF0U, 0U, 0U, 0U, 0U, 0U, 0U};
            memcpy(ic + odx_cbor_enc_size(&ie), inf64, sizeof(inf64));
            sd_feed_browse_one(&lnk, ic, odx_cbor_enc_size(&ie) + sizeof(inf64));
            continue;
        } else if (bcases[k].mode == 5) {
            (void)odx_cbor_enc_int(&ie, -1);
        } else if (bcases[k].mode == 6) {
            (void)odx_cbor_enc_uint(&ie, 0x100000000ULL);
        } else if (bcases[k].mode == 7) {
            (void)odx_cbor_enc_int(&ie, -0x100000000LL);
        } else {
            (void)odx_cbor_enc_uint(&ie, 1U);
        }
        sd_feed_browse_one(&lnk, ic, odx_cbor_enc_size(&ie));
    }

    /* Single xfer pending_singles full -> ODX_ERR_TX_BUSY + long xfer active -> ODX_ERR_BUSY */
    uint8_t sdata[8] = {1};
    odx_cmd_result_t res;
    for (size_t i = 0U; i < ODX_LINK_MAX_PENDING_SINGLE; ++i) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&lnk, 30U, sdata, 8U, 0U, sd_cmd_cb, &res));
    }
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_send_buf(&lnk, 30U, sdata, 8U, 0U, sd_cmd_cb, &res));
    uint8_t bigd[300] = {2};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&lnk, 30U, bigd, sizeof(bigd), 0U, sd_cmd_cb, &res));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUSY, odx_send_buf(&lnk, 30U, bigd, sizeof(bigd), 0U, sd_cmd_cb, &res));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_dgram_and_session_api_guards);
    RUN_TEST(test_hello_caps_clamping_and_pipe_stall);
    RUN_TEST(test_transport_poll_hello_browse_limits_and_xfer_slots);
    return UNITY_END();
}
