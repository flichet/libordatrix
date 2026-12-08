/* SPDX-License-Identifier: Apache-2.0 */
#include <string.h>

#include "unity.h"

#include "mock_io.h"
#include "ordatrix/odx_endian.h"

typedef struct {
    uint32_t telemetry_calls;
    uint16_t last_schema;
    uint16_t last_size;
    uint32_t last_tick_ms;
    uint8_t last_payload[65535];
    uint32_t err_calls;
    odx_status_t last_err;
} edge_dgram_cap_t;

static odx_mock_bus_t g_bus;
static edge_dgram_cap_t g_cap;
static uint8_t g_tx_buf[ODX_DEFAULT_FRAME_SIZE];
static uint8_t g_reasm_buf[65535];
static uint8_t g_big_src[65535];

static void on_edge_telemetry(void *ctx, const odx_hdr_t *hdr, const uint8_t *rec, uint16_t rec_sz) {
    edge_dgram_cap_t *c = (edge_dgram_cap_t *)ctx;
    c->telemetry_calls++;
    c->last_schema = hdr->schema_or_cmd;
    c->last_size = rec_sz;
    c->last_tick_ms = hdr->tick_ms;
    if ((rec != NULL) && (rec_sz > 0U)) { memcpy(c->last_payload, rec, rec_sz); }
}

static void on_edge_comm_err(void *ctx, odx_status_t err, const odx_hdr_t *hdr) {
    (void)hdr;
    edge_dgram_cap_t *c = (edge_dgram_cap_t *)ctx;
    c->err_calls++;
    c->last_err = err;
}

void setUp(void) {
    odx_mock_bus_init(&g_bus, false);
    memset(&g_cap, 0, sizeof(g_cap));
    memset(g_tx_buf, 0, sizeof(g_tx_buf));
    memset(g_reasm_buf, 0, sizeof(g_reasm_buf));
}

void tearDown(void) {}

static void encode_batch_frame(uint8_t *out, uint16_t *out_len, uint32_t seq, uint32_t tick_ms, uint16_t ttl_ms) {
    uint8_t payload[ODX_DGRAM_BATCH_HDR_SIZE + ODX_DGRAM_BATCH_REC_HDR_SIZE + 4U];
    odx_le_write_u16(&payload[0], 4U);
    odx_le_write_u16(&payload[2], 1U);
    odx_le_write_u16(&payload[4], ttl_ms);
    odx_le_write_u16(&payload[6], 0U);
    odx_le_write_u32(&payload[8], tick_ms);
    odx_le_write_u32(&payload[12], seq);

    odx_hdr_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = ODX_FRAME_MAGIC;
    hdr.proto_ver = ODX_PROTO_VERSION;
    hdr.msg_type = ODX_MSG_TELEMETRY_BATCH;
    hdr.node_id = 10U;
    hdr.boot_id = 0x11223344U;
    hdr.seq_or_req_id = seq;
    hdr.tick_ms = tick_ms;
    hdr.schema_or_cmd = 0x0101U;
    hdr.payload_len = (uint16_t)sizeof(payload);

    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &hdr, payload, out, ODX_DEFAULT_FRAME_SIZE, out_len, NULL));
}

static void encode_frag_frame(uint8_t *out, uint16_t *out_len, uint32_t seq, uint16_t schema_id, uint32_t group_id,
                              uint16_t total_size, uint16_t part_idx, uint16_t part_total, uint16_t chunk_len,
                              uint32_t tick_ms, uint16_t ttl_ms) {
    uint8_t payload[ODX_DEFAULT_MAX_PAYLOAD];
    memset(payload, 0x5AU, sizeof(payload));
    odx_le_write_u32(&payload[0], group_id);
    odx_le_write_u16(&payload[4], total_size);
    odx_le_write_u16(&payload[6], part_idx);
    odx_le_write_u16(&payload[8], part_total);
    odx_le_write_u16(&payload[10], ttl_ms);

    odx_hdr_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = ODX_FRAME_MAGIC;
    hdr.proto_ver = ODX_PROTO_VERSION;
    hdr.msg_type = ODX_MSG_TELEMETRY_FRAG;
    hdr.node_id = 10U;
    hdr.boot_id = 0x11223344U;
    hdr.seq_or_req_id = seq;
    hdr.tick_ms = tick_ms;
    hdr.schema_or_cmd = schema_id;
    hdr.payload_len = (uint16_t)(ODX_DGRAM_FRAG_HDR_SIZE + chunk_len);

    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &hdr, payload, out, ODX_DEFAULT_FRAME_SIZE, out_len, NULL));
}

void test_dgram_tick_ttl_and_watchdog_wraparound(void) {
    odx_app_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_telemetry = on_edge_telemetry;
    cbs.on_comm_error = on_edge_comm_err;

    odx_dgram_rx_t rx;
    odx_dgram_rx_cfg_t rx_cfg = {
        &g_bus.dgram_io_b, &cbs, &g_cap, 10U, 16U, g_reasm_buf, (uint16_t)sizeof(g_reasm_buf), 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_init(&rx, &rx_cfg));

    uint8_t wire[ODX_DEFAULT_FRAME_SIZE];
    uint16_t wlen = 0U;

    /* TX wraps through UINT32_MAX while RX clock sits at arbitrary +0x60U offset */
    encode_batch_frame(wire, &wlen, 1U, 0xFFFFFFF8U, 10U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, wire, wlen, 0x00000058U));
    TEST_ASSERT_EQUAL_UINT32(1U, g_cap.telemetry_calls);
    TEST_ASSERT_EQUAL_UINT32(0xFFFFFFF8U, g_cap.last_tick_ms);

    /* +12ms later: TX wrapped to 0x00000004, RX advanced to 0x00000064 (+2ms transit <= 10ms) */
    encode_batch_frame(wire, &wlen, 2U, 0x00000004U, 10U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, wire, wlen, 0x00000066U));
    TEST_ASSERT_EQUAL_UINT32(2U, g_cap.telemetry_calls);
    TEST_ASSERT_EQUAL_UINT32(0x00000004U, g_cap.last_tick_ms);

    /* Stale packet across wraparound: TX 0xFFFFFFF0, RX 0x00000070 (+32ms jitter > 10ms TTL) */
    encode_batch_frame(wire, &wlen, 3U, 0xFFFFFFF0U, 10U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_STALE, odx_dgram_feed(&rx, wire, wlen, 0x00000070U));
    TEST_ASSERT_EQUAL_UINT64(1ULL, rx.stats.frames_stale);

    /* Re-anchor last_rx_ms near UINT32_MAX for watchdog wraparound */
    encode_batch_frame(wire, &wlen, 4U, 0xFFFFFFFAU, 100U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, wire, wlen, 0xFFFFFFF6U));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_poll(&rx, 0xFFFFFFFFU)); /* 9ms < 16ms */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_poll(&rx, 0x00000005U)); /* 15ms < 16ms */
    TEST_ASSERT_EQUAL_UINT64(0ULL, rx.stats.watchdog_timeouts);

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_dgram_rx_poll(&rx, 0x00000006U)); /* 16ms */
    TEST_ASSERT_EQUAL_UINT64(1ULL, rx.stats.watchdog_timeouts);
    TEST_ASSERT_EQUAL_UINT32(1U, g_cap.err_calls);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, g_cap.last_err);

    /* Already reported once: subsequent poll stays quiet until next frame */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_poll(&rx, 0x00000010U));
    TEST_ASSERT_EQUAL_UINT64(1ULL, rx.stats.watchdog_timeouts);
}

void test_dgram_seq_window_wraparound_and_int32_min(void) {
    odx_app_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_telemetry = on_edge_telemetry;

    odx_dgram_rx_t rx;
    odx_dgram_rx_cfg_t rx_cfg = {
        &g_bus.dgram_io_b, &cbs, &g_cap, 10U, 0U, g_reasm_buf, (uint16_t)sizeof(g_reasm_buf), 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_init(&rx, &rx_cfg));

    uint8_t wire[ODX_DEFAULT_FRAME_SIZE];
    uint16_t wlen = 0U;

    /* Start near UINT32_MAX */
    encode_batch_frame(wire, &wlen, 0xFFFFFFFCU, 100U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, wire, wlen, 100U));
    TEST_ASSERT_EQUAL_UINT32(1U, g_cap.telemetry_calls);

    /* Jump past wraparound to seq = 2 (skipped FFFFFFFD, FFFFFFFE, FFFFFFFF, 0, 1 => 5 lost) */
    encode_batch_frame(wire, &wlen, 0x00000002U, 101U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, wire, wlen, 101U));
    TEST_ASSERT_EQUAL_UINT64(5ULL, rx.stats.packets_lost);
    TEST_ASSERT_EQUAL_UINT32(2U, g_cap.telemetry_calls);

    /* Exact duplicate of current last_seq = 2 */
    encode_batch_frame(wire, &wlen, 0x00000002U, 101U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, wire, wlen, 101U));
    TEST_ASSERT_EQUAL_UINT64(1ULL, rx.stats.packets_duplicated);
    TEST_ASSERT_EQUAL_UINT32(2U, g_cap.telemetry_calls);

    /* Late out-of-order arrivals crossing wraparound backwards */
    encode_batch_frame(wire, &wlen, 0xFFFFFFFFU, 102U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, wire, wlen, 102U));
    encode_batch_frame(wire, &wlen, 0x00000000U, 102U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, wire, wlen, 102U));
    encode_batch_frame(wire, &wlen, 0xFFFFFFFEU, 102U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, wire, wlen, 102U));
    TEST_ASSERT_EQUAL_UINT64(3ULL, rx.stats.packets_reordered);
    TEST_ASSERT_EQUAL_UINT64(2ULL, rx.stats.packets_lost);
    TEST_ASSERT_EQUAL_UINT32(5U, g_cap.telemetry_calls);

    /* Duplicate of already recovered wrapped seq */
    encode_batch_frame(wire, &wlen, 0xFFFFFFFFU, 102U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, wire, wlen, 102U));
    TEST_ASSERT_EQUAL_UINT64(2ULL, rx.stats.packets_duplicated);
    TEST_ASSERT_EQUAL_UINT32(5U, g_cap.telemetry_calls);

    /* Advance by 59 -> last_seq = 0x0000003D; ago = 63 (0xFFFFFFFE) is already seen, 0xFFFFFFFD is
     * ago=64 */
    encode_batch_frame(wire, &wlen, 0x0000003BU, 110U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, wire, wlen, 110U));
    TEST_ASSERT_EQUAL_UINT32(6U, g_cap.telemetry_calls);
    /* ago = 63 (0xFFFFFFFC) already seen => duplicated; ago = 62 (0xFFFFFFFD) unseen => reordered
     */
    encode_batch_frame(wire, &wlen, 0xFFFFFFFDU, 110U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, wire, wlen, 110U));
    TEST_ASSERT_EQUAL_UINT64(4ULL, rx.stats.packets_reordered);
    TEST_ASSERT_EQUAL_UINT32(7U, g_cap.telemetry_calls);

    /* Advance 1 more -> last_seq = 0x0000003CU; 0xFFFFFFFC now has ago = 64 -> too_old */
    encode_batch_frame(wire, &wlen, 0x0000003CU, 111U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, wire, wlen, 111U));
    encode_batch_frame(wire, &wlen, 0xFFFFFFFCU, 111U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, wire, wlen, 111U));
    TEST_ASSERT_EQUAL_UINT64(1ULL, rx.stats.packets_too_old);
    TEST_ASSERT_EQUAL_UINT32(8U, g_cap.telemetry_calls);

    /* Exact INT32_MIN delta (seq - last_seq == 0x80000000): must not trigger signed-negation UB */
    encode_batch_frame(wire, &wlen, 0x0000003CU + 0x80000000U, 112U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, wire, wlen, 112U));
    TEST_ASSERT_EQUAL_UINT64(2ULL, rx.stats.packets_too_old);
    TEST_ASSERT_EQUAL_UINT32(8U, g_cap.telemetry_calls);

    /* Jump >= 64 resets seen_mask cleanly */
    encode_batch_frame(wire, &wlen, 0x000000AAU, 113U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, wire, wlen, 113U));
    encode_batch_frame(wire, &wlen, 0x00000040U, 113U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, wire, wlen, 113U));
    TEST_ASSERT_EQUAL_UINT64(3ULL, rx.stats.packets_too_old);
    TEST_ASSERT_EQUAL_UINT32(9U, g_cap.telemetry_calls);
}

void test_dgram_max_frag_65535_out_of_order(void) {
    for (uint32_t i = 0U; i < 65535U; ++i) {
        g_big_src[i] = (uint8_t)((i * 73U + 19U) & 0xFFU);
    }

    static uint8_t tx_buf_1472[1472];
    odx_dgram_tx_t tx;
    odx_dgram_tx_cfg_t tx_cfg = {&g_bus.dgram_io_a,
                                 &g_bus.ctx_a,
                                 tx_buf_1472,
                                 (uint16_t)sizeof(tx_buf_1472),
                                 10U,
                                 0xABCDEFF0U,
                                 5000U,
                                 0U,
                                 1472U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_init(&tx, &tx_cfg));

    odx_app_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_telemetry = on_edge_telemetry;

    odx_dgram_rx_t rx;
    odx_dgram_rx_cfg_t rx_cfg = {
        &g_bus.dgram_io_b, &cbs, &g_cap, 10U, 0U, g_reasm_buf, (uint16_t)sizeof(g_reasm_buf), 1472U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_init(&rx, &rx_cfg));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_push_record(&tx, 0x7777U, 1000U, g_big_src, 65535U));

    static uint8_t pkts[46][1472];
    memset(pkts, 0, sizeof(pkts));
    uint16_t lens[46];
    uint16_t count = 0U;
    uint16_t tmp_len = 0U;
    while (odx_mock_dgram_pop(&g_bus.dgram_a_to_b, pkts[count], &tmp_len)) {
        lens[count] = tmp_len;
        count++;
    }
    /* 65535 = 45 * 1432 + 1095 => 46 fragments */
    TEST_ASSERT_EQUAL_UINT16(46U, count);

    /* Deliver odd fragments reversed, then duplicate one, then even fragments forward */
    for (int32_t i = 45; i >= 1; i -= 2) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, pkts[i], lens[i], 1001U));
    }
    TEST_ASSERT_EQUAL_UINT32(0U, g_cap.telemetry_calls);
    for (uint16_t i = 0U; i < 46U; i += 2U) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, pkts[i], lens[i], 1002U));
    }

    TEST_ASSERT_EQUAL_UINT32(1U, g_cap.telemetry_calls);
    TEST_ASSERT_EQUAL_UINT16(0x7777U, g_cap.last_schema);
    TEST_ASSERT_EQUAL_UINT16(65535U, g_cap.last_size);
    TEST_ASSERT_EQUAL_MEMORY(g_big_src, g_cap.last_payload, 65535U);
}

void test_dgram_forged_and_malformed_fragments(void) {
    odx_app_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_telemetry = on_edge_telemetry;

    odx_dgram_rx_t rx;
    odx_dgram_rx_cfg_t rx_cfg = {
        &g_bus.dgram_io_b, &cbs, &g_cap, 10U, 0U, g_reasm_buf, (uint16_t)sizeof(g_reasm_buf), 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_init(&rx, &rx_cfg));

    uint8_t wire[ODX_DEFAULT_FRAME_SIZE];
    uint16_t wlen = 0U;
    uint32_t seq = 1U;

    /* Reject part_total = 64/65 and explicit (part_idx = 63, part_total = 46) forged fragments */
    encode_frag_frame(wire, &wlen, seq++, 0x10U, 1U, 65535U, 63U, 64U, 10U, 100U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_dgram_feed(&rx, wire, wlen, 100U));

    encode_frag_frame(wire, &wlen, seq++, 0x10U, 2U, 65535U, 63U, 65U, 10U, 100U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_dgram_feed(&rx, wire, wlen, 100U));

    encode_frag_frame(wire, &wlen, seq++, 0x10U, 3U, 65535U, 63U, 46U, 10U, 100U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_dgram_feed(&rx, wire, wlen, 100U));

    encode_frag_frame(wire, &wlen, seq++, 0x10U, 4U, 2000U, 2U, 2U, 100U, 100U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_dgram_feed(&rx, wire, wlen, 100U));

    encode_frag_frame(wire, &wlen, seq++, 0x10U, 4U, 0U, 0U, 1U, 10U, 100U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_dgram_feed(&rx, wire, wlen, 100U));

    encode_frag_frame(wire, &wlen, seq++, 0x10U, 5U, 100U, 0U, 1U, 0U, 100U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_dgram_feed(&rx, wire, wlen, 100U));

    /* Conflicting metadata inside active group_id = 10 */
    encode_frag_frame(wire, &wlen, seq++, 0x1001U, 10U, 640U, 0U, 2U, ODX_DGRAM_FRAG_MAX_DATA, 100U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, wire, wlen, 100U));

    /* Same group_id, wrong schema_id */
    encode_frag_frame(wire, &wlen, seq++, 0x1002U, 10U, 640U, 1U, 2U, 168U, 100U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_dgram_feed(&rx, wire, wlen, 100U));
    TEST_ASSERT_EQUAL_UINT64(1ULL, rx.stats.frames_dropped_frag);

    /* Same group_id, wrong total_size (641 still requires 2 parts, fails metadata match) */
    encode_frag_frame(wire, &wlen, seq++, 0x1001U, 10U, 641U, 1U, 2U, 169U, 100U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_dgram_feed(&rx, wire, wlen, 100U));
    TEST_ASSERT_EQUAL_UINT64(2ULL, rx.stats.frames_dropped_frag);

    /* Complete group 10 validly, then send duplicate fragment -> OK but no second telemetry */
    encode_frag_frame(wire, &wlen, seq++, 0x1001U, 10U, 640U, 1U, 2U, 168U, 100U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, wire, wlen, 100U));
    TEST_ASSERT_EQUAL_UINT32(1U, g_cap.telemetry_calls);

    encode_frag_frame(wire, &wlen, seq++, 0x1001U, 10U, 640U, 1U, 2U, 168U, 100U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, wire, wlen, 100U));
    TEST_ASSERT_EQUAL_UINT32(1U, g_cap.telemetry_calls);

    /* Start incomplete group 11, interrupt with group 12 => interrupted group counted in
     * dropped_frag */
    encode_frag_frame(wire, &wlen, seq++, 0x1001U, 11U, 640U, 0U, 2U, ODX_DGRAM_FRAG_MAX_DATA, 100U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, wire, wlen, 100U));
    encode_frag_frame(wire, &wlen, seq++, 0x1001U, 12U, 640U, 0U, 2U, ODX_DGRAM_FRAG_MAX_DATA, 100U, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, wire, wlen, 100U));
    TEST_ASSERT_EQUAL_UINT64(3ULL, rx.stats.frames_dropped_frag);
}

#pragma pack(push, 1)
typedef struct {
    uint16_t id;
    float f32;
    double f64;
} typed_tel_t;
#pragma pack(pop)

void test_dgram_tx_flush_wrap_and_push_struct(void) {
    g_bus.now_ms = 0xFFFFFFF5U;
    odx_dgram_tx_t tx;
    odx_dgram_tx_cfg_t tx_cfg = {
        &g_bus.dgram_io_a, &g_bus.ctx_a, g_tx_buf, (uint16_t)sizeof(g_tx_buf), 10U, 0x11223344U, 0U, 20U, 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_init(&tx, &tx_cfg));

    static const odx_field_desc_t fields[3] = {
        ODX_FIELD(typed_tel_t, id, 1U, ODX_FIELD_U16),
        ODX_FIELD(typed_tel_t, f32, 2U, ODX_FIELD_F32),
        ODX_FIELD(typed_tel_t, f64, 3U, ODX_FIELD_F64),
    };
    odx_schema_desc_t schema;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, ODX_SCHEMA_INIT_FOR(&schema, typed_tel_t, fields));

    typed_tel_t sample = {42U, 1.5F, -2.25};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, ODX_DGRAM_PUSH_TYPED(&tx, 0xFFFFFFF5U, &schema, &sample));
    TEST_ASSERT_EQUAL_UINT16(1U, tx.pending_rec_count);

    /* Wrap through UINT32_MAX: elapsed 19ms -> pending, elapsed 20ms -> flushed */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_poll(&tx, 0x00000008U));
    TEST_ASSERT_EQUAL_UINT16(1U, tx.pending_rec_count);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_poll(&tx, 0x00000009U));
    TEST_ASSERT_EQUAL_UINT16(0U, tx.pending_rec_count);

    /* Error paths of odx_dgram_tx_push_struct */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_tx_push_struct(NULL, 1U, &schema, &sample, sizeof(sample)));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_tx_push_struct(&tx, 1U, NULL, &sample, sizeof(sample)));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_tx_push_struct(&tx, 1U, &schema, NULL, sizeof(sample)));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH,
                            odx_dgram_tx_push_struct(&tx, 1U, &schema, &sample, sizeof(sample) - 1U));

    odx_schema_desc_t zero_id = schema;
    zero_id.schema_id = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID,
                            odx_dgram_tx_push_struct(&tx, 1U, &zero_id, &sample, sizeof(sample)));

    odx_schema_desc_t empty_s = schema;
    empty_s.field_count = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID,
                            odx_dgram_tx_push_struct(&tx, 1U, &empty_s, &sample, sizeof(sample)));

    odx_field_desc_t gap_fields[2] = {
        {1U, ODX_FIELD_U8, 0U, 0U, 1U, "a"},
        {2U, ODX_FIELD_U32, 0U, 2U, 4U, "b"},
    };
    odx_schema_desc_t gap_schema = {9U, 6U, 2U, gap_fields};
    uint8_t raw6[6] = {0U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, odx_dgram_tx_push_struct(&tx, 1U, &gap_schema, raw6, sizeof(raw6)));
    odx_field_desc_t short_fields[1] = {{1U, ODX_FIELD_U8, 0U, 0U, 1U, "a"}};
    odx_schema_desc_t pad_tail_schema = {9U, 4U, 1U, short_fields};
    uint8_t raw4[4] = {0U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID,
                            odx_dgram_tx_push_struct(&tx, 1U, &pad_tail_schema, raw4, sizeof(raw4)));

    uint32_t q32 = 0x7FC00000U;
    uint64_t q64 = 0x7FF0000000000000ULL;
    typed_tel_t bad_f32 = sample;
    memcpy(&bad_f32.f32, &q32, 4U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, ODX_DGRAM_PUSH_TYPED(&tx, 2U, &schema, &bad_f32));
    typed_tel_t bad_f64 = sample;
    memcpy(&bad_f64.f64, &q64, 8U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, ODX_DGRAM_PUSH_TYPED(&tx, 2U, &schema, &bad_f64));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_dgram_tick_ttl_and_watchdog_wraparound);
    RUN_TEST(test_dgram_seq_window_wraparound_and_int32_min);
    RUN_TEST(test_dgram_max_frag_65535_out_of_order);
    RUN_TEST(test_dgram_forged_and_malformed_fragments);
    RUN_TEST(test_dgram_tx_flush_wrap_and_push_struct);
    return UNITY_END();
}
