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

static void on_hello_cb(void *ctx, odx_status_t st, const odx_link_hello_info_t *info) {
    (void)ctx;
    g_st.hello_done = true;
    g_st.hello_st = st;
    if (info != NULL) { g_st.hello_info = *info; }
}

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

void test_crc_profiles_strict_hd6_and_resync(void) {
    TEST_ASSERT_EQUAL_UINT8(4U, odx_crc_profile_size(ODX_CRC32C));
    TEST_ASSERT_EQUAL_UINT8(1U, odx_crc_profile_size(ODX_CRC8_FAST));
    TEST_ASSERT_EQUAL_UINT8(2U, odx_crc_profile_size(ODX_CRC16_K4));
    TEST_ASSERT_EQUAL_UINT8(4U, odx_crc_profile_size(ODX_CRC32_K6));

    TEST_ASSERT_EQUAL_UINT16(4096U, odx_crc_profile_max_frame(ODX_CRC8_FAST, false));
    TEST_ASSERT_EQUAL_UINT16(0U, odx_crc_profile_max_frame(ODX_CRC8_FAST, true));
    TEST_ASSERT_EQUAL_UINT16(4095U, odx_crc_profile_max_frame(ODX_CRC16_K4, false));
    TEST_ASSERT_EQUAL_UINT16(0U, odx_crc_profile_max_frame(ODX_CRC16_K4, true));
    TEST_ASSERT_EQUAL_UINT16(659U, odx_crc_profile_max_frame(ODX_CRC32C, true));
    TEST_ASSERT_EQUAL_UINT16(4096U, odx_crc_profile_max_frame(ODX_CRC32_K6, true));

    static uint8_t frame[ODX_MAX_FRAME_SIZE];
    static uint8_t pl[ODX_MAX_FRAME_SIZE];
    for (size_t i = 0U; i < sizeof(pl); ++i) {
        pl[i] = (uint8_t)(i ^ 0xA5U);
    }
    const odx_crc_profile_t profs[4] = {ODX_CRC32C, ODX_CRC8_FAST, ODX_CRC16_K4, ODX_CRC32_K6};
    const uint16_t ok_frames[4] = {659U, 4096U, 4095U, 4096U};
    for (size_t i = 0U; i < 4U; ++i) {
        uint8_t csz = odx_crc_profile_size(profs[i]);
        uint16_t plen = (uint16_t)(ok_frames[i] - ODX_HDR_SIZE - csz);
        uint16_t base_f = ((profs[i] == ODX_CRC8_FAST) || (profs[i] == ODX_CRC16_K4)) ? 0U : ODX_FLAG_STRICT_HD6;
        odx_hdr_t hdr = {ODX_FRAME_MAGIC,
                         ODX_PROTO_VERSION,
                         ODX_MSG_CMD_EXEC,
                         1U,
                         odx_flags_with_crc_profile(base_f, profs[i]),
                         123U,
                         1U,
                         10U,
                         5U,
                         plen};
        uint16_t flen = 0U;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, ODX_MAX_FRAME_SIZE, &hdr, pl, frame,
                                                         sizeof(frame), &flen, NULL));
        TEST_ASSERT_EQUAL_UINT16(ok_frames[i], flen);
        odx_hdr_t out_h;
        const uint8_t *out_p = NULL;
        TEST_ASSERT_EQUAL_INT32(
            ODX_OK, odx_frame_validate(ODX_CHANNEL_PIPE, ODX_MAX_FRAME_SIZE, frame, flen, &out_h, &out_p, NULL));
        frame[flen - 1U] ^= 0x01U;
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_CRC, odx_frame_validate(ODX_CHANNEL_PIPE, ODX_MAX_FRAME_SIZE, frame, flen,
                                                                    &out_h, &out_p, NULL));
    }

    odx_hdr_t bad_hd = {ODX_FRAME_MAGIC,
                        ODX_PROTO_VERSION,
                        ODX_MSG_CMD_EXEC,
                        1U,
                        (uint16_t)(odx_flags_with_crc_profile(0U, ODX_CRC32C) | ODX_STRICT_HD6),
                        123U,
                        1U,
                        10U,
                        5U,
                        632U};
    uint16_t fl = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED, odx_frame_encode(ODX_CHANNEL_PIPE, ODX_MAX_FRAME_SIZE, &bad_hd, pl,
                                                                   frame, sizeof(frame), &fl, NULL));

    /* +1 B resync in odx_session with 2B CRC16_K4 */
    setup_pair(256U, 256U, ODX_CRC16_K4, false, 256U, 256U, ODX_CRC16_K4, false);
    const uint8_t noise[7] = {0x4FU, 0x01U, 0xAAU, 0x58U, 0x4FU, 0xFFU, 0x00U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&g_node, ID_CMD, "cmd", on_cmd_cb, NULL, ODX_ACCESS_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_node, noise, sizeof(noise)));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_send(&g_host, ID_CMD, 33, false, 500U, on_cmd_done_cb, NULL));
    pump_steps(6U, 1U);
    TEST_ASSERT_TRUE(g_st.cmd_done);
    TEST_ASSERT_EQUAL_INT64(33, g_st.cmd_exec_arg);
    TEST_ASSERT_EQUAL_UINT64(sizeof(noise), g_node.session.stats.resync_bytes);
}

void test_connect_mtu_and_crc_negotiation(void) {
    setup_pair(4096U, 4096U, ODX_CRC32_K6, true, 512U, 512U, ODX_CRC32C, false);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&g_host, 500U, on_hello_cb, NULL));
    pump_steps(12U, 1U);
    TEST_ASSERT_TRUE(g_st.hello_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_st.hello_st);
    TEST_ASSERT_EQUAL_UINT16(512U, g_node.negotiated_pipe_mtu);
    TEST_ASSERT_EQUAL_UINT16(512U, g_host.negotiated_pipe_mtu);
    TEST_ASSERT_EQUAL_UINT16(512U, g_node.negotiated_dgram_mtu);
    TEST_ASSERT_EQUAL_UINT16(512U, g_host.negotiated_dgram_mtu);
    TEST_ASSERT_EQUAL_INT32(ODX_CRC32_K6, g_host.active_crc_profile);
    TEST_ASSERT_TRUE(g_host.active_strict_hd6);

    setup_pair(4096U, 4096U, ODX_CRC32_K6, true, 4096U, 4096U, ODX_CRC32_K6, true);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&g_host, 500U, on_hello_cb, NULL));
    pump_steps(12U, 1U);
    TEST_ASSERT_EQUAL_UINT16(4096U, g_host.negotiated_pipe_mtu);
    TEST_ASSERT_EQUAL_UINT16(4068U, g_host.session.effective_max_payload);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_crc_profiles_strict_hd6_and_resync);
    RUN_TEST(test_connect_mtu_and_crc_negotiation);
    return UNITY_END();
}
