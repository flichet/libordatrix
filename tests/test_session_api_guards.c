/* SPDX-License-Identifier: Apache-2.0 */
#include <string.h>
#include "unity.h"
#include "mock_io.h"
#include "ordatrix/ordatrix.h"
#include "ordatrix/odx_endian.h"

static odx_mock_bus_t g_bus;

static odx_session_t g_node;

static odx_session_t g_host;

static uint8_t g_nrx[4096];

static uint8_t g_ntx[4096];

static uint8_t g_hrx[4096];

static uint8_t g_htx[4096];

static int32_t ok_send_pipe(void *ctx, const uint8_t *d, uint16_t l) {
    (void)ctx;
    (void)d;
    return (int32_t)l;
}

static int32_t ok_send_dgram(void *ctx, const uint8_t *d, uint16_t l) {
    (void)ctx;
    (void)d;
    return (int32_t)l;
}

static void encode_pipe(uint8_t *out, uint16_t *out_len, uint8_t msg_type, uint16_t flags, uint32_t req_id,
                        uint16_t cmd, const uint8_t *pl, uint16_t pl_len) {
    odx_hdr_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = ODX_FRAME_MAGIC;
    hdr.proto_ver = ODX_PROTO_VERSION;
    hdr.msg_type = msg_type;
    hdr.node_id = 1U;
    hdr.flags = flags;
    hdr.boot_id = 0x11112222U;
    hdr.seq_or_req_id = req_id;
    hdr.tick_ms = g_bus.now_ms;
    hdr.schema_or_cmd = cmd;
    hdr.payload_len = pl_len;
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &hdr, pl, out, ODX_DEFAULT_FRAME_SIZE, out_len, NULL));
}

void setUp(void) { odx_mock_bus_init(&g_bus, false); }

void tearDown(void) {}

void test_guard_blob_and_null_callbacks(void) {
    /* Initialize node with callbacks == NULL and host with mock */
    odx_session_cfg_t n_cfg = {&g_bus.pipe_io_a,
                               &g_bus.ctx_a,
                               NULL,
                               NULL,
                               g_nrx,
                               sizeof(g_nrx),
                               g_ntx,
                               sizeof(g_ntx),
                               10U,
                               0xAAAA1111U,
                               ODX_NODE_ID_ANY,
                               50U,
                               50U,
                               0U,
                               0U,
                               0U,
                               false,
                               NULL,
                               0U};
    odx_app_callbacks_t empty_cbs;
    memset(&empty_cbs, 0, sizeof(empty_cbs));
    odx_session_cfg_t h_cfg = {&g_bus.pipe_io_b,
                               &g_bus.ctx_b,
                               &empty_cbs,
                               NULL,
                               g_hrx,
                               sizeof(g_hrx),
                               g_htx,
                               sizeof(g_htx),
                               1U,
                               0x11112222U,
                               ODX_NODE_ID_ANY,
                               50U,
                               50U,
                               0U,
                               0U,
                               0U,
                               false,
                               NULL,
                               0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_node, &n_cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_host, &h_cfg));
    /* All secondary NULL/invalid args in odx_blob */
    uint8_t data[16] = {1U, 2U, 3U, 4U};
    uint32_t req = 0U;
    odx_blob_tx_t btx;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_send_blob_chunk(&g_host, 1U, 0U, NULL, 4U, &req));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_send_blob_chunk(&g_host, 1U, 0U, data, 0U, &req));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_blob_chunk(&g_host, 1U, 0U, data, 4U, &req));
    TEST_ASSERT_TRUE(req != 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_send_blob_finish(&g_host, 1U, 0U, 1U, &req));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_blob_finish(&g_host, 1U, 4U, 1U, &req));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_blob_abort(&g_host, 1U, ODX_ERR_IO, &req));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_blob_tx_init(&btx, NULL, 1U, data, 16U, 8U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_blob_tx_init(&btx, &g_host, 1U, NULL, 16U, 8U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_blob_tx_init(&btx, &g_host, 1U, data, 0U, 8U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED,
                            odx_blob_tx_init(&btx, &g_host, 1U, data, 16U, ODX_BLOB_MAX_CHUNK_DATA + 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_init(&btx, &g_host, 1U, data, 16U, 8U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_send_start(&btx, &req));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_send_next_chunk(&btx, &req));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_send_next_chunk(&btx, &req));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_send_finish(&btx, &req));
    (void)odx_mock_pipe_pop(&g_bus.pipe_b_to_a, g_hrx, sizeof(g_hrx));
    /* Feed BLOB & PIPE messages to sessions with callbacks == NULL and non-NULL empty_cbs */
    uint8_t wire[ODX_DEFAULT_FRAME_SIZE];
    uint16_t wlen = 0U;
    uint32_t crc = odx_crc32c(data, 16U);
    uint8_t s8[8];
    odx_le_write_u32(&s8[0], 16U);
    odx_le_write_u32(&s8[4], crc);
    /* Start -> chunk(on_blob_chunk==NULL returns NOT_SUPPORTED) -> finish/abort with NULL cbs */
    encode_pipe(wire, &wlen, ODX_MSG_BLOB_START, 0U, 10U, 1U, s8, 8U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    uint8_t c24[24];
    odx_le_write_u32(&c24[0], 0U);
    odx_le_write_u16(&c24[4], 16U);
    odx_le_write_u16(&c24[6], 0U);
    memcpy(&c24[8], data, 16U);
    encode_pipe(wire, &wlen, ODX_MSG_BLOB_CHUNK, 0U, 11U, 1U, c24, 24U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    /* Mismatched blob_type on chunk & finish, size mismatch on chunk & finish, abort on empty_cbs
     */
    encode_pipe(wire, &wlen, ODX_MSG_BLOB_START, 0U, 12U, 1U, s8, 8U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_host, wire, wlen));
    encode_pipe(wire, &wlen, ODX_MSG_BLOB_CHUNK, 0U, 13U, 2U, c24, 24U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_host, wire, wlen));
    odx_le_write_u16(&c24[4], 0U); /* data_len == 0 */
    encode_pipe(wire, &wlen, ODX_MSG_BLOB_CHUNK, 0U, 14U, 1U, c24, 24U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_host, wire, wlen));
    odx_le_write_u16(&c24[4], 20U); /* offset + data_len > total_size */
    uint8_t c28[28] = {0U};
    odx_le_write_u16(&c28[4], 20U);
    encode_pipe(wire, &wlen, ODX_MSG_BLOB_START, 0U, 15U, 1U, s8, 8U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_host, wire, wlen));
    encode_pipe(wire, &wlen, ODX_MSG_BLOB_CHUNK, 0U, 16U, 1U, c28, 28U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_host, wire, wlen));
    encode_pipe(wire, &wlen, ODX_MSG_BLOB_FINISH, 0U, 17U, 2U, s8, 8U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_host, wire, wlen));
    /* Feed CMD_EXEC/PREPARE/COMMIT/CANCEL/SCHEMA_REQ/SCHEMA_RESP/ACK + reboot to NULL cbs &
     * empty_cbs */
    uint8_t ok_cbor[1] = {0x01U};
    encode_pipe(wire, &wlen, ODX_MSG_CMD_EXEC, 0U, 20U, 1U, NULL, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_host, wire, wlen));
    encode_pipe(wire, &wlen, ODX_MSG_CMD_PREPARE, 0U, 21U, 1U, NULL, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_host, wire, wlen));
    uint8_t t8[8] = {1U, 0U, 0U, 0U, 0U, 0U, 0U, 0U};
    encode_pipe(wire, &wlen, ODX_MSG_CMD_COMMIT, 0U, 22U, 1U, t8, 8U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    encode_pipe(wire, &wlen, ODX_MSG_CMD_CANCEL, 0U, 23U, 1U, NULL, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    encode_pipe(wire, &wlen, ODX_MSG_SCHEMA_REQ, 0U, 24U, 1U, NULL, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    encode_pipe(wire, &wlen, ODX_MSG_SCHEMA_RESP, ODX_FLAG_IS_RESPONSE, 25U, 1U, NULL, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_host, wire, wlen));
    encode_pipe(wire, &wlen, ODX_MSG_SCHEMA_RESP, ODX_FLAG_IS_RESPONSE, 26U, 1U, ok_cbor, 1U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_host, wire, wlen));
    encode_pipe(wire, &wlen, ODX_MSG_ACK, ODX_FLAG_IS_RESPONSE, 27U, 1U, NULL, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    /* CRC error & reboot with callbacks == NULL and non-NULL empty_cbs */
    wire[0] ^= 0xFFU;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    odx_hdr_t rh = {ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_HEARTBEAT, 2U, 0U, 0x99887766U, 99U, 0U, 0U, 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &rh, NULL, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_host, wire, wlen));
}

void test_guard_pipe_init_client_and_dgram_branches(void) {
    /* Every PIPE init invalid condition */
    odx_pipe_io_t bad_tio = {NULL, NULL, NULL};
    odx_pipe_io_t ok_tio = {ok_send_pipe, NULL, NULL};
    odx_session_cfg_t cfg = {
        &ok_tio, NULL, NULL, NULL, g_nrx, sizeof(g_nrx), g_ntx, sizeof(g_ntx), 1U, 1U, ODX_NODE_ID_ANY, 0U,
        0U,      10U,  0U,   0U,   false, NULL,          0U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_init(NULL, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_init(&g_node, NULL));
    cfg.io = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_init(&g_node, &cfg));
    cfg.io = &bad_tio;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_init(&g_node, &cfg));
    cfg.io = &ok_tio;
    cfg.rx_buf = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_init(&g_node, &cfg));
    cfg.rx_buf = g_nrx;
    cfg.tx_buf = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_init(&g_node, &cfg));
    cfg.tx_buf = g_ntx;
    cfg.rx_buf_cap = 100U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_session_init(&g_node, &cfg));
    cfg.rx_buf_cap = sizeof(g_nrx);
    cfg.tx_buf_cap = 100U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_session_init(&g_node, &cfg));
    cfg.tx_buf_cap = sizeof(g_ntx);
    cfg.node_id = ODX_NODE_ID_ANY;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_NODE_ID, odx_session_init(&g_node, &cfg));
    cfg.node_id = 1U;
    cfg.boot_id = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_BOOT_ID, odx_session_init(&g_node, &cfg));
    cfg.boot_id = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_node, &cfg));
    /* feed(NULL), hb_timeout_ms == 0, client NULL payload, send_frame > max, stalled TX send_frame
     */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_feed(&g_node, NULL, 4U));
    g_node.hb_waiting_ack = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&g_node, 100U));
    TEST_ASSERT_FALSE(odx_session_txn_busy(NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_exec(&g_node, 1U, NULL, 2U, 10U, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_exec_sbo(&g_node, 1U, NULL, 2U, 10U, NULL, NULL, NULL));
    uint8_t big_pl[ODX_DEFAULT_MAX_PAYLOAD + 1U];
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED,
                            odx_session_send_frame(&g_node, ODX_MSG_ACK, 0U, 1U, 1U, 0U, big_pl, sizeof(big_pl)));
    /* Stall pipe, saturate TX, verify auto-commit TX_BUSY inside client_txn_on_response + flush
     * error */
    odx_session_cfg_t min_h = {&g_bus.pipe_io_b,
                               &g_bus.ctx_b,
                               NULL,
                               NULL,
                               g_hrx,
                               ODX_SESSION_MIN_RX_BUF,
                               g_htx,
                               ODX_SESSION_MIN_TX_BUF,
                               1U,
                               2U,
                               ODX_NODE_ID_ANY,
                               50U,
                               50U,
                               0U,
                               0U,
                               0U,
                               false,
                               NULL,
                               0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_host, &min_h));
    uint32_t req = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec_sbo(&g_host, 1U, NULL, 0U, 0U, NULL, NULL, &req));
    g_bus.pipe_b_to_a.stalled = true;
    uint8_t half[228] = {0x59U, 0x00U, 0xE1U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_frame(&g_host, ODX_MSG_SCHEMA_RESP, 0U, 2U, 1U, 1U, half, 228U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_frame(&g_host, ODX_MSG_SCHEMA_RESP, 0U, 3U, 1U, 1U, half, 228U));
    g_bus.pipe_b_to_a.force_error = ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO,
                            odx_session_send_frame(&g_host, ODX_MSG_SCHEMA_RESP, 0U, 4U, 1U, 1U, half, 10U));
    g_bus.pipe_b_to_a.force_error = 0;
    uint8_t p12[12] = {1U, 0, 0, 0, 0, 0, 0, 0, 100U, 0, 0, 0};
    uint8_t wire[ODX_DEFAULT_FRAME_SIZE];
    uint16_t wlen = 0U;
    encode_pipe(wire, &wlen, ODX_MSG_CMD_PREPARE_ACK, ODX_FLAG_IS_RESPONSE, req, 1U, p12, 12U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_host, wire, wlen));
    g_bus.pipe_b_to_a.stalled = false;
    /* Invalid NACK short len & pending_req with on_comm_error == NULL */
    odx_session_init(&g_host, &min_h);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec(&g_host, 1U, NULL, 0U, 100U, NULL, NULL, &req));
    encode_pipe(wire, &wlen, ODX_MSG_NACK, ODX_FLAG_IS_RESPONSE, req, 1U, half, 2U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_host, wire, wlen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_exec(&g_host, 1U, NULL, 0U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_session_poll(&g_host, 200U));
    /* All DGRAM init guards & empty callback RX paths */
    odx_dgram_io_t bad_uio = {NULL, NULL, NULL};
    odx_dgram_io_t ok_uio = {ok_send_dgram, NULL, NULL};
    uint8_t utx_buf[ODX_DEFAULT_FRAME_SIZE];
    odx_dgram_tx_cfg_t utx_c = {&ok_uio, NULL, utx_buf, sizeof(utx_buf), 1U, 1U, 0U, 0U, 0U};
    odx_dgram_tx_t utx;
    utx_c.io = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_tx_init(&utx, &utx_c));
    utx_c.io = &bad_uio;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_tx_init(&utx, &utx_c));
    utx_c.io = &ok_uio;
    utx_c.tx_buf = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_tx_init(&utx, &utx_c));
    utx_c.tx_buf = utx_buf;
    utx_c.node_id = ODX_NODE_ID_ANY;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_NODE_ID, odx_dgram_tx_init(&utx, &utx_c));
    utx_c.node_id = 1U;
    utx_c.boot_id = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_BOOT_ID, odx_dgram_tx_init(&utx, &utx_c));
    utx_c.boot_id = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_init(&utx, &utx_c));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_push_record(&utx, 1U, 1U, NULL, 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_push_record(&utx, 1U, 1U, half, 0U));
    odx_app_callbacks_t empty_cbs;
    memset(&empty_cbs, 0, sizeof(empty_cbs));
    odx_dgram_rx_t urx;
    odx_dgram_rx_cfg_t urx_c = {NULL, &empty_cbs, NULL, ODX_NODE_ID_ANY, 10U, NULL, 100U, 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_rx_init(&urx, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_init(&urx, &urx_c));
    urx_c.reasm_buf_cap = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_init(&urx, &urx_c));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_feed(&urx, NULL, 4U, 1U));
    /* Batch & frag & watchdog & reboot with empty_cbs */
    uint8_t bpl[16];
    odx_le_write_u16(&bpl[0], 4U);
    odx_le_write_u16(&bpl[2], 1U);
    odx_le_write_u16(&bpl[4], 0U);
    odx_le_write_u16(&bpl[6], 0U);
    odx_le_write_u32(&bpl[8], 10U);
    odx_le_write_u32(&bpl[12], 0x11223344U);
    odx_hdr_t uh = {ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_TELEMETRY_BATCH, 1U, 0U, 1U, 1U, 10U, 1U, 16U};
    uint8_t uw[ODX_DEFAULT_FRAME_SIZE];
    uint16_t ul = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &uh, bpl, uw, sizeof(uw), &ul, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&urx, uw, ul, 10U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_dgram_rx_poll(&urx, 30U));
    uh.boot_id = 2U;
    uh.seq_or_req_id = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &uh, bpl, uw, sizeof(uw), &ul, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&urx, uw, ul, 31U));
    uint8_t fpl[16];
    odx_le_write_u32(&fpl[0], 1U);
    odx_le_write_u16(&fpl[4], 4U);
    odx_le_write_u16(&fpl[6], 0U);
    odx_le_write_u16(&fpl[8], 1U);
    odx_le_write_u16(&fpl[10], 0U);
    uh.msg_type = ODX_MSG_TELEMETRY_FRAG;
    uh.seq_or_req_id = 3U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &uh, fpl, uw, sizeof(uw), &ul, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_dgram_feed(&urx, uw, ul, 32U));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_guard_blob_and_null_callbacks);
    RUN_TEST(test_guard_pipe_init_client_and_dgram_branches);
    return UNITY_END();
}
