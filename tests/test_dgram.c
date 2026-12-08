/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/ordatrix.h"
#include "mock_io.h"
#include "unity.h"

#include <string.h>

typedef struct {
    uint64_t telemetry_calls;
    uint64_t bytes_received;
    uint32_t last_tick_ms;
    uint16_t last_schema_id;
    uint16_t last_rec_sz;
    uint32_t last_checksum;
    uint32_t reboot_calls;
    uint32_t last_old_boot;
    uint32_t last_new_boot;
    uint32_t error_calls;
    odx_status_t last_err;
    uint8_t last_record[8192];
} dgram_test_sink_t;

static odx_mock_bus_t g_bus;
static dgram_test_sink_t g_sink;

void setUp(void) {
    odx_mock_bus_init(&g_bus, false);
    memset(&g_sink, 0, sizeof(g_sink));
}

void tearDown(void) {}

static void sink_on_telemetry(void *app_ctx, const odx_hdr_t *hdr, const uint8_t *rec, uint16_t rec_sz) {
    dgram_test_sink_t *sink = (dgram_test_sink_t *)app_ctx;
    sink->telemetry_calls++;
    sink->bytes_received += rec_sz;
    sink->last_tick_ms = hdr->tick_ms;
    sink->last_schema_id = hdr->schema_or_cmd;
    sink->last_rec_sz = rec_sz;
    sink->last_checksum = odx_crc32c(rec, rec_sz);
    if (rec_sz <= sizeof(sink->last_record)) { memcpy(sink->last_record, rec, rec_sz); }
}

static void sink_on_reboot(void *app_ctx, uint16_t node_id, uint32_t old_boot_id, uint32_t new_boot_id) {
    (void)node_id;
    dgram_test_sink_t *sink = (dgram_test_sink_t *)app_ctx;
    sink->reboot_calls++;
    sink->last_old_boot = old_boot_id;
    sink->last_new_boot = new_boot_id;
}

static void sink_on_error(void *app_ctx, odx_status_t err, const odx_hdr_t *hdr) {
    (void)hdr;
    dgram_test_sink_t *sink = (dgram_test_sink_t *)app_ctx;
    sink->error_calls++;
    sink->last_err = err;
}

static odx_app_callbacks_t make_sink_callbacks(void) {
    odx_app_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_telemetry = sink_on_telemetry;
    cbs.on_peer_reboot = sink_on_reboot;
    cbs.on_comm_error = sink_on_error;
    return cbs;
}

static void test_dgram_init_validation_and_batch_packing(void) {
    uint8_t tx_buf[ODX_DEFAULT_FRAME_SIZE];
    odx_dgram_tx_t tx;

    odx_dgram_tx_cfg_t cfg = {0};
    cfg.io = &g_bus.dgram_io_a;
    cfg.io_ctx = &g_bus.ctx_a;
    cfg.tx_buf = tx_buf;
    cfg.tx_buf_cap = ODX_DEFAULT_FRAME_SIZE;
    cfg.node_id = 7U;
    cfg.boot_id = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_BOOT_ID, odx_dgram_tx_init(&tx, &cfg));

    cfg.boot_id = 0x11223344U;
    cfg.node_id = ODX_NODE_ID_ANY;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_NODE_ID, odx_dgram_tx_init(&tx, &cfg));

    cfg.node_id = 7U;
    cfg.tx_buf_cap = ODX_DEFAULT_FRAME_SIZE - 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_dgram_tx_init(&tx, &cfg));

    cfg.tx_buf_cap = ODX_DEFAULT_FRAME_SIZE;
    cfg.ttl_ms = 500U;
    cfg.flush_interval_ms = 20U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_init(&tx, &cfg));

    uint8_t rec[100];
    for (uint16_t i = 0U; i < 7U; ++i) {
        memset(rec, (int)(i + 1U), sizeof(rec));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_push_record(&tx, 10U, 1000U + i, rec, (uint16_t)sizeof(rec)));
    }
    TEST_ASSERT_EQUAL_UINT64(1ULL, (uint64_t)g_bus.dgram_a_to_b.count);
    odx_mock_bus_advance_ms(&g_bus, 25U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_poll(&tx, g_bus.now_ms));
    TEST_ASSERT_EQUAL_UINT64(2ULL, (uint64_t)g_bus.dgram_a_to_b.count);

    odx_app_callbacks_t cbs = make_sink_callbacks();
    odx_dgram_rx_t rx;
    odx_dgram_rx_cfg_t rx_cfg = {0};
    rx_cfg.io = &g_bus.dgram_io_b;
    rx_cfg.callbacks = &cbs;
    rx_cfg.app_ctx = &g_sink;
    rx_cfg.expected_node_id = 7U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_init(&rx, &rx_cfg));

    uint8_t dgram[ODX_DEFAULT_FRAME_SIZE];
    uint16_t dlen = 0U;
    while (odx_mock_dgram_pop(&g_bus.dgram_a_to_b, dgram, &dlen)) {
        TEST_ASSERT_TRUE(dlen <= ODX_DEFAULT_FRAME_SIZE);
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, dgram, dlen, 1050U));
    }
    TEST_ASSERT_EQUAL_UINT64(7ULL, g_sink.telemetry_calls);
    TEST_ASSERT_EQUAL_UINT32(1006U, g_sink.last_tick_ms);
    TEST_ASSERT_EQUAL_UINT16(10U, g_sink.last_schema_id);
    TEST_ASSERT_EQUAL_UINT16(100U, g_sink.last_rec_sz);
}

static void test_dgram_fragmentation_and_ooo_reassembly(void) {
    uint8_t tx_buf[ODX_DEFAULT_FRAME_SIZE];
    uint8_t reasm_buf[8192];

    odx_dgram_stream_t node;
    odx_dgram_stream_t host;
    odx_app_callbacks_t cbs = make_sink_callbacks();

    odx_dgram_tx_cfg_t tx_cfg = {0};
    tx_cfg.io = &g_bus.dgram_io_a;
    tx_cfg.io_ctx = &g_bus.ctx_a;
    tx_cfg.tx_buf = tx_buf;
    tx_cfg.tx_buf_cap = sizeof(tx_buf);
    tx_cfg.node_id = 12U;
    tx_cfg.boot_id = 0x55667788U;
    tx_cfg.ttl_ms = 500U;

    odx_dgram_rx_cfg_t rx_cfg = {0};
    rx_cfg.io = &g_bus.dgram_io_b;
    rx_cfg.callbacks = &cbs;
    rx_cfg.app_ctx = &g_sink;
    rx_cfg.expected_node_id = 12U;
    rx_cfg.reasm_buf = reasm_buf;
    rx_cfg.reasm_buf_cap = (uint16_t)sizeof(reasm_buf);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_stream_init(&node, &tx_cfg, &rx_cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_init(&host.rx, &rx_cfg));

    uint8_t big_rec[1800];
    for (size_t i = 0U; i < sizeof(big_rec); ++i) {
        big_rec[i] = (uint8_t)((i * 13U + 5U) & 0xFFU);
    }
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_push_record(&node.tx, 99U, 2000U, big_rec, (uint16_t)sizeof(big_rec)));
    TEST_ASSERT_EQUAL_UINT64(4ULL, (uint64_t)g_bus.dgram_a_to_b.count);

    uint8_t frags[4][ODX_DEFAULT_FRAME_SIZE];
    uint16_t flens[4];
    for (size_t i = 0U; i < 4U; ++i) {
        TEST_ASSERT_TRUE(odx_mock_dgram_pop(&g_bus.dgram_a_to_b, frags[i], &flens[i]));
    }

    static const size_t order[4] = {3U, 1U, 0U, 2U};
    for (size_t i = 0U; i < 4U; ++i) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&host.rx, frags[order[i]], flens[order[i]], 2100U));
    }
    TEST_ASSERT_EQUAL_UINT64(1ULL, g_sink.telemetry_calls);
    TEST_ASSERT_EQUAL_UINT16(1800U, g_sink.last_rec_sz);
    TEST_ASSERT_EQUAL_HEX32(odx_crc32c(big_rec, sizeof(big_rec)), g_sink.last_checksum);
    TEST_ASSERT_EQUAL_UINT64(0ULL, odx_dgram_rx_stats(&host.rx)->packets_lost);

    rx_cfg.reasm_buf_cap = 1500U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_init(&host.rx, &rx_cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_dgram_feed(&host.rx, frags[0], flens[0], 2100U));
    TEST_ASSERT_EQUAL_UINT64(1ULL, odx_dgram_rx_stats(&host.rx)->frames_dropped_frag);
}

static void test_dgram_reboot_node_filter_ttl_and_watchdog(void) {
    uint8_t tx_buf[ODX_DEFAULT_FRAME_SIZE];
    uint8_t payload_rec[16] = {1U, 2U, 3U};
    odx_app_callbacks_t cbs = make_sink_callbacks();

    odx_dgram_tx_t tx;
    odx_dgram_tx_cfg_t tx_cfg = {0};
    tx_cfg.io = &g_bus.dgram_io_a;
    tx_cfg.io_ctx = &g_bus.ctx_a;
    tx_cfg.tx_buf = tx_buf;
    tx_cfg.tx_buf_cap = sizeof(tx_buf);
    tx_cfg.node_id = 42U;
    tx_cfg.boot_id = 100U;
    tx_cfg.ttl_ms = 50U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_init(&tx, &tx_cfg));

    odx_dgram_rx_t rx;
    odx_dgram_rx_cfg_t rx_cfg = {0};
    rx_cfg.io = &g_bus.dgram_io_b;
    rx_cfg.callbacks = &cbs;
    rx_cfg.app_ctx = &g_sink;
    rx_cfg.expected_node_id = 42U;
    rx_cfg.watchdog_timeout_ms = 200U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_init(&rx, &rx_cfg));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_push_record(&tx, 1U, 1000U, payload_rec, 16U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_flush(&tx));
    uint8_t dgram[ODX_DEFAULT_FRAME_SIZE];
    uint16_t dlen = 0U;
    TEST_ASSERT_TRUE(odx_mock_dgram_pop(&g_bus.dgram_a_to_b, dgram, &dlen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, dgram, dlen, 1020U));
    TEST_ASSERT_EQUAL_UINT64(1ULL, g_sink.telemetry_calls);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_push_record(&tx, 1U, 1050U, payload_rec, 16U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_flush(&tx));
    TEST_ASSERT_TRUE(odx_mock_dgram_pop(&g_bus.dgram_a_to_b, dgram, &dlen));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_STALE, odx_dgram_feed(&rx, dgram, dlen, 1130U));
    TEST_ASSERT_EQUAL_UINT64(1ULL, odx_dgram_rx_stats(&rx)->frames_stale);
    TEST_ASSERT_EQUAL_UINT64(1ULL, g_sink.telemetry_calls);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_poll(&rx, 1300U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_dgram_rx_poll(&rx, 1350U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_poll(&rx, 1600U));
    TEST_ASSERT_EQUAL_UINT64(1ULL, odx_dgram_rx_stats(&rx)->watchdog_timeouts);

    tx_cfg.boot_id = 101U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_init(&tx, &tx_cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_push_record(&tx, 1U, 0U, payload_rec, 16U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_flush(&tx));
    TEST_ASSERT_TRUE(odx_mock_dgram_pop(&g_bus.dgram_a_to_b, dgram, &dlen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, dgram, dlen, 1650U));
    TEST_ASSERT_EQUAL_UINT32(1U, g_sink.reboot_calls);
    TEST_ASSERT_EQUAL_UINT32(100U, g_sink.last_old_boot);
    TEST_ASSERT_EQUAL_UINT32(101U, g_sink.last_new_boot);
    TEST_ASSERT_EQUAL_UINT64(1ULL, odx_dgram_rx_stats(&rx)->peer_reboots);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_push_record(&tx, 1U, 10U, payload_rec, 16U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_flush(&tx));
    TEST_ASSERT_TRUE(odx_mock_dgram_pop(&g_bus.dgram_a_to_b, dgram, &dlen));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_STALE, odx_dgram_feed(&rx, dgram, dlen, 1750U));
    TEST_ASSERT_EQUAL_UINT64(2ULL, odx_dgram_rx_stats(&rx)->frames_stale);

    tx_cfg.node_id = 99U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_init(&tx, &tx_cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_push_record(&tx, 1U, 10U, payload_rec, 16U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_flush(&tx));
    TEST_ASSERT_TRUE(odx_mock_dgram_pop(&g_bus.dgram_a_to_b, dgram, &dlen));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_NODE_ID, odx_dgram_feed(&rx, dgram, dlen, 1660U));
    TEST_ASSERT_EQUAL_UINT64(1ULL, odx_dgram_rx_stats(&rx)->frames_bad_node);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_NODE_ID, g_sink.last_err);
}

static void test_dgram_100k_noisy_channel_stress(void) {
    uint8_t tx_buf[1472];
    odx_app_callbacks_t cbs = make_sink_callbacks();

    odx_dgram_tx_t tx;
    odx_dgram_tx_cfg_t tx_cfg = {0};
    tx_cfg.io = &g_bus.dgram_io_a;
    tx_cfg.io_ctx = &g_bus.ctx_a;
    tx_cfg.tx_buf = tx_buf;
    tx_cfg.tx_buf_cap = sizeof(tx_buf);
    tx_cfg.node_id = 5U;
    tx_cfg.boot_id = 0xDEADBEEFU;
    tx_cfg.max_frame_size = 1472U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_init(&tx, &tx_cfg));

    odx_dgram_rx_t rx;
    odx_dgram_rx_cfg_t rx_cfg = {0};
    rx_cfg.io = &g_bus.dgram_io_b;
    rx_cfg.callbacks = &cbs;
    rx_cfg.app_ctx = &g_sink;
    rx_cfg.expected_node_id = 5U;
    rx_cfg.max_frame_size = 1472U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_init(&rx, &rx_cfg));

    uint64_t expected_lost = 0ULL;
    uint64_t expected_corrupted = 0ULL;
    uint64_t expected_dups = 0ULL;
    uint64_t expected_reorders = 0ULL;
    uint64_t expected_records_ok = 0ULL;

    uint8_t hold_pkt[1472];
    uint16_t hold_len = 0U;
    uint16_t hold_recs = 0U;
    bool holding = false;
    uint8_t hold_countdown = 0U;

    uint64_t total_records = 0ULL;
    uint32_t pkt_idx = 0U;

    while (total_records < 100000ULL) {
        uint16_t rec_sz = (uint16_t)(8U + ((pkt_idx % 7U) * 16U));
        uint8_t rec[128];
        memset(rec, (int)(pkt_idx & 0xFFU), rec_sz);

        uint16_t batch_recs = (uint16_t)(4U + (pkt_idx % 6U));
        if (total_records + batch_recs > 100000ULL) { batch_recs = (uint16_t)(100000ULL - total_records); }
        for (uint16_t r = 0U; r < batch_recs; ++r) {
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_push_record(&tx, 1U, pkt_idx, rec, rec_sz));
        }
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_flush(&tx));
        total_records += batch_recs;

        uint8_t dgram[1472];
        uint16_t dlen = 0U;
        TEST_ASSERT_TRUE(odx_mock_dgram_pop(&g_bus.dgram_a_to_b, dgram, &dlen));

        uint32_t mod = pkt_idx % 20U;
        if (mod == 3U) {
            dgram[ODX_HDR_SIZE + 2U] ^= 0x20U;
            TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_CRC, odx_dgram_feed(&rx, dgram, dlen, pkt_idx));
            expected_corrupted++;
            expected_lost++;
        } else if ((mod == 7U) && (total_records < 99900ULL)) {
            expected_lost++;
        } else if (!holding && (mod == 11U) && (total_records < 99900ULL)) {
            memcpy(hold_pkt, dgram, dlen);
            hold_len = dlen;
            hold_recs = batch_recs;
            holding = true;
            hold_countdown = 2U;
        } else {
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, dgram, dlen, pkt_idx));
            expected_records_ok += batch_recs;

            if (mod == 15U) {
                TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, dgram, dlen, pkt_idx));
                expected_dups++;
            }
        }

        if (holding) {
            if (hold_countdown == 0U) {
                TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx, hold_pkt, hold_len, pkt_idx));
                expected_reorders++;
                expected_records_ok += hold_recs;
                holding = false;
            } else {
                hold_countdown--;
            }
        }
        pkt_idx++;
    }

    TEST_ASSERT_FALSE(holding);
    const odx_dgram_rx_stats_t *st = odx_dgram_rx_stats(&rx);
    TEST_ASSERT_EQUAL_UINT64(expected_corrupted, st->frames_bad_crc);
    TEST_ASSERT_EQUAL_UINT64(expected_lost, st->packets_lost);
    TEST_ASSERT_EQUAL_UINT64(expected_dups, st->packets_duplicated);
    TEST_ASSERT_EQUAL_UINT64(expected_reorders, st->packets_reordered);
    TEST_ASSERT_EQUAL_UINT64(expected_records_ok, st->records_ok);
    TEST_ASSERT_EQUAL_UINT64(expected_records_ok, g_sink.telemetry_calls);
    TEST_ASSERT_EQUAL_UINT64(100000ULL, tx.records_sent);

    /* odx_dgram_tx_init(&tx, NULL) + tx_poll when pending > 0 with flush_interval=0 & elapsed <
     * flush_interval */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_tx_init(&tx, NULL));
    odx_dgram_tx_cfg_t tx_poll_cfg = {
        &g_bus.dgram_io_a, &g_bus.ctx_a, tx_buf, sizeof(tx_buf), 7U, 0x12345678U, 0U, 0U, 0U};
    uint8_t s8[8] = {0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_init(&tx, &tx_poll_cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_push_record(&tx, 1U, 10U, s8, 8U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_poll(&tx, 50U));
    TEST_ASSERT_EQUAL_UINT16(1U, tx.pending_rec_count);
    tx.cfg.flush_interval_ms = 20U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_poll(&tx, 15U));
    TEST_ASSERT_EQUAL_UINT16(1U, tx.pending_rec_count);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_poll(&tx, 25U));
    TEST_ASSERT_EQUAL_UINT16(0U, tx.pending_rec_count);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_dgram_init_validation_and_batch_packing);
    RUN_TEST(test_dgram_fragmentation_and_ooo_reassembly);
    RUN_TEST(test_dgram_reboot_node_filter_ttl_and_watchdog);
    RUN_TEST(test_dgram_100k_noisy_channel_stress);
    return UNITY_END();
}
