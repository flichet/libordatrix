/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include "mock_io.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/ordatrix.h"

#include <string.h>

void setUp(void) {}
void tearDown(void) {}

typedef struct {
    uint32_t tel_hits;
    uint32_t reboots;
    uint16_t last_reboot_node;
    uint32_t blob_start_hits;
    uint32_t blob_abort_hits;
    uint16_t last_abort_type;
    odx_status_t last_abort_reason;
    uint32_t log_hits;
    odx_log_level_t last_log_level;
    uint32_t last_log_tick;
    char last_log_text[ODX_LINK_LOG_MAX_TEXT + 4U];
    uint32_t stream_hits;
    float last_stream_f32;
} latch_obs_t;

static void cb_tel(void *ctx, const odx_hdr_t *hdr, const uint8_t *rec, uint16_t rec_sz) {
    (void)hdr;
    (void)rec;
    (void)rec_sz;
    ((latch_obs_t *)ctx)->tel_hits++;
}

static void cb_reboot(void *ctx, uint16_t node_id, uint32_t old_id, uint32_t new_id) {
    (void)old_id;
    (void)new_id;
    latch_obs_t *o = (latch_obs_t *)ctx;
    o->reboots++;
    o->last_reboot_node = node_id;
}

static odx_status_t cb_blob_start(void *ctx, uint16_t blob_type, uint32_t total_size, uint32_t expected_crc) {
    (void)blob_type;
    (void)total_size;
    (void)expected_crc;
    ((latch_obs_t *)ctx)->blob_start_hits++;
    return ODX_OK;
}

static void cb_blob_abort(void *ctx, uint16_t blob_type, odx_status_t reason) {
    latch_obs_t *o = (latch_obs_t *)ctx;
    o->blob_abort_hits++;
    o->last_abort_type = blob_type;
    o->last_abort_reason = reason;
}

static void cb_link_log(void *ctx, odx_log_level_t lvl, uint32_t tick_ms, const char *text) {
    latch_obs_t *o = (latch_obs_t *)ctx;
    o->log_hits++;
    o->last_log_level = lvl;
    o->last_log_tick = tick_ms;
    if (text != NULL) {
        size_t n = strlen(text);
        if (n >= sizeof(o->last_log_text)) { n = sizeof(o->last_log_text) - 1U; }
        memcpy(o->last_log_text, text, n);
        o->last_log_text[n] = '\0';
    }
}

static void cb_link_stream(void *ctx, uint16_t id, uint32_t tick_ms, const odx_link_val_t *val) {
    (void)id;
    (void)tick_ms;
    latch_obs_t *o = (latch_obs_t *)ctx;
    o->stream_hits++;
    if ((val != NULL) && (val->type == (uint8_t)ODX_VAL_F32)) { o->last_stream_f32 = val->v.f32; }
}

static void encode_blob_start(uint16_t node_id, uint32_t boot_id, uint32_t req_id, uint16_t blob_type,
                              uint32_t total_size, uint32_t crc, uint8_t *out, uint16_t cap, uint16_t *out_len) {
    uint8_t pl[ODX_BLOB_START_HDR_SIZE];
    odx_le_write_u32(&pl[0], total_size);
    odx_le_write_u32(&pl[4], crc);
    odx_hdr_t hdr = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION,   ODX_MSG_BLOB_START, node_id, ODX_FLAG_NONE, boot_id, req_id, 100U,
        blob_type,       (uint16_t)sizeof(pl)};
    TEST_ASSERT_TRUE(odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &hdr, pl, out, cap, out_len, NULL) == ODX_OK);
}

static void encode_blob_abort_wire(uint16_t node_id, uint32_t boot_id, uint32_t req_id, uint16_t blob_type,
                                   int32_t raw_reason, uint8_t *out, uint16_t cap, uint16_t *out_len) {
    uint8_t pl[ODX_BLOB_ABORT_HDR_SIZE];
    odx_le_write_i32(&pl[0], raw_reason);
    odx_hdr_t hdr = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION,   ODX_MSG_BLOB_ABORT, node_id, ODX_FLAG_NONE, boot_id, req_id, 110U,
        blob_type,       (uint16_t)sizeof(pl)};
    TEST_ASSERT_TRUE(odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &hdr, pl, out, cap, out_len, NULL) == ODX_OK);
}

static void init_test_session(odx_session_t *sess, odx_mock_bus_t *bus, const odx_app_callbacks_t *cbs, void *app_ctx,
                              uint8_t *rx_buf, size_t rx_cap, uint8_t *tx_buf, size_t tx_cap,
                              uint16_t expected_node_id) {
    odx_session_cfg_t scfg;
    memset(&scfg, 0, sizeof(scfg));
    scfg.io = &bus->pipe_io_b;
    scfg.io_ctx = &bus->ctx_b;
    scfg.callbacks = cbs;
    scfg.app_ctx = app_ctx;
    scfg.rx_buf = rx_buf;
    scfg.rx_buf_cap = rx_cap;
    scfg.tx_buf = tx_buf;
    scfg.tx_buf_cap = tx_cap;
    scfg.node_id = 2U;
    scfg.boot_id = 0x2222U;
    scfg.expected_node_id = expected_node_id;
    TEST_ASSERT_TRUE(odx_session_init(sess, &scfg) == ODX_OK);
}

static void emit_dgram(odx_mock_bus_t *bus, uint16_t node_id, uint32_t boot_id, uint32_t tick_ms, uint8_t *out,
                       uint16_t *out_len) {
    uint8_t tx_buf_d[ODX_DEFAULT_FRAME_SIZE];
    odx_dgram_tx_t tx;
    odx_dgram_tx_cfg_t tcfg;
    memset(&tcfg, 0, sizeof(tcfg));
    tcfg.io = &bus->dgram_io_a;
    tcfg.io_ctx = &bus->ctx_a;
    tcfg.tx_buf = tx_buf_d;
    tcfg.tx_buf_cap = (uint16_t)sizeof(tx_buf_d);
    tcfg.node_id = node_id;
    tcfg.boot_id = boot_id;
    uint32_t val = 77U;
    TEST_ASSERT_TRUE(odx_dgram_tx_init(&tx, &tcfg) == ODX_OK);
    TEST_ASSERT_TRUE(odx_dgram_push_raw(&tx, 100U, tick_ms, (const uint8_t *)&val, (uint16_t)sizeof(val)) == ODX_OK);
    TEST_ASSERT_TRUE(odx_dgram_flush(&tx) == ODX_OK);
    TEST_ASSERT_TRUE(odx_mock_dgram_pop(&bus->dgram_a_to_b, out, out_len));
}

static void feed_hb(odx_session_t *sess, uint16_t node_id, uint32_t boot_id, uint32_t seq) {
    uint8_t hb[ODX_ENVELOPE_OVERHEAD];
    uint16_t hlen = 0U;
    odx_hdr_t hh = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_HEARTBEAT, node_id, ODX_FLAG_NONE, boot_id, seq, 10U, 0U, 0U};
    TEST_ASSERT_TRUE(odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &hh, NULL, hb, (uint16_t)sizeof(hb), &hlen, NULL) ==
                     ODX_OK);
    TEST_ASSERT_TRUE(odx_session_feed(sess, hb, hlen) == ODX_OK);
}

static void test_blob_abort_type_and_reason(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    latch_obs_t obs;
    memset(&obs, 0, sizeof(obs));
    odx_app_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_blob_start = cb_blob_start;
    cbs.on_blob_abort = cb_blob_abort;
    uint8_t rx_buf[ODX_SESSION_MIN_RX_BUF];
    uint8_t tx_buf[ODX_SESSION_MIN_TX_BUF];
    odx_session_t sess;
    init_test_session(&sess, &bus, &cbs, &obs, rx_buf, sizeof(rx_buf), tx_buf, sizeof(tx_buf), 1U);
    uint8_t frame[128];
    uint16_t flen = 0U;
    encode_blob_start(1U, 0x1111U, 1U, 0x0010U, 64U, 0x12345678U, frame, (uint16_t)sizeof(frame), &flen);
    TEST_ASSERT_TRUE(odx_session_feed(&sess, frame, flen) == ODX_OK);
    TEST_ASSERT_TRUE(sess.blob_rx.active);
    TEST_ASSERT_TRUE(sess.blob_rx.blob_type == 0x0010U);
    TEST_ASSERT_TRUE(obs.blob_start_hits == 1U);
    uint8_t dump[256];
    while (odx_mock_pipe_pop(&bus.pipe_b_to_a, dump, sizeof(dump)) > 0U) {}
    /* Mismatched blob_type on BLOB_ABORT must be rejected with NACK */
    encode_blob_abort_wire(1U, 0x1111U, 2U, 0x0020U, (int32_t)ODX_ERR_IO, frame, (uint16_t)sizeof(frame), &flen);
    TEST_ASSERT_TRUE(odx_session_feed(&sess, frame, flen) == ODX_OK);
    TEST_ASSERT_TRUE(sess.blob_rx.active);
    TEST_ASSERT_TRUE(obs.blob_abort_hits == 0U);
    size_t nack_len = odx_mock_pipe_pop(&bus.pipe_b_to_a, dump, sizeof(dump));
    TEST_ASSERT_TRUE(nack_len == (ODX_ENVELOPE_OVERHEAD + ODX_NACK_PAYLOAD_SIZE));
    odx_hdr_t nhdr;
    const uint8_t *npl = NULL;
    TEST_ASSERT_TRUE(odx_frame_validate(ODX_CHANNEL_PIPE, 0U, dump, (uint16_t)nack_len, &nhdr, &npl, NULL) == ODX_OK);
    TEST_ASSERT_TRUE(nhdr.msg_type == ODX_MSG_NACK);
    /* Sanitize wire abort reason values */
    static const struct {
        int32_t wire;
        odx_status_t expected;
    } k_cases[4] = {
        {0, ODX_ERR_REJECTED}, {42, ODX_ERR_REJECTED}, {-999, ODX_ERR_REJECTED}, {(int32_t)ODX_ERR_IO, ODX_ERR_IO}};
    for (size_t i = 0U; i < 4U; ++i) {
        encode_blob_start(1U, 0x1111U, (uint32_t)(10U + i * 2U), 0x0010U, 32U, 0xABCDEF01U, frame,
                          (uint16_t)sizeof(frame), &flen);
        TEST_ASSERT_TRUE(odx_session_feed(&sess, frame, flen) == ODX_OK);
        obs.blob_abort_hits = 0U;
        encode_blob_abort_wire(1U, 0x1111U, (uint32_t)(11U + i * 2U), 0x0010U, k_cases[i].wire, frame,
                               (uint16_t)sizeof(frame), &flen);
        TEST_ASSERT_TRUE(odx_session_feed(&sess, frame, flen) == ODX_OK);
        TEST_ASSERT_TRUE(!sess.blob_rx.active);
        TEST_ASSERT_TRUE(obs.blob_abort_hits == 1U);
        TEST_ASSERT_TRUE(obs.last_abort_type == 0x0010U);
        TEST_ASSERT_TRUE(obs.last_abort_reason == k_cases[i].expected);
        while (odx_mock_pipe_pop(&bus.pipe_b_to_a, dump, sizeof(dump)) > 0U) {}
    }
    /* Empty-payload BLOB_ABORT wire frame falls back to ODX_ERR_REJECTED */
    obs.blob_abort_hits = 0U;
    encode_blob_start(1U, 0x1111U, 30U, 0x0010U, 16U, 0x12340000U, frame, (uint16_t)sizeof(frame), &flen);
    TEST_ASSERT_TRUE(odx_session_feed(&sess, frame, flen) == ODX_OK);
    odx_hdr_t ah = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_BLOB_ABORT, 1U, ODX_FLAG_NONE, 0x1111U, 31U, 120U, 0x0010U, 0U};
    TEST_ASSERT_TRUE(odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &ah, NULL, frame, (uint16_t)sizeof(frame), &flen, NULL) ==
                     ODX_OK);
    TEST_ASSERT_TRUE(odx_session_feed(&sess, frame, flen) == ODX_OK);
    TEST_ASSERT_TRUE(!sess.blob_rx.active);
    TEST_ASSERT_TRUE(obs.blob_abort_hits == 1U);
    TEST_ASSERT_TRUE(obs.last_abort_reason == ODX_ERR_REJECTED);
    /* Valid outbound abort API */
    uint32_t req_id = 0U;
    TEST_ASSERT_TRUE(odx_session_send_blob_abort(&sess, 0x0010U, ODX_OK, &req_id) == ODX_OK);
    TEST_ASSERT_TRUE(req_id != 0U);
}

static void test_node_id_any_latch(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    latch_obs_t obs;
    memset(&obs, 0, sizeof(obs));
    odx_app_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_telemetry = cb_tel;
    cbs.on_peer_reboot = cb_reboot;
    uint8_t reasm[ODX_DEFAULT_MAX_PAYLOAD];
    odx_dgram_rx_cfg_t rcfg;
    memset(&rcfg, 0, sizeof(rcfg));
    rcfg.callbacks = &cbs;
    rcfg.app_ctx = &obs;
    rcfg.expected_node_id = ODX_NODE_ID_ANY;
    rcfg.reasm_buf = reasm;
    rcfg.reasm_buf_cap = (uint16_t)sizeof(reasm);
    odx_dgram_rx_t drx;
    TEST_ASSERT_TRUE(odx_dgram_rx_init(&drx, &rcfg) == ODX_OK);
    uint8_t dgram[ODX_DEFAULT_FRAME_SIZE];
    uint16_t dlen = 0U;
    /* Bad CRC frame from node 9 must NOT latch peer */
    emit_dgram(&bus, 9U, 0x9999U, 10U, dgram, &dlen);
    dgram[dlen - 1U] ^= 0xFFU;
    TEST_ASSERT_TRUE(odx_dgram_feed(&drx, dgram, dlen, 10U) == ODX_ERR_BAD_CRC);
    TEST_ASSERT_TRUE(!drx.has_peer);
    /* First valid frame from node 5 latches peer_node_id = 5 */
    emit_dgram(&bus, 5U, 0x1111U, 20U, dgram, &dlen);
    TEST_ASSERT_TRUE(odx_dgram_feed(&drx, dgram, dlen, 20U) == ODX_OK);
    TEST_ASSERT_TRUE(drx.has_peer && (drx.peer_node_id == 5U) && (obs.reboots == 0U));
    /* Rogue frame from node 6 must fail ODX_ERR_BAD_NODE_ID with 0 false reboots */
    emit_dgram(&bus, 6U, 0x2222U, 30U, dgram, &dlen);
    TEST_ASSERT_TRUE(odx_dgram_feed(&drx, dgram, dlen, 30U) == ODX_ERR_BAD_NODE_ID);
    TEST_ASSERT_TRUE((drx.stats.frames_bad_node == 1U) && (obs.reboots == 0U));
    /* Genuine reboot of latched node 5 */
    emit_dgram(&bus, 5U, 0x3333U, 40U, dgram, &dlen);
    TEST_ASSERT_TRUE(odx_dgram_feed(&drx, dgram, dlen, 40U) == ODX_OK);
    TEST_ASSERT_TRUE((obs.reboots == 1U) && (drx.stats.peer_reboots == 1U));
    /* Session-level latching with expected_node_id = ODX_NODE_ID_ANY */
    uint8_t srx_buf[ODX_SESSION_MIN_RX_BUF];
    uint8_t stx_buf[ODX_SESSION_MIN_TX_BUF];
    odx_session_t sess;
    init_test_session(&sess, &bus, &cbs, &obs, srx_buf, sizeof(srx_buf), stx_buf, sizeof(stx_buf), ODX_NODE_ID_ANY);
    obs.reboots = 0U;
    feed_hb(&sess, 10U, 0xAAAAU, 1U);
    TEST_ASSERT_TRUE(sess.has_peer && (sess.peer_node_id == 10U));
    feed_hb(&sess, 11U, 0xBBBBU, 2U);
    TEST_ASSERT_TRUE((sess.stats.frames_bad_node == 1U) && (obs.reboots == 0U));
    feed_hb(&sess, 10U, 0xCCCCU, 3U);
    TEST_ASSERT_TRUE((sess.stats.peer_reboots == 1U) && (obs.reboots == 1U));
}

static void pump_links(odx_mock_bus_t *bus, odx_link_t *a, odx_link_t *b, int steps) {
    uint8_t ubuf[ODX_DEFAULT_FRAME_SIZE];
    uint8_t tbuf[ODX_DEFAULT_FRAME_SIZE];
    for (int i = 0; i < steps; ++i) {
        uint16_t ulen = 0U;
        while (odx_mock_dgram_pop(&bus->dgram_a_to_b, ubuf, &ulen)) {
            (void)odx_link_feed_dgram(b, ubuf, ulen, bus->now_ms);
        }
        while (odx_mock_dgram_pop(&bus->dgram_b_to_a, ubuf, &ulen)) {
            (void)odx_link_feed_dgram(a, ubuf, ulen, bus->now_ms);
        }
        size_t tn = 0U;
        while ((tn = odx_mock_pipe_pop(&bus->pipe_a_to_b, tbuf, sizeof(tbuf))) > 0U) {
            (void)odx_link_feed_bytes(b, tbuf, tn);
        }
        while ((tn = odx_mock_pipe_pop(&bus->pipe_b_to_a, tbuf, sizeof(tbuf))) > 0U) {
            (void)odx_link_feed_bytes(a, tbuf, tn);
        }
        (void)odx_link_poll(a, bus->now_ms);
        (void)odx_link_poll(b, bus->now_ms);
        bus->now_ms += 1U;
    }
}

static void test_link_log_rx_bind_and_latch_reset(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    latch_obs_t obs;
    latch_obs_t node_obs;
    memset(&obs, 0, sizeof(obs));
    memset(&node_obs, 0, sizeof(node_obs));
    static uint8_t n_utx[ODX_DEFAULT_FRAME_SIZE], h_utx[ODX_DEFAULT_FRAME_SIZE];
    static uint8_t n_trx[4096], n_ttx[4096], h_trx[4096], h_ttx[4096];
    static odx_link_entry_t n_ent[8], h_ent[8];
    static odx_link_rx_sample_t h_rx[4];

    odx_link_callbacks_t hcbs;
    memset(&hcbs, 0, sizeof(hcbs));
    hcbs.on_log = cb_link_log;
    hcbs.on_stream = cb_link_stream;
    hcbs.on_peer_reboot = cb_reboot;

    odx_pipe_io_t pio_no_clock = bus.pipe_io_a;
    pio_no_clock.get_tick_ms = NULL;
    odx_dgram_io_t dio_no_clock = bus.dgram_io_a;
    dio_no_clock.get_tick_ms = NULL;

    odx_link_cfg_t nc;
    odx_link_cfg_init(&nc, 1U, 0x1111U);
    nc.dgram_io = &dio_no_clock;
    nc.dgram_io_ctx = &bus.ctx_a;
    nc.pipe_io = &pio_no_clock;
    nc.pipe_io_ctx = &bus.ctx_a;
    nc.callbacks = &hcbs;
    nc.app_ctx = &node_obs;
    nc.dgram_tx_buf = n_utx;
    nc.dgram_tx_buf_cap = (uint16_t)sizeof(n_utx);
    nc.pipe_rx_buf = n_trx;
    nc.pipe_rx_buf_cap = sizeof(n_trx);
    nc.pipe_tx_buf = n_ttx;
    nc.pipe_tx_buf_cap = sizeof(n_ttx);
    nc.entries = n_ent;
    nc.entries_cap = 8U;

    odx_link_cfg_t hc;
    odx_link_cfg_init(&hc, 2U, 0x2222U);
    hc.dgram_io = &bus.dgram_io_b;
    hc.dgram_io_ctx = &bus.ctx_b;
    hc.pipe_io = &bus.pipe_io_b;
    hc.pipe_io_ctx = &bus.ctx_b;
    hc.dgram_tx_buf = h_utx;
    hc.dgram_tx_buf_cap = (uint16_t)sizeof(h_utx);
    hc.pipe_rx_buf = h_trx;
    hc.pipe_rx_buf_cap = sizeof(h_trx);
    hc.pipe_tx_buf = h_ttx;
    hc.pipe_tx_buf_cap = sizeof(h_ttx);
    hc.entries = h_ent;
    hc.entries_cap = 8U;
    hc.rx_cache = h_rx;
    hc.rx_cache_cap = 4U;
    hc.expected_node_id = ODX_NODE_ID_ANY;
    hc.callbacks = &hcbs;
    hc.app_ctx = &obs;

    odx_link_t node, host;
    TEST_ASSERT_TRUE(odx_link_init(&node, &nc) == ODX_OK);
    TEST_ASSERT_TRUE(odx_link_init(&host, &hc) == ODX_OK);

    /* Unbound internal-storage TX/RX streams & params + duplicate guards */
    float tx_f = 12.25f;
    TEST_ASSERT_TRUE(odx_link_stream_bind_f32(&node, 30U, "sig", &tx_f, 0U) == ODX_OK);
    TEST_ASSERT_TRUE(odx_link_stream_bind_f32(&node, 31U, "stor_tx", NULL, 0U) == ODX_OK);
    TEST_ASSERT_TRUE(odx_link_stream_bind_f32(&node, 31U, "stor_tx_dup", NULL, 0U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT_TRUE(odx_link_param_bind_f32(&host, 32U, "stor_p", NULL, 1.0f, 5.0f, ODX_ACCESS_RW) == ODX_OK);
    TEST_ASSERT_TRUE(odx_link_param_reg_f32(&host, 32U, "stor_p_dup", NULL, ODX_ACCESS_RO) == ODX_ERR_INVALID_ARG);
    const odx_link_entry_t *pe = odx_link_find_entry(&host, 32U, ODX_LINK_KIND_PARAM);
    TEST_ASSERT_TRUE((pe != NULL) && (pe->bound_ptr == NULL) && (pe->storage.v.f32 == 1.0f));
    TEST_ASSERT_TRUE(odx_link_stream_bind_rx_f32(&host, 30U, "sig", NULL) == ODX_OK);
    TEST_ASSERT_TRUE(odx_link_stream_bind_rx_f32(&host, 30U, "sig2", NULL) == ODX_ERR_INVALID_ARG);

    /* odx_link_log_n uses poll clock when io->get_tick_ms == NULL */
    bus.now_ms = 5500U;
    pump_links(&bus, &node, &host, 2);
    uint32_t expected_tick = bus.now_ms - 1U;

    const char non_nul[4] = {'a', 'b', 'c', 'd'};
    const char with_nul[3] = {'x', '\0', 'z'};
    char too_long[ODX_LINK_LOG_MAX_TEXT + 1U];
    memset(too_long, 'A', sizeof(too_long));

    TEST_ASSERT_TRUE(odx_link_log_n(NULL, ODX_LOG_INFO, "x", 1U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT_TRUE(odx_link_log_n(&node, ODX_LOG_INFO, NULL, 2U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT_TRUE(odx_link_log_at_n(&node, ODX_LOG_INFO, bus.now_ms, NULL, 1U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT_TRUE(odx_link_log(&node, ODX_LOG_INFO, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT_TRUE(odx_link_log_at(&node, ODX_LOG_INFO, bus.now_ms, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT_TRUE(odx_link_log_n(&node, ODX_LOG_INFO, too_long, sizeof(too_long)) == ODX_ERR_MTU_EXCEEDED);
    TEST_ASSERT_TRUE(odx_link_log_n(&node, ODX_LOG_INFO, with_nul, sizeof(with_nul)) == ODX_ERR_INVALID_ARG);

    TEST_ASSERT_TRUE(odx_link_log_n(&node, ODX_LOG_WARN, non_nul, sizeof(non_nul)) == ODX_OK);
    TEST_ASSERT_TRUE(odx_link_stream_flush(&node) == ODX_OK);
    pump_links(&bus, &node, &host, 3);
    TEST_ASSERT_TRUE(obs.log_hits == 1U);
    TEST_ASSERT_TRUE(obs.last_log_level == ODX_LOG_WARN);
    TEST_ASSERT_TRUE(obs.last_log_tick == expected_tick);
    TEST_ASSERT_TRUE(strcmp(obs.last_log_text, "abcd") == 0);

    /* Empty slice + explicit odx_link_log_at_n + io->get_tick_ms != NULL path + unbound RX cache */
    uint32_t explicit_tick = bus.now_ms + 5U;
    TEST_ASSERT_TRUE(odx_link_log_n(&node, ODX_LOG_INFO, "", 0U) == ODX_OK);
    TEST_ASSERT_TRUE(odx_link_log_at_n(&node, ODX_LOG_ERROR, explicit_tick, "hi!", 3U) == ODX_OK);
    TEST_ASSERT_TRUE(odx_link_stream_f32(&node, 30U, 12.25f, bus.now_ms) == ODX_OK);
    TEST_ASSERT_TRUE(odx_link_stream_flush(&node) == ODX_OK);

    uint32_t clk_tick = bus.now_ms;
    TEST_ASSERT_TRUE(odx_link_log_n(&host, ODX_LOG_INFO, "clk", 3U) == ODX_OK);
    TEST_ASSERT_TRUE(odx_link_stream_flush(&host) == ODX_OK);

    pump_links(&bus, &node, &host, 3);
    TEST_ASSERT_TRUE(obs.log_hits == 3U);
    TEST_ASSERT_TRUE(obs.last_log_tick == explicit_tick);
    TEST_ASSERT_TRUE(strcmp(obs.last_log_text, "hi!") == 0);
    TEST_ASSERT_TRUE(node_obs.log_hits == 1U);
    TEST_ASSERT_TRUE(node_obs.last_log_tick == clk_tick);
    TEST_ASSERT_TRUE(strcmp(node_obs.last_log_text, "clk") == 0);
    TEST_ASSERT_TRUE(obs.stream_hits == 1U);
    odx_link_val_t cached;
    TEST_ASSERT_TRUE(odx_link_stream_last_val(&host, 30U, &cached, NULL) == ODX_OK);
    TEST_ASSERT_TRUE(cached.v.f32 == 12.25f);

    /* odx_link_set_expected_node_id preserves matching latch, clears mismatch/ANY */
    TEST_ASSERT_TRUE(odx_session_send_heartbeat(&node.session, NULL) == ODX_OK);
    pump_links(&bus, &node, &host, 3);
    TEST_ASSERT_TRUE(host.dgram_rx.has_peer && (host.dgram_rx.peer_node_id == 1U));
    TEST_ASSERT_TRUE(host.session.has_peer && (host.session.peer_node_id == 1U));
    odx_link_set_expected_node_id(&host, 1U);
    TEST_ASSERT_TRUE(host.dgram_rx.has_peer && host.session.has_peer);
    odx_link_set_expected_node_id(&host, 7U);
    TEST_ASSERT_TRUE(!host.dgram_rx.has_peer && !host.session.has_peer);
    odx_link_set_expected_node_id(&host, ODX_NODE_ID_ANY);
    TEST_ASSERT_TRUE(odx_link_log_n(&node, ODX_LOG_INFO, "re", 2U) == ODX_OK);
    TEST_ASSERT_TRUE(odx_link_stream_flush(&node) == ODX_OK);
    TEST_ASSERT_TRUE(odx_session_send_heartbeat(&node.session, NULL) == ODX_OK);
    pump_links(&bus, &node, &host, 3);
    TEST_ASSERT_TRUE(host.dgram_rx.has_peer && host.session.has_peer);
    odx_link_set_expected_node_id(&host, ODX_NODE_ID_ANY);
    TEST_ASSERT_TRUE(!host.dgram_rx.has_peer && !host.session.has_peer);
    odx_link_set_expected_node_id(NULL, 1U);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_blob_abort_type_and_reason);
    RUN_TEST(test_node_id_any_latch);
    RUN_TEST(test_link_log_rx_bind_and_latch_reset);
    return UNITY_END();
}
