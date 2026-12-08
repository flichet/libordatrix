/* SPDX-License-Identifier: Apache-2.0 */
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "mock_io.h"
#include "unity.h"
#define ID_S_SILENT 1U
#define ID_S_LOCKED 2U
#define ID_S_CRIT 3U
#define ID_S_RX 4U
#define ID_BUF 10U
#define ID_SHORT_BUF 11U
#define ID_BLOB 12U
#define ID_CMD 20U

void setUp(void) {}

void tearDown(void) {}

static odx_mock_bus_t g_bus;

static odx_link_t g_node;

static odx_link_t g_host;

static uint8_t g_n_dtx[ODX_MAX_FRAME_SIZE];

static uint8_t g_h_dtx[ODX_MAX_FRAME_SIZE];

static uint8_t g_n_prx[2U * ODX_MAX_FRAME_SIZE];

static uint8_t g_n_ptx[ODX_MAX_FRAME_SIZE];

static uint8_t g_h_prx[2U * ODX_MAX_FRAME_SIZE];

static uint8_t g_h_ptx[ODX_MAX_FRAME_SIZE];

static odx_link_entry_t g_n_ent[16];

static odx_link_entry_t g_h_ent[16];

static odx_link_rx_sample_t g_n_rxc[8];

static odx_link_rx_sample_t g_h_rxc[8];

static uint8_t g_tx_big[64U * 1024U];

static uint8_t g_rx_big[64U * 1024U];

static uint8_t g_rx_short[64];

typedef struct {
    bool hello_done;
    odx_status_t hello_st;
    odx_link_hello_info_t hello_info;
    bool cmd_done;
    odx_cmd_result_t cmd_res;
    int64_t cmd_exec_arg;
    uint32_t cmd_exec_cnt;
    bool buf_done;
    odx_cmd_result_t buf_res;
    bool short_done;
    odx_cmd_result_t short_res;
    bool ready_called;
    size_t ready_len;
    odx_status_t ready_st;
    bool short_ready;
    size_t short_ready_len;
    uint32_t sink_crc;
    uint32_t sink_bytes;
    bool sink_committed;
    uint32_t sink_commit_size;
    uint32_t sink_commit_crc;
    bool sink_bad_byte;
    uint32_t presc_done_cnt;
    odx_cmd_result_t presc_res;
    uint16_t browse_cnt;
    uint32_t browse_min_period;
    bool browse_done;
    uint32_t rx_stream_cnt[8];
} s1_state_t;

static s1_state_t g_st;

static odx_status_t on_cmd_cb(void *ctx, int64_t arg) {
    (void)ctx;
    g_st.cmd_exec_arg = arg;
    g_st.cmd_exec_cnt++;
    return ODX_OK;
}

static void on_cmd_done_cb(void *ctx, const odx_cmd_result_t *res) {
    (void)ctx;
    g_st.cmd_done = true;
    g_st.cmd_res = *res;
}

static void on_buf_tx_done(void *ctx, const odx_cmd_result_t *res) {
    (void)ctx;
    g_st.buf_done = true;
    g_st.buf_res = *res;
}

static void on_short_tx_done(void *ctx, const odx_cmd_result_t *res) {
    (void)ctx;
    g_st.short_done = true;
    g_st.short_res = *res;
}

static void on_presc_done(void *ctx, const odx_cmd_result_t *res) {
    (void)ctx;
    g_st.presc_done_cnt++;
    g_st.presc_res = *res;
}

static void on_buf_rx_ready(void *ctx, uint16_t entry_id, const uint8_t *data, size_t len, odx_status_t st) {
    (void)ctx;
    (void)data;
    if (entry_id == ID_BUF) {
        g_st.ready_called = true;
        g_st.ready_len = len;
        g_st.ready_st = st;
    } else if (entry_id == ID_SHORT_BUF) {
        g_st.short_ready = true;
        g_st.short_ready_len = len;
    }
}

static uint8_t synth_byte(uint32_t idx) { return (uint8_t)(((idx * 73U) + (idx >> 9U)) & 0xFFU); }

static int32_t on_reader_2mb(void *ctx, uint32_t offset, uint8_t *dst, uint16_t len) {
    (void)ctx;
    for (uint16_t i = 0U; i < len; ++i) {
        dst[i] = synth_byte(offset + (uint32_t)i);
    }
    return (int32_t)len;
}

static odx_status_t on_sink_chunk(void *ctx, uint16_t entry_id, uint32_t offset, const uint8_t *data, uint16_t len) {
    (void)ctx;
    (void)entry_id;
    for (uint16_t i = 0U; i < len; ++i) {
        if (data[i] != synth_byte(offset + (uint32_t)i)) {
            g_st.sink_bad_byte = true;
            return ODX_ERR_BLOB_CRC;
        }
    }
    g_st.sink_crc = odx_crc32c_update(g_st.sink_crc, data, len);
    g_st.sink_bytes += (uint32_t)len;
    return ODX_OK;
}

static odx_status_t on_sink_commit(void *ctx, uint16_t entry_id, uint32_t total_size, uint32_t crc32c) {
    (void)ctx;
    (void)entry_id;
    g_st.sink_committed = true;
    g_st.sink_commit_size = total_size;
    g_st.sink_commit_crc = crc32c;
    return ODX_OK;
}

static void on_browse_item_cb(void *ctx, const odx_link_remote_item_t *it) {
    (void)ctx;
    g_st.browse_cnt++;
    if (it->id == ID_S_SILENT) { g_st.browse_min_period = it->min_period_ms; }
}

static void on_browse_done_cb(void *ctx, odx_status_t st, uint16_t total, uint16_t next) {
    (void)ctx;
    (void)total;
    (void)next;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, st);
    g_st.browse_done = true;
}

static void on_stream_rx_cb(void *ctx, uint16_t stream_id, uint32_t tick_ms, const odx_link_val_t *val) {
    (void)ctx;
    (void)tick_ms;
    (void)val;
    if (stream_id < 8U) { g_st.rx_stream_cnt[stream_id]++; }
}

static const odx_link_callbacks_t k_cbs = {NULL, NULL, on_stream_rx_cb, NULL, NULL, NULL, NULL};

static void setup_pair(uint16_t n_dmtu, uint16_t n_pmtu, odx_crc_profile_t n_crc, bool n_strict, uint16_t h_dmtu,
                       uint16_t h_pmtu, odx_crc_profile_t h_crc, bool h_strict) {
    memset(&g_st, 0, sizeof(g_st));
    odx_mock_bus_init(&g_bus, false);
    odx_link_cfg_t nc;
    odx_link_cfg_init(&nc, 1U, 0x10101010U);
    nc.transport = &g_bus.transport_a;
    nc.transport_ctx = &g_bus.ctx_a;
    nc.dgram_tx_buf = g_n_dtx;
    nc.dgram_tx_buf_cap = sizeof(g_n_dtx);
    nc.pipe_rx_buf = g_n_prx;
    nc.pipe_rx_buf_cap = sizeof(g_n_prx);
    nc.pipe_tx_buf = g_n_ptx;
    nc.pipe_tx_buf_cap = sizeof(g_n_ptx);
    nc.entries = g_n_ent;
    nc.entries_cap = 16U;
    nc.rx_cache = g_n_rxc;
    nc.rx_cache_cap = 8U;
    nc.callbacks = &k_cbs;
    nc.expected_node_id = 2U;
    nc.dgram_max_frame = n_dmtu;
    nc.pipe_max_frame = n_pmtu;
    nc.crc_profile = n_crc;
    nc.strict_hd6 = n_strict;
    nc.dgram_watchdog_timeout_ms = 500U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_node, &nc));

    odx_link_cfg_t hc;
    odx_link_cfg_init(&hc, 2U, 0x20202020U);
    hc.transport = &g_bus.transport_b;
    hc.transport_ctx = &g_bus.ctx_b;
    hc.dgram_tx_buf = g_h_dtx;
    hc.dgram_tx_buf_cap = sizeof(g_h_dtx);
    hc.pipe_rx_buf = g_h_prx;
    hc.pipe_rx_buf_cap = sizeof(g_h_prx);
    hc.pipe_tx_buf = g_h_ptx;
    hc.pipe_tx_buf_cap = sizeof(g_h_ptx);
    hc.entries = g_h_ent;
    hc.entries_cap = 16U;
    hc.rx_cache = g_h_rxc;
    hc.rx_cache_cap = 8U;
    hc.callbacks = &k_cbs;
    hc.expected_node_id = 1U;
    hc.dgram_max_frame = h_dmtu;
    hc.pipe_max_frame = h_pmtu;
    hc.crc_profile = h_crc;
    hc.strict_hd6 = h_strict;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_host, &hc));
}

static void pump_steps(uint32_t steps, uint32_t step_ms) {
    for (uint32_t i = 0U; i < steps; ++i) {
        odx_mock_bus_advance_ms(&g_bus, step_ms);
        (void)odx_link_poll(&g_node, g_bus.now_ms);
        (void)odx_link_poll(&g_host, g_bus.now_ms);
    }
}

void test_arbitrary_buf_short_long_preempt_2mb_and_oversize(void) {
    setup_pair(1024U, 1024U, ODX_CRC32C, false, 1024U, 1024U, ODX_CRC32C, false);
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_buf_bind(&g_node, ID_BUF, "big", g_rx_big, sizeof(g_rx_big), ODX_RW, on_buf_rx_ready, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_buf_bind(&g_node, ID_SHORT_BUF, "short", g_rx_short, sizeof(g_rx_short), ODX_RW,
                                                 on_buf_rx_ready, NULL));
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_blob_bind_sink(&g_node, ID_BLOB, "sink2m", ODX_RW, on_sink_chunk, on_sink_commit, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&g_node, ID_CMD, "urgent", on_cmd_cb, NULL, ODX_RW));

    /* Short fast-path */
    const uint8_t s4[4] = {0x11U, 0x22U, 0x33U, 0x44U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&g_host, ID_SHORT_BUF, s4, 4U, ODX_QOS_BULK, on_short_tx_done, NULL));
    pump_steps(6U, 1U);
    TEST_ASSERT_TRUE(g_st.short_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_st.short_res.status);
    TEST_ASSERT_TRUE(g_st.short_ready);
    TEST_ASSERT_EQUAL_UINT64(4U, g_st.short_ready_len);
    TEST_ASSERT_EQUAL_MEMORY(s4, g_rx_short, 4U);

    /* Start 64 KB long transfer and preempt mid-flight with urgent cmd + short buf + busy check */
    for (size_t i = 0U; i < sizeof(g_tx_big); ++i) {
        g_tx_big[i] = (uint8_t)((i * 19U + 3U) & 0xFFU);
    }
    g_st.short_done = false;
    g_st.short_ready = false;
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_send_buf(&g_host, ID_BUF, g_tx_big, sizeof(g_tx_big), ODX_QOS_BULK, on_buf_tx_done, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUSY,
                            odx_send_buf(&g_host, ID_BUF, g_tx_big, sizeof(g_tx_big), ODX_QOS_BULK, NULL, NULL));
    pump_steps(3U, 1U);
    TEST_ASSERT_TRUE(g_host.tx_xfer.active);

    const uint8_t s16[16] = {9U, 8U, 7U, 6U, 5U, 4U, 3U, 2U, 1U, 0U, 10U, 11U, 12U, 13U, 14U, 15U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_send(&g_host, ID_CMD, 777, false, 1000U, on_cmd_done_cb, NULL));
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_send_buf(&g_host, ID_SHORT_BUF, s16, sizeof(s16), ODX_QOS_BULK, on_short_tx_done, NULL));
    pump_steps(6U, 1U);
    TEST_ASSERT_TRUE(g_st.cmd_done);
    TEST_ASSERT_EQUAL_INT64(777, g_st.cmd_exec_arg);
    TEST_ASSERT_TRUE(g_st.short_done);
    TEST_ASSERT_EQUAL_UINT64(16U, g_st.short_ready_len);
    TEST_ASSERT_TRUE(g_host.tx_xfer.active);

    pump_steps(200U, 1U);
    TEST_ASSERT_TRUE(g_st.buf_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_st.buf_res.status);
    TEST_ASSERT_TRUE(g_st.ready_called);
    TEST_ASSERT_EQUAL_UINT64(sizeof(g_tx_big), g_st.ready_len);
    TEST_ASSERT_EQUAL_MEMORY(g_tx_big, g_rx_big, sizeof(g_tx_big));

    /* Oversize immediate NACK on FIRST */
    g_st.buf_done = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf_reader(&g_host, ID_BUF, sizeof(g_rx_big) + 1U, on_reader_2mb, NULL,
                                                        ODX_QOS_BULK, on_buf_tx_done, NULL));
    pump_steps(6U, 1U);
    TEST_ASSERT_TRUE(g_st.buf_done);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TOO_LARGE, g_st.buf_res.status);
    TEST_ASSERT_EQUAL_UINT16(ODX_NACK_TOO_LARGE, g_st.buf_res.nack_reason);

    /* 2 MB zero-RAM streaming reader -> sink at 4096 MTU */
    setup_pair(4096U, 4096U, ODX_CRC32C, false, 4096U, 4096U, ODX_CRC32C, false);
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_blob_bind_sink(&g_node, ID_BLOB, "sink2m", ODX_RW, on_sink_chunk, on_sink_commit, NULL, NULL));
    g_st.sink_crc = odx_crc32c_init();
    uint32_t size_2mb = 2U * 1024U * 1024U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf_reader(&g_host, ID_BLOB, size_2mb, on_reader_2mb, NULL, ODX_QOS_BULK,
                                                        on_buf_tx_done, NULL));
    pump_steps(1200U, 1U);
    TEST_ASSERT_TRUE(g_st.buf_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_st.buf_res.status);
    TEST_ASSERT_FALSE(g_st.sink_bad_byte);
    TEST_ASSERT_TRUE(g_st.sink_committed);
    TEST_ASSERT_EQUAL_UINT32(size_2mb, g_st.sink_bytes);
    TEST_ASSERT_EQUAL_HEX32(odx_crc32c_finalize(g_st.sink_crc), g_st.sink_commit_crc);
}

void test_prescaler_deadband_throttle_cb_and_next_wait(void) {
    setup_pair(512U, 512U, ODX_CRC32C, false, 512U, 512U, ODX_CRC32C, false);
    float v_sil = 10.0F;
    int32_t v_lock = 42;
    uint32_t v_crit = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_ex_f32(&g_node, ID_S_SILENT, "sil", &v_sil, 0U, 20U, ODX_RW));
    TEST_ASSERT_EQUAL_UINT32(ODX_WAIT_FOREVER, odx_link_next_wait(&g_node, 0U));

    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_link_stream_bind_ex_i32(&g_node, ID_S_LOCKED, "lock", &v_lock, 50U, 50U, ODX_RO));
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_link_stream_bind_ex_u32(&g_node, ID_S_CRIT, "crit", &v_crit, 20U, 20U, ODX_RW | ODX_LINK_CRITICAL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_buf_bind(&g_node, ID_BUF, "b", g_rx_short, sizeof(g_rx_short), ODX_RW, NULL, NULL));

    /* Idle check: ID_S_SILENT is 0 -> 0 samples; only CRIT and LOCKED run */
    pump_steps(1U, 0U);
    TEST_ASSERT_EQUAL_UINT32(0U, g_st.rx_stream_cnt[ID_S_SILENT]);
    TEST_ASSERT_EQUAL_UINT32(1U, g_st.rx_stream_cnt[ID_S_CRIT]);
    TEST_ASSERT_UINT32_WITHIN(20U, 20U, odx_link_next_wait(&g_node, g_bus.now_ms));

    /* Browse exposes min_period_ms */
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_link_browse_async(&g_host, 0U, 500U, on_browse_item_cb, on_browse_done_cb, NULL));
    pump_steps(6U, 1U);
    TEST_ASSERT_TRUE(g_st.browse_done);
    TEST_ASSERT_EQUAL_UINT32(20U, g_st.browse_min_period);

    /* Prescaler RO and < min_period guards + enable + disable */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_set_period(&g_host, ID_S_LOCKED, 100U, 500U, on_presc_done, NULL));
    pump_steps(5U, 1U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_READ_ONLY, g_st.presc_res.status);
    TEST_ASSERT_EQUAL_UINT16(ODX_NACK_READ_ONLY, g_st.presc_res.nack_reason);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_set_period(&g_host, ID_S_SILENT, 5U, 500U, on_presc_done, NULL));
    pump_steps(5U, 1U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, g_st.presc_res.status);
    TEST_ASSERT_EQUAL_UINT16(ODX_NACK_OUT_OF_RANGE, g_st.presc_res.nack_reason);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_set_period(&g_host, ID_S_SILENT, 20U, 500U, on_presc_done, NULL));
    pump_steps(5U, 1U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_st.presc_res.status);
    uint32_t sil_after_en = g_st.rx_stream_cnt[ID_S_SILENT];
    pump_steps(3U, 20U);
    TEST_ASSERT_GREATER_THAN_UINT32(sil_after_en, g_st.rx_stream_cnt[ID_S_SILENT]);

    /* Deadband +/- 5.0 with 100ms heartbeat */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_set_deadband(&g_node, ID_S_SILENT, 5.0, 100U));
    uint32_t before_db = g_st.rx_stream_cnt[ID_S_SILENT];
    v_sil = 12.0F;
    pump_steps(2U, 20U);
    TEST_ASSERT_EQUAL_UINT32(before_db, g_st.rx_stream_cnt[ID_S_SILENT]);
    v_sil = 20.0F;
    pump_steps(1U, 20U);
    TEST_ASSERT_EQUAL_UINT32(before_db + 1U, g_st.rx_stream_cnt[ID_S_SILENT]);

    /* Adaptive throttling: dgram queue overflow triggers 1->2->4->8 and CRIT stays unaffected */
    g_bus.dgram_a_to_b.count = ODX_MOCK_DGRAM_Q_CAP;
    pump_steps(1U, 25U);
    TEST_ASSERT_EQUAL_UINT8(2U, odx_link_throttle_div(&g_node));
    g_bus.dgram_a_to_b.count = ODX_MOCK_DGRAM_Q_CAP;
    pump_steps(1U, 50U);
    TEST_ASSERT_EQUAL_UINT8(4U, odx_link_throttle_div(&g_node));
    g_bus.dgram_a_to_b.count = ODX_MOCK_DGRAM_Q_CAP;
    pump_steps(1U, 100U);
    TEST_ASSERT_EQUAL_UINT8(8U, odx_link_throttle_div(&g_node));
    g_bus.dgram_a_to_b.head = 0U;
    g_bus.dgram_a_to_b.tail = 0U;
    g_bus.dgram_a_to_b.count = 0U;
    uint32_t c0 = g_st.rx_stream_cnt[ID_S_CRIT];
    uint32_t s0 = g_st.rx_stream_cnt[ID_S_SILENT];
    v_sil = 30.0F;
    pump_steps(4U, 25U);
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(c0 + 3U, g_st.rx_stream_cnt[ID_S_CRIT]);
    TEST_ASSERT_LESS_OR_EQUAL_UINT32(s0 + 1U, g_st.rx_stream_cnt[ID_S_SILENT]);

    for (uint32_t k = 0U; k < 30U; ++k) {
        v_sil += 10.0F;
        pump_steps(1U, 200U);
    }
    TEST_ASSERT_EQUAL_UINT8(1U, odx_link_throttle_div(&g_node));

    /* Circuit Breaker on transport disconnect: resets RW period to init (0) and throttle_div to 1
     */
    g_bus.ready_a = false;
    pump_steps(1U, 10U);
    TEST_ASSERT_TRUE(g_node.circuit_tripped);
    TEST_ASSERT_EQUAL_UINT32(0U, g_n_ent[0].period_ms);
    TEST_ASSERT_EQUAL_UINT8(1U, odx_link_throttle_div(&g_node));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_arbitrary_buf_short_long_preempt_2mb_and_oversize);
    RUN_TEST(test_prescaler_deadband_throttle_cb_and_next_wait);
    return UNITY_END();
}
