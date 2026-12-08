/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include "mock_io.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/ordatrix.h"

#include <string.h>

void setUp(void) {}
void tearDown(void) {}

typedef struct {
    uint32_t stream_hits;
    float last_f32;
    uint32_t cmd_hits;
    uint32_t blob_abort_hits;
    odx_status_t last_abort_reason;
    uint32_t reboots;
} log_latch_obs_t;

static void r2_on_stream(void *ctx, uint16_t id, uint32_t tick_ms, const odx_link_val_t *val) {
    (void)id;
    (void)tick_ms;
    log_latch_obs_t *o = (log_latch_obs_t *)ctx;
    o->stream_hits++;
    if ((val != NULL) && (val->type == (uint8_t)ODX_VAL_F32)) { o->last_f32 = val->v.f32; }
}

static odx_status_t r2_on_cmd(void *ctx, int64_t arg) {
    (void)arg;
    ((log_latch_obs_t *)ctx)->cmd_hits++;
    return ODX_OK;
}

static odx_status_t r2_blob_start(void *ctx, uint16_t bt, uint32_t sz, uint32_t crc) {
    (void)ctx;
    (void)bt;
    (void)sz;
    (void)crc;
    return ODX_OK;
}

static void r2_blob_abort(void *ctx, uint16_t bt, odx_status_t reason) {
    (void)bt;
    log_latch_obs_t *o = (log_latch_obs_t *)ctx;
    o->blob_abort_hits++;
    o->last_abort_reason = reason;
}

static void r2_on_reboot(void *ctx, uint16_t id, uint32_t old_id, uint32_t new_id) {
    (void)id;
    (void)old_id;
    (void)new_id;
    ((log_latch_obs_t *)ctx)->reboots++;
}

static void feed_pipe_frame(odx_link_t *dst, uint8_t msg_type, uint16_t node_id, uint32_t boot_id, uint32_t req_id,
                            uint16_t schema_or_cmd, const uint8_t *pl, uint16_t pl_len) {
    uint8_t buf[128];
    uint16_t flen = 0U;
    odx_hdr_t hdr = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION, msg_type, node_id, ODX_FLAG_NONE, boot_id, req_id, 100U, schema_or_cmd,
        pl_len};
    TEST_ASSERT_TRUE(odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &hdr, pl, buf, (uint16_t)sizeof(buf), &flen, NULL) ==
                     ODX_OK);
    TEST_ASSERT_TRUE(odx_link_feed_bytes(dst, buf, flen) == ODX_OK);
}

static odx_status_t feed_dgram_val(odx_mock_bus_t *bus, odx_link_t *dst, uint16_t src_node_id, uint32_t src_boot_id,
                                   uint32_t seq, uint32_t tick_ms, uint16_t stream_id, float val) {
    uint8_t rec[12];
    odx_le_write_u16(&rec[0], stream_id);
    rec[2] = (uint8_t)ODX_VAL_F32;
    rec[3] = 0U;
    TEST_ASSERT_TRUE(odx_f32_le_write(&rec[4], val) == ODX_OK);

    uint8_t pl[ODX_DGRAM_BATCH_HDR_SIZE + ODX_DGRAM_BATCH_REC_HDR_SIZE + sizeof(rec)];
    odx_le_write_u16(&pl[0], (uint16_t)sizeof(rec));
    odx_le_write_u16(&pl[2], 1U);
    odx_le_write_u32(&pl[4], 0U);
    odx_le_write_u32(&pl[8], tick_ms);
    memcpy(&pl[12], rec, sizeof(rec));

    uint8_t frame[128];
    uint16_t flen = 0U;
    odx_hdr_t hdr = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION,      ODX_MSG_TELEMETRY_BATCH, src_node_id, ODX_FLAG_NONE, src_boot_id, seq,
        tick_ms,         ODX_LINK_SCHEMA_STREAM, (uint16_t)sizeof(pl)};
    TEST_ASSERT_TRUE(odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &hdr, pl, frame, (uint16_t)sizeof(frame), &flen, NULL) ==
                     ODX_OK);
    (void)bus;
    return odx_link_feed_dgram(dst, frame, flen, tick_ms);
}

static void init_host_link(odx_mock_bus_t *bus, odx_link_t *host, const odx_link_callbacks_t *cbs, log_latch_obs_t *obs,
                           uint8_t *utx, uint8_t *trx, size_t trx_cap, uint8_t *ttx, size_t ttx_cap,
                           odx_link_entry_t *ent, uint16_t ent_cap, odx_link_rx_sample_t *rx_cache, uint16_t rx_cap,
                           uint16_t expected_node_id) {
    odx_link_cfg_t hc;
    odx_link_cfg_init(&hc, 2U, 0x2222U);
    hc.dgram_io = &bus->dgram_io_b;
    hc.dgram_io_ctx = &bus->ctx_b;
    hc.pipe_io = &bus->pipe_io_b;
    hc.pipe_io_ctx = &bus->ctx_b;
    hc.dgram_tx_buf = utx;
    hc.dgram_tx_buf_cap = ODX_DEFAULT_FRAME_SIZE;
    hc.pipe_rx_buf = trx;
    hc.pipe_rx_buf_cap = trx_cap;
    hc.pipe_tx_buf = ttx;
    hc.pipe_tx_buf_cap = ttx_cap;
    hc.entries = ent;
    hc.entries_cap = ent_cap;
    hc.rx_cache = rx_cache;
    hc.rx_cache_cap = rx_cap;
    hc.expected_node_id = expected_node_id;
    hc.callbacks = cbs;
    hc.app_ctx = obs;
    TEST_ASSERT_TRUE(odx_link_init(host, &hc) == ODX_OK);
}

static void test_log_level_truncation_guard(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    log_latch_obs_t obs;
    memset(&obs, 0, sizeof(obs));
    static uint8_t utx[ODX_DEFAULT_FRAME_SIZE], trx[4096], ttx[4096];
    static odx_link_entry_t ent[4];
    static odx_link_rx_sample_t rx_cache[2];
    odx_link_t link;
    init_host_link(&bus, &link, NULL, &obs, utx, trx, sizeof(trx), ttx, sizeof(ttx), ent, 4U, rx_cache, 2U,
                   ODX_NODE_ID_ANY);

    TEST_ASSERT_TRUE(odx_link_log_n(&link, (odx_log_level_t)256, "x", 1U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT_TRUE(odx_link_log_at_n(&link, (odx_log_level_t)256, 100U, "x", 1U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT_TRUE(odx_link_log_n(&link, (odx_log_level_t)-1, "x", 1U) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT_TRUE(odx_link_log_n(&link, ODX_LOG_ERROR, "ok", 2U) == ODX_OK);
}

static void test_reset_peer_latch_clears_all_state(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    log_latch_obs_t obs;
    memset(&obs, 0, sizeof(obs));

    odx_link_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_stream = r2_on_stream;
    cbs.on_peer_reboot = r2_on_reboot;

    static uint8_t utx[ODX_DEFAULT_FRAME_SIZE], trx[4096], ttx[4096];
    static odx_link_entry_t ent[8];
    static odx_link_rx_sample_t rx_cache[4];
    odx_link_t host;
    init_host_link(&bus, &host, &cbs, &obs, utx, trx, sizeof(trx), ttx, sizeof(ttx), ent, 8U, rx_cache, 4U,
                   ODX_NODE_ID_ANY);
    host.session.cfg.callbacks = &host.pipe_cbs; /* already wired; hook blob callbacks cleanly */

    float rx_f = 0.0f;
    TEST_ASSERT_TRUE(odx_link_stream_bind_rx_f32(&host, 10U, "sig", &rx_f) == ODX_OK);
    TEST_ASSERT_TRUE(odx_link_cmd_bind(&host, 20U, "sbo_c", r2_on_cmd, &obs, ODX_ACCESS_RW_SBO) == ODX_OK);
    TEST_ASSERT_TRUE(odx_link_cmd_bind(&host, 21U, "fast_c", r2_on_cmd, &obs, ODX_ACCESS_RW) == ODX_OK);

    /* Hook blob callbacks onto session callbacks via app callbacks chain isn't needed if tested on
     * session */
    static odx_app_callbacks_t blob_cbs;
    blob_cbs = host.pipe_cbs;
    blob_cbs.on_blob_start = r2_blob_start;
    blob_cbs.on_blob_abort = r2_blob_abort;
    host.session.cfg.callbacks = &blob_cbs;
    host.session.cfg.app_ctx = &host;

    /* Note: on_blob_abort inside session passes app_ctx (&host); test session blob_rx active
     * directly too */
    /* Peer A (node 1, boot 0x1111) populates rx_cache at tick 50000, idemp_cache(req 1), sbo_armed,
     * blob_rx */
    TEST_ASSERT_TRUE(feed_dgram_val(&bus, &host, 1U, 0x1111U, 1U, 50000U, 10U, 11.5f) == ODX_OK);
    TEST_ASSERT_TRUE((host.rx_cache_count == 1U) && (rx_f == 11.5f) && ent[0].has_last_tx);

    const uint8_t cmd_cbor[6] = {0xA1U, 0x63U, 'a', 'r', 'g', 0x00U}; /* {"arg": 0} */
    feed_pipe_frame(&host, ODX_MSG_CMD_EXEC, 1U, 0x1111U, 1U, 21U, cmd_cbor, sizeof(cmd_cbor));
    TEST_ASSERT_TRUE(obs.cmd_hits == 1U);
    feed_pipe_frame(&host, ODX_MSG_CMD_PREPARE, 1U, 0x1111U, 2U, 20U, cmd_cbor, sizeof(cmd_cbor));
    TEST_ASSERT_TRUE(host.session.sbo_armed && host.staged_cmd_valid && (host.session.sbo_token != 0ULL));

    uint8_t bstart[ODX_BLOB_START_HDR_SIZE];
    odx_le_write_u32(&bstart[0], 64U);
    odx_le_write_u32(&bstart[4], 0x12345678U);
    feed_pipe_frame(&host, ODX_MSG_BLOB_START, 1U, 0x1111U, 3U, 0x42U, bstart, sizeof(bstart));
    TEST_ASSERT_TRUE(host.session.blob_rx.active);

    /* Switching expected_node_id clears ALL old peer state cleanly */
    blob_cbs.on_blob_abort = NULL;
    odx_link_set_expected_node_id(&host, 5U);
    TEST_ASSERT_TRUE(!host.dgram_rx.has_peer && !host.session.has_peer);
    TEST_ASSERT_TRUE(host.rx_cache_count == 0U);
    TEST_ASSERT_TRUE(!ent[0].has_last_tx);
    TEST_ASSERT_TRUE(!host.staged_param_valid && !host.staged_cmd_valid);
    TEST_ASSERT_TRUE(!host.session.sbo_armed && (host.session.sbo_token == 0ULL));
    TEST_ASSERT_TRUE(!host.session.blob_rx.active);

    /* Peer B (node 5, boot 0x5555) connects with req_id=1 (must re-execute!) and smaller tick 100U
     */
    feed_pipe_frame(&host, ODX_MSG_CMD_EXEC, 5U, 0x5555U, 1U, 21U, cmd_cbor, sizeof(cmd_cbor));
    TEST_ASSERT_TRUE(obs.cmd_hits == 2U);
    TEST_ASSERT_TRUE(host.session.stats.idempotent_hits == 0U);
    TEST_ASSERT_TRUE(feed_dgram_val(&bus, &host, 5U, 0x5555U, 1U, 100U, 10U, 99.25f) == ODX_OK);
    TEST_ASSERT_TRUE((obs.stream_hits == 2U) && (rx_f == 99.25f) && (obs.reboots == 0U));

    /* Verify standalone session on_blob_abort notification when blob_rx is active during latch
     * reset */
    blob_cbs.on_blob_abort = r2_blob_abort;
    host.session.cfg.callbacks = &blob_cbs;
    host.session.cfg.app_ctx = &obs;
    feed_pipe_frame(&host, ODX_MSG_BLOB_START, 5U, 0x5555U, 9U, 0x77U, bstart, sizeof(bstart));
    TEST_ASSERT_TRUE(host.session.blob_rx.active);
    odx_link_set_expected_node_id(&host, ODX_NODE_ID_ANY);
    TEST_ASSERT_TRUE(!host.session.blob_rx.active);
    TEST_ASSERT_TRUE((obs.blob_abort_hits == 1U) && (obs.last_abort_reason == ODX_ERR_BAD_NODE_ID));
}

static void test_dual_channel_split_latch_any(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    log_latch_obs_t obs;
    memset(&obs, 0, sizeof(obs));

    odx_link_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_peer_reboot = r2_on_reboot;

    static uint8_t utx[ODX_DEFAULT_FRAME_SIZE], trx[4096], ttx[4096];
    static odx_link_entry_t ent[4];
    static odx_link_rx_sample_t rx_cache[2];
    odx_link_t host;
    init_host_link(&bus, &host, &cbs, &obs, utx, trx, sizeof(trx), ttx, sizeof(ttx), ent, 4U, rx_cache, 2U,
                   ODX_NODE_ID_ANY);

    /* Case A: Pipe latches node 3 first -> dgram immediately rejects rogue node 4 */
    feed_pipe_frame(&host, ODX_MSG_HEARTBEAT, 3U, 0x3333U, 1U, 0U, NULL, 0U);
    TEST_ASSERT_TRUE(host.session.has_peer && (host.session.peer_node_id == 3U));
    TEST_ASSERT_TRUE(host.dgram_rx.has_peer && (host.dgram_rx.peer_node_id == 3U));
    TEST_ASSERT_TRUE(feed_dgram_val(&bus, &host, 4U, 0x4444U, 1U, 100U, 10U, 1.0f) == ODX_ERR_BAD_NODE_ID);
    TEST_ASSERT_TRUE((host.dgram_rx.stats.frames_bad_node == 1U) && (obs.reboots == 0U));
    TEST_ASSERT_TRUE(feed_dgram_val(&bus, &host, 3U, 0x3333U, 1U, 110U, 10U, 2.0f) == ODX_OK);
    TEST_ASSERT_TRUE(obs.reboots == 0U);

    /* Case B: Reset to ANY, dgram latches node 6 first -> pipe immediately rejects rogue node 7 */
    odx_link_set_expected_node_id(&host, ODX_NODE_ID_ANY);
    TEST_ASSERT_TRUE(feed_dgram_val(&bus, &host, 6U, 0x6666U, 1U, 200U, 10U, 3.0f) == ODX_OK);
    TEST_ASSERT_TRUE(host.dgram_rx.has_peer && (host.dgram_rx.peer_node_id == 6U));
    TEST_ASSERT_TRUE(host.session.has_peer && (host.session.peer_node_id == 6U));
    feed_pipe_frame(&host, ODX_MSG_HEARTBEAT, 7U, 0x7777U, 1U, 0U, NULL, 0U);
    TEST_ASSERT_TRUE((host.session.stats.frames_bad_node == 1U) && (obs.reboots == 0U));
    feed_pipe_frame(&host, ODX_MSG_HEARTBEAT, 6U, 0x6666U, 2U, 0U, NULL, 0U);
    TEST_ASSERT_TRUE((host.session.stats.frames_bad_node == 1U) && (obs.reboots == 0U));
}

typedef struct {
    int32_t dgram_rc;
    int32_t pipe_rc;
    int32_t tr_poll_rc;
    int32_t set_rc_in_reader;
} ll_io_ctx_t;

static int32_t ll_send_d(void *c, const uint8_t *d, uint16_t l) {
    (void)d;
    ll_io_ctx_t *x = (ll_io_ctx_t *)c;
    return (x->dgram_rc < 0) ? x->dgram_rc : (int32_t)l;
}
static int32_t ll_send_p(void *c, const uint8_t *d, uint16_t l) {
    (void)d;
    ll_io_ctx_t *x = (ll_io_ctx_t *)c;
    return (x->pipe_rc < 0) ? x->pipe_rc : (int32_t)l;
}
static int32_t ll_tr_poll(void *c, void *lnk, uint32_t now_ms) {
    (void)lnk;
    (void)now_ms;
    return ((ll_io_ctx_t *)c)->tr_poll_rc;
}
static int32_t ll_reader_fail_tx(void *c, uint32_t off, uint8_t *dst, uint16_t len) {
    (void)off;
    memset(dst, 0x22, len);
    ll_io_ctx_t *x = (ll_io_ctx_t *)c;
    x->pipe_rc = x->set_rc_in_reader;
    return (int32_t)len;
}

static void test_flat_guards_transport_unified_and_xfer_tx_finish_errs(void) {
    odx_link_cfg_init(NULL, 1U, 1U);

    ll_io_ctx_t ictx = {0, 0, 0, 0};
    static uint8_t prx[512], ptx[512], dtx[256];
    static odx_link_entry_t ents[8];
    static odx_link_t lnk;
    odx_transport_t tr;
    memset(&tr, 0, sizeof(tr));
    tr.send_reliable = ll_send_p;
    tr.poll = ll_tr_poll;
    odx_link_cfg_t cfg;
    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.transport = &tr;
    cfg.transport_ctx = &ictx;
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.pipe_max_frame = 128U;
    cfg.entries = ents;
    cfg.entries_cap = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    TEST_ASSERT_EQUAL_UINT32(0U, odx_transport_now_ms(&tr, &ictx));

    /* First poll clockless with pending_events[0] active + transport->poll error */
    uint32_t val_u = 7U;
    odx_param_opts_t popts = {0};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_add(&lnk, "p0", ODX_VAL_U32, &val_u, &popts));
    odx_stream_opts_t sopts = {0};
    sopts.period_ms = 10U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_add(&lnk, "s0", ODX_VAL_U32, &val_u, &sopts));
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_link_stream_rx_add_sized(&lnk, "rx_long_name_for_hash", ODX_VAL_U32, &val_u, 0U, 4U));
    log_latch_obs_t cobs = {0};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_add(&lnk, "c0", r2_on_cmd, &cobs, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_flat(&lnk, "px", ODX_VAL_U32, &val_u, 4U,
                                                                     ODX_MODE_READ_WRITE | ODX_MODE_READ_ONLY));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_set_name_sbo(NULL, "p0", NULL, 1, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_set_name_sbo(&lnk, "unknown", NULL, 1, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_stream_push_name(&lnk, "bad", NULL, 0U, ODX_QOS_BEST_EFFORT));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_log_n_qos(&lnk, ODX_LOG_INFO, "e", 1U, ODX_QOS_RELIABLE));
    ictx.tr_poll_rc = (int32_t)ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_link_poll(&lnk, 100U));
    ictx.tr_poll_rc = 0;

    /* Unified session dgram frames (log batch + malformed batch header/len/msg) */
    uint8_t logb[20], ubuf[80];
    odx_le_write_u16(&logb[0], 4U);
    odx_le_write_u16(&logb[2], 1U);
    odx_le_write_u16(&logb[4], 0U);
    odx_le_write_u16(&logb[6], 0U);
    odx_le_write_u32(&logb[8], 10U);
    logb[12] = (uint8_t)ODX_LOG_INFO;
    logb[13] = 2U;
    logb[14] = 'o';
    logb[15] = 'k';
    const uint16_t lens[3] = {16U, 16U, 4U};
    for (int k = 0; k < 3; ++k) {
        if (k == 1) { odx_le_write_u16(&logb[2], 0U); }
        odx_hdr_t bh = {ODX_FRAME_MAGIC,         ODX_PROTO_VERSION,
                        ODX_MSG_TELEMETRY_BATCH, 2U,
                        ODX_FLAG_NONE,           0x22U,
                        (uint32_t)(k + 1),       100U,
                        ODX_LINK_SCHEMA_LOG,     lens[k]};
        uint16_t ul = 0U;
        TEST_ASSERT_EQUAL_INT32(
            ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, sizeof(ubuf), &bh, logb, ubuf, sizeof(ubuf), &ul, NULL));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, ubuf, ul));
    }

    /* Xfer reader failure injected inside reader right before tx_finish + chunked TX_BUSY rollback */
    ictx.set_rc_in_reader = (int32_t)ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_send_buf_reader(&lnk, 30U, 10U, ll_reader_fail_tx, &ictx, 0U, NULL, NULL));
    ictx.pipe_rc = 0;
    ictx.set_rc_in_reader = (int32_t)ODX_ERR_TX_BUSY;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf_reader(&lnk, 30U, 200U, ll_reader_fail_tx, &ictx, 0U, NULL, NULL));
    odx_hdr_t ah = {ODX_FRAME_MAGIC, ODX_PROTO_VERSION,  ODX_MSG_ACK, 2U, ODX_FLAG_IS_RESPONSE,
                    0x22U,           lnk.tx_xfer.req_id, 0U,          0U, 4U};
    uint8_t ack4[4] = {0}, aw[64];
    uint16_t al = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_UNIFIED, sizeof(aw), &ah, ack4, aw, sizeof(aw), &al, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, aw, al));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&lnk, 110U));

    /* Transport_poll_streams errors: reliable poll fail + best_effort non-IO reject + dgram_tx_poll TX_BUSY */
    ictx.pipe_rc = (int32_t)ODX_ERR_IO;
    cfg.entries[1].flags |= (uint8_t)ODX_LINK_RELIABLE;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_link_poll(&lnk, 120U));
    odx_transport_t tr2 = {ll_send_d, NULL, NULL, NULL, NULL, NULL, 0U};
    cfg.transport = &tr2;
    cfg.dgram_tx_buf = dtx;
    cfg.dgram_tx_buf_cap = sizeof(dtx);
    cfg.pipe_rx_buf = NULL;
    cfg.pipe_rx_buf_cap = 0U;
    cfg.pipe_tx_buf = NULL;
    cfg.pipe_tx_buf_cap = 0U;
    cfg.dgram_max_frame = 128U;
    cfg.dgram_flush_interval_ms = 5U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_add(&lnk, "be2", ODX_VAL_U32, &val_u, &sopts));
    ictx.dgram_rc = (int32_t)ODX_ERR_TX_BUSY;
    lnk.dgram_tx.batch_start_ms = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_link_poll(&lnk, 50U));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_log_level_truncation_guard);
    RUN_TEST(test_reset_peer_latch_clears_all_state);
    RUN_TEST(test_dual_channel_split_latch_any);
    RUN_TEST(test_flat_guards_transport_unified_and_xfer_tx_finish_errs);
    return UNITY_END();
}
