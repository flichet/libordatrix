/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/ordatrix.h"
#include "mock_io.h"
#include "unity.h"

#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static void test_io_crc_and_clock(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);

    const uint8_t msg[] = "123456789";
    TEST_ASSERT_EQUAL_HEX32(0xE3069283U, odx_dgram_io_crc(&bus.dgram_io_a, ODX_CRC32C, msg, 9U));
    TEST_ASSERT_EQUAL_HEX32(0xE3069283U, odx_pipe_io_crc(&bus.pipe_io_a, ODX_CRC32C, msg, 9U));
    TEST_ASSERT_EQUAL_UINT32(0U, bus.hw_crc_calls);
    TEST_ASSERT_NULL(odx_dgram_io_crc_fn(&bus.dgram_io_a));
    TEST_ASSERT_NULL(odx_pipe_io_crc_fn(&bus.pipe_io_a));

    TEST_ASSERT_EQUAL_UINT32(0U, odx_dgram_io_now_ms(&bus.dgram_io_a, &bus.ctx_a));
    TEST_ASSERT_EQUAL_UINT32(0U, odx_pipe_io_now_ms(&bus.pipe_io_a, &bus.ctx_a));
    odx_mock_bus_advance_ms(&bus, 250U);
    TEST_ASSERT_EQUAL_UINT32(250U, odx_dgram_io_now_ms(&bus.dgram_io_a, &bus.ctx_a));
    TEST_ASSERT_EQUAL_UINT32(250U, odx_pipe_io_now_ms(&bus.pipe_io_a, &bus.ctx_a));
    TEST_ASSERT_EQUAL_UINT32(0U, odx_dgram_io_now_ms(NULL, NULL));
    TEST_ASSERT_EQUAL_UINT32(0U, odx_pipe_io_now_ms(NULL, NULL));
    TEST_ASSERT_EQUAL_HEX32(0xE3069283U, odx_dgram_io_crc(NULL, ODX_CRC32C, msg, 9U));
    TEST_ASSERT_EQUAL_HEX32(0xE3069283U, odx_pipe_io_crc(NULL, ODX_CRC32C, msg, 9U));
    TEST_ASSERT_NULL(odx_dgram_io_crc_fn(NULL));
    TEST_ASSERT_NULL(odx_pipe_io_crc_fn(NULL));

    odx_mock_bus_init(&bus, true);
    TEST_ASSERT_EQUAL_HEX32(0xE3069283U, odx_dgram_io_crc(&bus.dgram_io_a, ODX_CRC32C, msg, 9U));
    TEST_ASSERT_EQUAL_HEX32(0xE3069283U, odx_pipe_io_crc(&bus.pipe_io_a, ODX_CRC32C, msg, 9U));
    TEST_ASSERT_EQUAL_HEX32(0xD8U, odx_pipe_io_crc(&bus.pipe_io_a, ODX_CRC8_FAST, msg, 9U));
    TEST_ASSERT_EQUAL_HEX32(0x4E4CU, odx_dgram_io_crc(&bus.dgram_io_a, ODX_CRC16_K4, msg, 9U));
    TEST_ASSERT_EQUAL_HEX32(0xEEB754CCU, odx_pipe_io_crc(&bus.pipe_io_a, ODX_CRC32_K6, msg, 9U));
    TEST_ASSERT_EQUAL_UINT32(5U, bus.hw_crc_calls);
    TEST_ASSERT_NOT_NULL(odx_dgram_io_crc_fn(&bus.dgram_io_a));
    TEST_ASSERT_NOT_NULL(odx_pipe_io_crc_fn(&bus.pipe_io_a));
}

static void test_io_bidirectional_dgram_and_partial_pipe(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);

    const uint8_t dgram_a[] = {1U, 2U, 3U, 4U};
    const uint8_t dgram_b[] = {5U, 6U, 7U};
    TEST_ASSERT_EQUAL_INT32(4, bus.dgram_io_a.send_dgram(&bus.ctx_a, dgram_a, 4U));
    TEST_ASSERT_EQUAL_INT32(3, bus.dgram_io_b.send_dgram(&bus.ctx_b, dgram_b, 3U));

    uint8_t rx[ODX_DEFAULT_FRAME_SIZE];
    uint16_t rx_len = 0U;
    TEST_ASSERT_TRUE(odx_mock_dgram_pop(&bus.dgram_a_to_b, rx, &rx_len));
    TEST_ASSERT_EQUAL_UINT16(4U, rx_len);
    TEST_ASSERT_EQUAL_MEMORY(dgram_a, rx, 4U);

    TEST_ASSERT_TRUE(odx_mock_dgram_pop(&bus.dgram_b_to_a, rx, &rx_len));
    TEST_ASSERT_EQUAL_UINT16(3U, rx_len);
    TEST_ASSERT_EQUAL_MEMORY(dgram_b, rx, 3U);

    const uint8_t pipe_msg[] = {10U, 11U, 12U, 13U, 14U, 15U, 16U};
    bus.pipe_a_to_b.max_send_chunk = 3U;
    TEST_ASSERT_EQUAL_INT32(3, bus.pipe_io_a.send_bytes(&bus.ctx_a, pipe_msg, 7U));
    bus.pipe_a_to_b.stalled = true;
    TEST_ASSERT_EQUAL_INT32(0, bus.pipe_io_a.send_bytes(&bus.ctx_a, pipe_msg + 3U, 4U));
    bus.pipe_a_to_b.stalled = false;
    TEST_ASSERT_EQUAL_INT32(3, bus.pipe_io_a.send_bytes(&bus.ctx_a, pipe_msg + 3U, 4U));
    TEST_ASSERT_EQUAL_INT32(1, bus.pipe_io_a.send_bytes(&bus.ctx_a, pipe_msg + 6U, 1U));

    uint8_t pipe_rx[16];
    TEST_ASSERT_EQUAL_UINT64(7ULL, (uint64_t)odx_mock_pipe_pop(&bus.pipe_a_to_b, pipe_rx, sizeof(pipe_rx)));
    TEST_ASSERT_EQUAL_MEMORY(pipe_msg, pipe_rx, 7U);

    bus.pipe_a_to_b.force_error = (int32_t)ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_IO, bus.pipe_io_a.send_bytes(&bus.ctx_a, pipe_msg, 7U));
}

static void test_io_split_dgram_only_and_pipe_only_init(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);

    odx_dgram_io_t dgram_only = {bus.dgram_io_a.send_dgram, NULL, NULL};
    uint8_t dgram_tx_buf[ODX_DEFAULT_FRAME_SIZE];
    odx_dgram_tx_t dgram_tx;
    odx_dgram_tx_cfg_t utc = {&dgram_only, &bus.ctx_a, dgram_tx_buf, sizeof(dgram_tx_buf), 1U, 0x11223344U, 0U, 0U, 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_init(&dgram_tx, &utc));

    odx_dgram_rx_t dgram_rx;
    odx_dgram_rx_cfg_t urc = {0};
    urc.expected_node_id = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_init(&dgram_rx, &urc));

    const uint8_t rec[4] = {1U, 2U, 3U, 4U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_push_record(&dgram_tx, 1U, 10U, rec, sizeof(rec)));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_flush(&dgram_tx));
    uint8_t dgram[ODX_DEFAULT_FRAME_SIZE];
    uint16_t dlen = 0U;
    TEST_ASSERT_TRUE(odx_mock_dgram_pop(&bus.dgram_a_to_b, dgram, &dlen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&dgram_rx, dgram, dlen, 10U));
    TEST_ASSERT_EQUAL_UINT64(1ULL, odx_dgram_rx_stats(&dgram_rx)->records_ok);

    odx_pipe_io_t pipe_only = {bus.pipe_io_a.send_bytes, NULL, NULL};
    uint8_t rx_buf[ODX_SESSION_MIN_RX_BUF];
    uint8_t tx_buf[ODX_SESSION_MIN_TX_BUF];
    odx_session_t pipe;
    odx_session_cfg_t tcfg = {
        &pipe_only, &bus.ctx_a, NULL, NULL, rx_buf, sizeof(rx_buf), tx_buf, sizeof(tx_buf), 2U, 0x55667788U, 1U, 0U,
        0U,         0U,         0U,   0U,   false,  NULL,           0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&pipe, &tcfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_heartbeat(&pipe, NULL));
    TEST_ASSERT_TRUE(bus.pipe_a_to_b.count >= ODX_ENVELOPE_OVERHEAD);
}

static void test_callbacks_struct_zero_init(void) {
    odx_app_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    TEST_ASSERT_NULL(cbs.on_telemetry);
    TEST_ASSERT_NULL(cbs.on_schema_read);
    TEST_ASSERT_NULL(cbs.on_cmd_prepare);
    TEST_ASSERT_NULL(cbs.on_cmd_commit);
    TEST_ASSERT_NULL(cbs.on_blob_chunk);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_io_crc_and_clock);
    RUN_TEST(test_io_bidirectional_dgram_and_partial_pipe);
    RUN_TEST(test_io_split_dgram_only_and_pipe_only_init);
    RUN_TEST(test_callbacks_struct_zero_init);
    return UNITY_END();
}
