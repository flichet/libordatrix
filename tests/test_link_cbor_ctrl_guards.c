/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include <float.h>
#include <math.h>
#include <string.h>
#include "ordatrix/odx_blob.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_link.h"
#include "ordatrix/odx_session.h"
#include "ordatrix/odx_xfer.h"

void setUp(void) {}

void tearDown(void) {}

typedef struct {
    uint32_t now_ms;
    bool ready;
    int32_t fast_rc;
    int32_t rel_rc;
    int32_t pipe_rc;
    uint32_t abort_cnt;
    uint32_t ready_cnt;
    uint32_t done_cnt;
    odx_status_t done_st;
    int32_t reader_rc_override;
    uint8_t wire[2048];
    size_t wire_len;
} cg2_ctx_t;

static int32_t cg2_pipe_send(void *c, const uint8_t *d, uint16_t len) {
    cg2_ctx_t *x = (cg2_ctx_t *)c;
    if (x->pipe_rc < 0) { return x->pipe_rc; }
    if ((x->wire_len + len) <= sizeof(x->wire)) {
        memcpy(x->wire + x->wire_len, d, len);
        x->wire_len += len;
    }
    return (int32_t)len;
}

static int32_t cg2_fast(void *c, const uint8_t *d, uint16_t len) {
    (void)d;
    cg2_ctx_t *x = (cg2_ctx_t *)c;
    return (x->fast_rc < 0) ? x->fast_rc : (int32_t)len;
}

static uint32_t cg2_tick(void *c) { return ((cg2_ctx_t *)c)->now_ms; }

static uint16_t mk_cmd_frame(odx_msg_type_t tp, uint16_t cmd, uint32_t req_id, const uint8_t *p, uint16_t plen,
                             uint8_t *out, uint16_t cap) {
    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = ODX_PROTO_VERSION;
    h.msg_type = tp;
    h.flags = ODX_FLAG_NONE;
    h.node_id = 9U;
    h.boot_id = 77U;
    h.schema_or_cmd = cmd;
    h.seq_or_req_id = req_id;
    h.payload_len = plen;
    uint16_t ol = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, cap, &h, p, out, cap, &ol, NULL));
    return ol;
}

static int32_t cg2_dgram_send(void *c, const uint8_t *d, uint16_t len) { return cg2_fast(c, d, len); }

void test_crc32_k6_2seg_bind_and_next_wait_states(void) {
    const uint8_t a[4] = {1U, 2U, 3U, 4U};
    const uint8_t b[4] = {5U, 6U, 7U, 8U};
    const uint8_t ab[8] = {1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};
    uint32_t k6_full = odx_crc_compute(ODX_CRC32_K6, ab, sizeof(ab));
    TEST_ASSERT_EQUAL_UINT32(k6_full, odx_crc_compute_2seg(ODX_CRC32_K6, a, 4U, b, 4U));
    TEST_ASSERT_EQUAL_UINT32(odx_crc_compute(ODX_CRC32_K6, a, 4U), odx_crc_compute_2seg(ODX_CRC32_K6, a, 4U, b, 0U));
    TEST_ASSERT_EQUAL_UINT32(odx_crc_compute(ODX_CRC32_K6, a, 0U),
                             odx_crc_compute_2seg(ODX_CRC32_K6, NULL, 0U, NULL, 0U));
    TEST_ASSERT_EQUAL_UINT32(odx_crc_compute(ODX_CRC32C, a, 0U), odx_crc_compute_2seg(ODX_CRC32C, NULL, 0U, NULL, 0U));
    TEST_ASSERT_EQUAL_UINT32(odx_crc_compute(ODX_CRC8_FAST, a, 0U),
                             odx_crc_compute_2seg(ODX_CRC8_FAST, NULL, 0U, NULL, 0U));
    TEST_ASSERT_EQUAL_UINT32(odx_crc_compute(ODX_CRC16_K4, a, 0U),
                             odx_crc_compute_2seg(ODX_CRC16_K4, NULL, 0U, NULL, 0U));

    cg2_ctx_t ctx = {0};
    const odx_pipe_io_t pio = {cg2_pipe_send, cg2_tick, NULL};
    const odx_dgram_io_t dio = {cg2_dgram_send, cg2_tick, NULL};
    odx_link_t lnk;
    odx_link_cfg_t cfg;
    odx_link_entry_t ents[4];
    uint8_t prx[256], ptx[128], dtx[128];
    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.pipe_io = &pio;
    cfg.pipe_io_ctx = &ctx;
    cfg.pipe_max_frame = 64U;
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.dgram_io = &dio;
    cfg.dgram_io_ctx = &ctx;
    cfg.dgram_max_frame = 64U;
    cfg.dgram_tx_buf = dtx;
    cfg.dgram_tx_buf_cap = sizeof(dtx);
    cfg.dgram_flush_interval_ms = 0U;
    cfg.pipe_hb_interval_ms = 500U;
    cfg.pipe_hb_timeout_ms = 200U;
    cfg.pipe_req_timeout_ms = 300U;
    cfg.dgram_watchdog_timeout_ms = 400U;
    cfg.entries = ents;
    cfg.entries_cap = 4U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));

    float sv = 1.0F;
    bool sb = false;
    char long_rx[ODX_LINK_REMOTE_NAME_MAX + 2U];
    memset(long_rx, 's', sizeof(long_rx));
    long_rx[sizeof(long_rx) - 1U] = '\0';
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_stream_bind_val(NULL, 100U, "s", ODX_VAL_F32, &sv, 10U, true));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_bind_val(&lnk, 0U, "s", ODX_VAL_F32, &sv, 10U, true));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_stream_bind_val(&lnk, 100U, long_rx, ODX_VAL_F32, &sv, 10U, true));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_val(&lnk, 100U, "rx", ODX_VAL_F32, &sv, 10U, true));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_stream_bind_val(&lnk, 100U, "dup", ODX_VAL_F32, &sv, 10U, true));
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_link_stream_bind_ex(&lnk, 101U, "huge", 0x90000000U, 10U, ODX_RW, ODX_VAL_F32, &sv));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_bool(&lnk, 102U, "sb", &sb, 20U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_set_deadband(&lnk, 102U, 0.5, 100U));

    /* Exercise odx_link_next_wait across all active timer branches */
    TEST_ASSERT_EQUAL_UINT32(ODX_WAIT_FOREVER, odx_link_next_wait(NULL, 0U));
    lnk.session.tx_count = 4U;
    lnk.session.tx_flush_stalled = false;
    TEST_ASSERT_EQUAL_UINT32(0U, odx_link_next_wait(&lnk, 10U));
    lnk.session.tx_flush_stalled = true;
    lnk.session.tx_flush_stalled_ms = 9U;
    TEST_ASSERT_TRUE(odx_link_next_wait(&lnk, 10U) <= 1U);
    lnk.session.tx_count = 0U;
    lnk.session.tx_flush_stalled = false;
    lnk.tx_xfer.active = true;
    lnk.tx_xfer.timeout_ms = 50U;
    lnk.tx_xfer.sent_ms = 5U;
    TEST_ASSERT_EQUAL_UINT32(0U, odx_link_next_wait(&lnk, 10U));
    lnk.tx_xfer.wait_chunk_ack = true;
    lnk.session.rx_count = 2U;
    lnk.session.rx_last_byte_ms = 5U;
    lnk.pending_singles[0].active = true;
    lnk.pending_singles[0].timeout_ms = 40U;
    lnk.pending_singles[0].sent_ms = 5U;
    lnk.dgram_tx.pending_rec_count = 1U;
    lnk.dgram_flush_retry = false;
    TEST_ASSERT_EQUAL_UINT32(0U, odx_link_next_wait(&lnk, 10U));
    lnk.dgram_flush_retry = true;
    lnk.dgram_flush_retry_ms = 10U;
    lnk.dgram_rx.has_peer = true;
    lnk.dgram_rx.last_rx_ms = 5U;
    lnk.session.hb_waiting_ack = true;
    lnk.session.hb_last_tx_ms = 5U;
    lnk.session.pending_req.active = true;
    lnk.session.pending_req.sent_ms = 5U;
    lnk.session.client_txn.state = 1U;
    lnk.session.client_txn.timeout_ms = 200U;
    lnk.session.client_txn.started_ms = 5U;
    TEST_ASSERT_TRUE(odx_link_next_wait(&lnk, 10U) < 50U);

    /* Clear mock states and drive stream congestion cap + healthy recovery via odx_link_poll */
    lnk.tx_xfer.active = false;
    lnk.session.rx_count = 0U;
    lnk.pending_singles[0].active = false;
    lnk.dgram_tx.pending_rec_count = 0U;
    lnk.dgram_flush_retry = false;
    lnk.dgram_rx.has_peer = false;
    lnk.dgram_rx.cfg.watchdog_timeout_ms = 0U;
    lnk.session.cfg.heartbeat_interval_ms = 5000U;
    lnk.session.hb_waiting_ack = false;
    lnk.session.pending_req.active = false;
    lnk.session.client_txn.state = 0U;
    TEST_ASSERT_EQUAL_UINT8(1U, odx_link_throttle_div(NULL));
    lnk.throttle_div = 0U;
    TEST_ASSERT_EQUAL_UINT8(1U, odx_link_throttle_div(&lnk));
    lnk.throttle_div = 1U;
    ctx.fast_rc = ODX_ERR_TX_BUSY;
    for (uint32_t t = 10U; t <= 50U; t += 10U) {
        (void)odx_link_poll(&lnk, t);
    }
    TEST_ASSERT_EQUAL_UINT8(8U, odx_link_throttle_div(&lnk));
    TEST_ASSERT_TRUE(odx_link_next_wait(&lnk, 50U) <= 500U);
    ctx.fast_rc = 0;
    for (uint32_t t = 250U; t <= 2000U; t += 170U) {
        sb = !sb;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, t));
    }
    TEST_ASSERT_TRUE(odx_link_throttle_div(&lnk) < 8U);
    odx_link_select_peer(NULL, 0U);
    odx_link_select_peer(&lnk, ODX_NODE_ID_BROADCAST);
    odx_link_set_dst_node_id(NULL, 5U);
    TEST_ASSERT_EQUAL_UINT16(0U, odx_link_get_dst_node_id(NULL));
}

void test_cbor_ctrl_timers_transport_bridge_and_dgram_loss(void) {
    cg2_ctx_t ctx = {0};
    ctx.ready = true;
    const odx_transport_t noop_tr = {NULL, NULL, NULL, NULL, NULL, NULL, ODX_TRANSPORT_CAP_NONE};
    const odx_dgram_io_t dio_notick = {cg2_dgram_send, NULL, NULL};
    odx_link_t lnk;
    odx_link_cfg_t cfg;
    odx_link_entry_t ents[2];
    uint8_t dtx[128], ptx[128], prx[256], fr[128], cbor[48];

    /* Bridge transport with NULL send_fast / send_reliable */
    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.transport = &noop_tr;
    cfg.transport_ctx = &ctx;
    cfg.entries = ents;
    cfg.entries_cap = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 10U));

    /* Dgram-only link reporting RX packet loss (last_dgram_lost updated without pipe) */
    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.dgram_io = &dio_notick;
    cfg.dgram_io_ctx = &ctx;
    cfg.dgram_max_frame = 64U;
    cfg.dgram_tx_buf = dtx;
    cfg.dgram_tx_buf_cap = sizeof(dtx);
    cfg.dgram_flush_interval_ms = 50U;
    cfg.dgram_watchdog_timeout_ms = 500U;
    cfg.entries = ents;
    cfg.entries_cap = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    lnk.dgram_rx.stats.packets_lost = 2ULL;
    lnk.dgram_tx.pending_rec_count = 1U;
    lnk.dgram_tx.batch_start_ms = 5U;
    lnk.dgram_rx.has_peer = true;
    lnk.dgram_rx.last_rx_ms = 5U;
    TEST_ASSERT_TRUE(odx_link_next_wait(&lnk, 10U) <= 45U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 10U));

    /* Pipe + unified link: STREAM_CFG CBOR syntax/type/trailing errors, on_disconnect blob_rx
     * fallback, SBO wait */
    const odx_pipe_io_t pio = {cg2_pipe_send, NULL, NULL};
    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.pipe_io = &pio;
    cfg.pipe_io_ctx = &ctx;
    cfg.pipe_max_frame = 64U;
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.pipe_hb_interval_ms = 500U;
    cfg.pipe_hb_timeout_ms = 100U;
    cfg.entries = ents;
    cfg.entries_cap = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    cbor[0] = 0x01U; /* non-map CBOR */
    uint16_t fl = mk_cmd_frame(ODX_MSG_CMD_EXEC, ODX_LINK_SYS_STREAM_CFG, 1U, cbor, 1U, fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));
    cbor[0] = 0xA1U;
    cbor[1] = 0x01U;
    cbor[2] = 0x01U; /* map with integer key */
    fl = mk_cmd_frame(ODX_MSG_CMD_EXEC, ODX_LINK_SYS_STREAM_CFG, 2U, cbor, 3U, fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 1U);
    (void)odx_cbor_enc_cstr(&enc, "period");
    (void)odx_cbor_enc_cstr(&enc, "bad");
    fl = mk_cmd_frame(ODX_MSG_CMD_EXEC, ODX_LINK_SYS_STREAM_CFG, 3U, cbor, (uint16_t)odx_cbor_enc_size(&enc), fr,
                      sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));
    /* Valid map + trailing extra byte */
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 1U);
    (void)odx_cbor_enc_cstr(&enc, "rx_lost");
    (void)odx_cbor_enc_uint(&enc, 1U);
    size_t esz = odx_cbor_enc_size(&enc);
    cbor[esz] = 0x00U;
    fl = mk_cmd_frame(ODX_MSG_CMD_EXEC, ODX_LINK_SYS_STREAM_CFG, 4U, cbor, (uint16_t)(esz + 1U), fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));
    /* next_wait with hb_interval_ms > 0 + sbo_armed + circuit_tripped dgram loss skip */
    lnk.session.sbo_armed = true;
    lnk.session.sbo_armed_ms = 5U;
    TEST_ASSERT_TRUE(odx_link_next_wait(&lnk, 10U) <= 500U);
    lnk.session.cfg.callbacks = NULL;
    lnk.session.blob_rx.active = true;
    lnk.session.blob_rx.blob_type = 100U;
    lnk.dgram_rx.stats.packets_lost = 5ULL;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 15U));
    odx_link_on_disconnect(&lnk);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 20U));
}

static odx_status_t cg2_dummy_cmd(void *c, int64_t a) {
    (void)c;
    (void)a;
    return ODX_OK;
}

static void feed_enum_resp_bytes(odx_link_t *lnk, odx_msg_type_t mt, const uint8_t *cbor, uint16_t clen, uint8_t eid) {
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_enum_get_async(lnk, eid, 200U, NULL, NULL, NULL));
    uint8_t fr[256];
    uint16_t fl = 0U;
    odx_hdr_t h = {ODX_FRAME_MAGIC,
                   ODX_PROTO_VERSION,
                   mt,
                   9U,
                   ODX_FLAG_IS_RESPONSE,
                   1U,
                   lnk->session.pending_req.req_id,
                   10U,
                   (uint16_t)(ODX_LINK_SYS_ENUM_BASE | eid),
                   clen};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, lnk->session.effective_max_frame, &h, cbor, fr,
                                                     sizeof(fr), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(lnk, fr, fl));
}

void test_opts_null_guards_and_client_enum_cbor_errors(void) {
    cg2_ctx_t ctx = {0};
    const odx_pipe_io_t pio = {cg2_pipe_send, cg2_tick, NULL};
    odx_link_t lnk;
    odx_link_cfg_t cfg;
    odx_link_entry_t ents[8];
    uint8_t prx[1024], ptx[1024];
    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.pipe_io = &pio;
    cfg.pipe_io_ctx = &ctx;
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.entries = ents;
    cfg.entries_cap = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));

    /* NULL / empty / NULL-opts guards in odx_link_opts & odx_link_bind */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_add(NULL, "a", ODX_VAL_I32, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_add(&lnk, "", ODX_VAL_I32, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_add(NULL, "s", ODX_VAL_F32, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_add(&lnk, "", ODX_VAL_F32, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_cmd_add(NULL, "c", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_cmd_add(&lnk, "", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_rx_add_sized(NULL, "r", ODX_VAL_I32, NULL, 0U, 2U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_rx_add_sized(&lnk, "r", ODX_VAL_F32, NULL, 0U, 2U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_set_rx_bound_size(NULL, 1U, 2U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, odx_link_set_rx_bound_size(&lnk, 99U, 2U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_set_name_sbo(NULL, "p", NULL, -1, 10U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_set_name_sbo(&lnk, "", NULL, -1, 10U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_cmd_send_name_sbo(&lnk, "", 0, -1, 10U, NULL, NULL));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_add(&lnk, "p_null", ODX_VAL_I32, NULL, NULL));
    odx_param_opts_t p_ro = {0};
    p_ro.read_only = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_add(&lnk, "p_ro", ODX_VAL_I32, NULL, &p_ro));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_add(&lnk, "s_null", ODX_VAL_F32, NULL, NULL));
    odx_stream_opts_t s_minp = {0};
    s_minp.period_ms = 20U;
    s_minp.min_period_ms = 10U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_add(&lnk, "s_min", ODX_VAL_F32, NULL, &s_minp));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_add(&lnk, "c_null", cg2_dummy_cmd, NULL, NULL));
    odx_cmd_opts_t c_dc = {0};
    c_dc.double_confirm = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_add(&lnk, "c_dc", cg2_dummy_cmd, NULL, &c_dc));
    int16_t rx16 = 0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_rx_add_sized(&lnk, "rx16", ODX_VAL_I32, &rx16, 0U, 2U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_set_rx_bound_size(&lnk, odx_link_name_id("rx16"), 3U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_set_rx_bound_size(&lnk, odx_link_name_id("rx16"), 2U));
    /* Hash collision + full table wraparound -> ODX_ERR_BUFFER_TOO_SMALL */
    odx_param_opts_t col = {0};
    col.id = odx_link_name_id("full_8");
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_add(&lnk, "holder", ODX_VAL_I32, NULL, &col));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_link_param_add(&lnk, "full_8", ODX_VAL_I32, NULL, NULL));

    /* Pending log TX_BUSY, pending event slots exhaustion, & non-TX_BUSY poll abort */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_log_n_qos(&lnk, ODX_LOG_INFO, "l1", 2U, ODX_QOS_RELIABLE));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_link_log_n_qos(&lnk, ODX_LOG_INFO, "l2", 2U, ODX_QOS_RELIABLE));
    for (int i = 0; i < (int)ODX_LINK_MAX_PENDING_EVENTS + 1; ++i) {
        odx_link_val_t fv = {.type = ODX_VAL_F32, .v.f32 = (float)i};
        (void)odx_link_stream_val_qos(&lnk, odx_link_name_id("s_null"), &fv, (uint32_t)(i + 1), ODX_QOS_RELIABLE);
    }
    ctx.pipe_rc = (int32_t)ODX_ERR_IO;
    ctx.now_ms = 5000U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 5000U));
    TEST_ASSERT_EQUAL_UINT16(0U, lnk.pending_log_len);
    ctx.pipe_rc = 0;
    odx_link_on_disconnect(&lnk);

    /* odx_link_enum_get_async invalid IDs & malformed CBOR schema responses */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_enum_get_async(&lnk, 0U, 100U, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_enum_get_async(&lnk, 256U, 100U, NULL, NULL, NULL));
    feed_enum_resp_bytes(&lnk, ODX_MSG_NACK, (const uint8_t *)"\xFE\xFF\xFF\xFF", 4U, 1U);
    feed_enum_resp_bytes(&lnk, ODX_MSG_ACK, NULL, 0U, 1U);
    uint8_t cb[160];
    odx_cbor_enc_t e;
    /* Empty enum name + duplicate name + missing items + odd items + trailing byte */
    odx_cbor_enc_init(&e, cb, sizeof(cb));
    (void)odx_cbor_enc_map(&e, 1U);
    (void)odx_cbor_enc_cstr(&e, "name");
    (void)odx_cbor_enc_cstr(&e, "");
    feed_enum_resp_bytes(&lnk, ODX_MSG_SCHEMA_RESP, cb, (uint16_t)odx_cbor_enc_size(&e), 1U);

    odx_cbor_enc_init(&e, cb, sizeof(cb));
    (void)odx_cbor_enc_map(&e, 2U);
    (void)odx_cbor_enc_cstr(&e, "name");
    (void)odx_cbor_enc_cstr(&e, "A");
    (void)odx_cbor_enc_cstr(&e, "name");
    (void)odx_cbor_enc_cstr(&e, "B");
    feed_enum_resp_bytes(&lnk, ODX_MSG_SCHEMA_RESP, cb, (uint16_t)odx_cbor_enc_size(&e), 1U);

    odx_cbor_enc_init(&e, cb, sizeof(cb));
    (void)odx_cbor_enc_map(&e, 1U);
    (void)odx_cbor_enc_cstr(&e, "name");
    (void)odx_cbor_enc_cstr(&e, "OnlyName");
    feed_enum_resp_bytes(&lnk, ODX_MSG_SCHEMA_RESP, cb, (uint16_t)odx_cbor_enc_size(&e), 1U);

    odx_cbor_enc_init(&e, cb, sizeof(cb));
    (void)odx_cbor_enc_map(&e, 2U);
    (void)odx_cbor_enc_cstr(&e, "name");
    (void)odx_cbor_enc_cstr(&e, "OddItems");
    (void)odx_cbor_enc_cstr(&e, "items");
    (void)odx_cbor_enc_array(&e, 1U);
    (void)odx_cbor_enc_int(&e, 0);
    feed_enum_resp_bytes(&lnk, ODX_MSG_SCHEMA_RESP, cb, (uint16_t)odx_cbor_enc_size(&e), 1U);

    odx_cbor_enc_init(&e, cb, sizeof(cb));
    (void)odx_cbor_enc_map(&e, 2U);
    (void)odx_cbor_enc_cstr(&e, "name");
    (void)odx_cbor_enc_cstr(&e, "Ok");
    (void)odx_cbor_enc_cstr(&e, "items");
    (void)odx_cbor_enc_array(&e, 2U);
    (void)odx_cbor_enc_int(&e, 0);
    (void)odx_cbor_enc_cstr(&e, "ZERO");
    size_t sz = odx_cbor_enc_size(&e);
    cb[sz] = 0x00U;
    feed_enum_resp_bytes(&lnk, ODX_MSG_SCHEMA_RESP, cb, (uint16_t)(sz + 1U), 1U);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_crc32_k6_2seg_bind_and_next_wait_states);
    RUN_TEST(test_cbor_ctrl_timers_transport_bridge_and_dgram_loss);
    RUN_TEST(test_opts_null_guards_and_client_enum_cbor_errors);
    return UNITY_END();
}
