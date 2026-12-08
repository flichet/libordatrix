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

static odx_status_t zero_schema_read(void *ctx, uint16_t sid, uint8_t *out, uint16_t *out_len) {
    (void)ctx;
    (void)sid;
    (void)out;
    *out_len = 0U;
    return ODX_OK;
}

static int32_t err_send_dgram(void *ctx, const uint8_t *d, uint16_t l) {
    (void)ctx;
    (void)d;
    (void)l;
    return ODX_ERR_IO;
}

static odx_status_t ok_prepare_cb(void *c, uint16_t id, const uint8_t *p, uint16_t l) {
    (void)c;
    (void)id;
    (void)p;
    (void)l;
    return ODX_OK;
}

static odx_status_t ok_chunk_cb(void *c, uint32_t off, const uint8_t *d, uint16_t l) {
    (void)c;
    (void)off;
    (void)d;
    (void)l;
    return ODX_OK;
}

void setUp(void) { odx_mock_bus_init(&g_bus, false); }

void tearDown(void) {}

void test_guard_sbo_idemp_and_blob_finish_edges(void) {
    /* Null out_req_id on blob chunk/finish/abort + blob_tx send_next_chunk IO error */
    uint8_t d16[16] = {1U, 2U};
    odx_session_cfg_t cfg_min = {&g_bus.pipe_io_b,
                                 &g_bus.ctx_b,
                                 NULL,
                                 NULL,
                                 g_hrx,
                                 ODX_SESSION_MIN_RX_BUF,
                                 g_htx,
                                 ODX_SESSION_MIN_TX_BUF,
                                 1U,
                                 0x11112222U,
                                 10U,
                                 50U,
                                 50U,
                                 0U,
                                 0U,
                                 0U,
                                 false,
                                 NULL,
                                 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_host, &cfg_min));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_blob_chunk(&g_host, 1U, 0U, d16, 4U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_blob_finish(&g_host, 1U, 4U, 1U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_blob_abort(&g_host, 1U, ODX_ERR_IO, NULL));
    odx_blob_tx_t btx;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_init(&btx, &g_host, 1U, d16, 16U, 8U));
    g_bus.pipe_b_to_a.force_error = ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_blob_tx_send_next_chunk(&btx, NULL));
    g_bus.pipe_b_to_a.force_error = 0;
    /* CMD_CANCEL idempotent hit + CMD_COMMIT wrong length + on_schema_read out_len=0 + NULL feed 0
     */
    odx_app_callbacks_t zero_cbs;
    memset(&zero_cbs, 0, sizeof(zero_cbs));
    zero_cbs.on_schema_read = zero_schema_read;
    odx_session_cfg_t n_cfg = {&g_bus.pipe_io_a,
                               &g_bus.ctx_a,
                               &zero_cbs,
                               NULL,
                               g_nrx,
                               sizeof(g_nrx),
                               g_ntx,
                               sizeof(g_ntx),
                               10U,
                               0xAAAA1111U,
                               1U,
                               50U,
                               50U,
                               0U,
                               0U,
                               0U,
                               false,
                               NULL,
                               0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_node, &n_cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, d16, 0U));
    uint8_t wire[ODX_DEFAULT_FRAME_SIZE];
    uint16_t wlen = 0U;
    encode_pipe(wire, &wlen, ODX_MSG_CMD_CANCEL, 0U, 71U, 1U, NULL, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    encode_pipe(wire, &wlen, ODX_MSG_CMD_COMMIT, 0U, 72U, 1U, d16, 2U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    encode_pipe(wire, &wlen, ODX_MSG_SCHEMA_REQ, 0U, 73U, 1U, NULL, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    encode_pipe(wire, &wlen, ODX_MSG_BLOB_START, 0U, 74U, 1U, d16, 8U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    /* Client txn_poll when timeout_ms == 0 + exec failing when TX full */
    uint32_t req = 0U;
    g_host.cfg.req_timeout_ms = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec(&g_host, 1U, NULL, 0U, 0U, NULL, NULL, &req));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&g_host, 100U));
    g_bus.pipe_b_to_a.force_error = ODX_ERR_IO;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_session_send_cmd_exec(&g_host, 1U, NULL, 0U, &req));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_session_send_cmd_prepare(&g_host, 1U, NULL, 0U, &req));
    g_bus.pipe_b_to_a.force_error = 0;
    /* Empty batch (rec_size=0) + NULL callbacks bad CRC / bad node / reboot / watchdog on DGRAM RX
     */
    odx_dgram_rx_t urx_null;
    odx_dgram_rx_cfg_t rx_n_cfg = {NULL, NULL, NULL, 5U, 10U, NULL, 0U, 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_init(&urx_null, &rx_n_cfg));
    uint8_t uw[ODX_DEFAULT_FRAME_SIZE];
    uint16_t ul = 0U;
    uint8_t bad_batch[8] = {0U};
    odx_hdr_t uh = {ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_TELEMETRY_BATCH, 99U, 0U, 1U, 1U, 1U, 1U, 8U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &uh, bad_batch, uw, sizeof(uw), &ul, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_NODE_ID, odx_dgram_feed(&urx_null, uw, ul, 1U));
    uh.node_id = 5U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &uh, bad_batch, uw, sizeof(uw), &ul, NULL));
    uw[0] ^= 0xFFU;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_CRC, odx_dgram_feed(&urx_null, uw, ul, 1U));
    uw[23] = odx_hdr_compute_crc8(uw);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_MAGIC, odx_dgram_feed(&urx_null, uw, ul, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &uh, bad_batch, uw, sizeof(uw), &ul, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_dgram_feed(&urx_null, uw, ul, 1U));
    uh.boot_id = 2U;
    uh.seq_or_req_id = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &uh, bad_batch, uw, sizeof(uw), &ul, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_dgram_feed(&urx_null, uw, ul, 2U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_dgram_rx_poll(&urx_null, 20U));
    /* Fragmented DGRAM TX send_dgram error directly with empty TX buffer + frame_validate invalid
     * transport */
    odx_dgram_io_t err_uio = {err_send_dgram, NULL, NULL};
    uint8_t utx_buf[ODX_DEFAULT_FRAME_SIZE];
    odx_dgram_tx_cfg_t utx_c = {&err_uio, NULL, utx_buf, sizeof(utx_buf), 1U, 1U, 10U, 0U, 0U};
    odx_dgram_tx_t utx;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_init(&utx, &utx_c));
    static uint8_t big_rec[ODX_DEFAULT_MAX_PAYLOAD];
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_dgram_push_record(&utx, 1U, 1U, big_rec, sizeof(big_rec)));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_frame_validate((odx_channel_mode_t)99, 0U, wire, wlen, &uh, NULL, NULL));
    /* Force blob IO failures (out_req_id != NULL not written), PRNG zero fixed point, idemp
     * mismatch */
    g_bus.pipe_b_to_a.force_error = ODX_ERR_IO;
    req = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_session_send_blob_start(&g_host, 1U, 10U, 1U, &req));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_session_send_blob_chunk(&g_host, 1U, 0U, d16, 4U, &req));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_session_send_blob_finish(&g_host, 1U, 10U, 1U, &req));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_session_send_blob_abort(&g_host, 1U, ODX_ERR_IO, &req));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_blob_tx_send_next_chunk(&btx, &req));
    g_bus.pipe_b_to_a.force_error = 0;
    /* SplitMix64 zero-escape + SBO commit token=0 while armed + empty_cbs blob_finish/commit */
    zero_cbs.on_cmd_prepare = ok_prepare_cb;
    zero_cbs.on_blob_chunk = ok_chunk_cb;
    g_node.token_prng_state = 0x61C8864680B583EBULL;
    encode_pipe(wire, &wlen, ODX_MSG_CMD_PREPARE, 0U, 81U, 1U, NULL, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    TEST_ASSERT_EQUAL_UINT64(1ULL, g_node.sbo_token);
    uint8_t zero8[8] = {0U};
    encode_pipe(wire, &wlen, ODX_MSG_CMD_COMMIT, 0U, 82U, 1U, zero8, 8U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    /* Idemp miss when req_id matches but cmd_id or msg_type differs */
    encode_pipe(wire, &wlen, ODX_MSG_CMD_EXEC, 0U, 82U, 1U, NULL, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    encode_pipe(wire, &wlen, ODX_MSG_CMD_EXEC, 0U, 82U, 2U, NULL, 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    /* BLOB finish mismatched fin_size and fin_crc after exact received bytes */
    uint8_t s8_ok[8];
    uint32_t crc16 = odx_crc32c(d16, 16U);
    odx_le_write_u32(&s8_ok[0], 16U);
    odx_le_write_u32(&s8_ok[4], crc16);
    uint8_t c24_ok[24] = {0U};
    odx_le_write_u16(&c24_ok[4], 16U);
    memcpy(&c24_ok[8], d16, 16U);
    encode_pipe(wire, &wlen, ODX_MSG_BLOB_START, 0U, 90U, 1U, s8_ok, 8U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    encode_pipe(wire, &wlen, ODX_MSG_BLOB_CHUNK, 0U, 91U, 1U, c24_ok, 24U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    uint8_t bad_fin[8] = {15U, 0, 0, 0, 1U, 0, 0, 0};
    encode_pipe(wire, &wlen, ODX_MSG_BLOB_FINISH, 0U, 92U, 1U, bad_fin, 8U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    encode_pipe(wire, &wlen, ODX_MSG_BLOB_START, 0U, 93U, 1U, s8_ok, 8U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    encode_pipe(wire, &wlen, ODX_MSG_BLOB_CHUNK, 0U, 94U, 1U, c24_ok, 24U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    odx_le_write_u32(&s8_ok[4], crc16 ^ 1U);
    encode_pipe(wire, &wlen, ODX_MSG_BLOB_FINISH, 0U, 95U, 1U, s8_ok, 8U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_node, wire, wlen));
    /* >64KB TX buffer flush_tx + pending_req!=client_txn + flush clears room in send_frame +
     * empty_cbs frag */
    static uint8_t big_tx[70000];
    odx_session_cfg_t big_cfg = {&g_bus.pipe_io_b,
                                 &g_bus.ctx_b,
                                 NULL,
                                 NULL,
                                 g_hrx,
                                 ODX_SESSION_MIN_RX_BUF,
                                 big_tx,
                                 sizeof(big_tx),
                                 1U,
                                 9U,
                                 10U,
                                 50U,
                                 50U,
                                 0U,
                                 0U,
                                 0U,
                                 false,
                                 NULL,
                                 0U};
    odx_session_t big_s;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&big_s, &big_cfg));
    g_bus.pipe_b_to_a.stalled = true;
    for (int k = 0; k < 130; ++k) {
        uint8_t p484[484] = {0x59U, 0x01U, 0xE1U};
        TEST_ASSERT_EQUAL_INT32(
            ODX_OK, odx_session_send_frame(&big_s, ODX_MSG_SCHEMA_RESP, 0U, (uint32_t)k + 1U, 1U, 1U, p484, 484U));
    }
    g_bus.pipe_b_to_a.stalled = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_poll(&big_s, 1U));
    /* Completed DGRAM frag when empty_cbs.on_telemetry == NULL */
    odx_app_callbacks_t ec;
    memset(&ec, 0, sizeof(ec));
    uint8_t reasm[64];
    odx_dgram_rx_t urx_ec;
    odx_dgram_rx_cfg_t rec = {NULL, &ec, NULL, 5U, 0U, reasm, sizeof(reasm), 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_init(&urx_ec, &rec));
    uint8_t f16[16];
    odx_le_write_u32(&f16[0], 1U);
    odx_le_write_u16(&f16[4], 4U);
    odx_le_write_u16(&f16[6], 0U);
    odx_le_write_u16(&f16[8], 1U);
    odx_le_write_u16(&f16[10], 0U);
    uh.msg_type = ODX_MSG_TELEMETRY_FRAG;
    uh.boot_id = 1U;
    uh.seq_or_req_id = 1U;
    uh.payload_len = 16U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &uh, f16, uw, sizeof(uw), &ul, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&urx_ec, uw, ul, 1U));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_guard_sbo_idemp_and_blob_finish_edges);
    return UNITY_END();
}
