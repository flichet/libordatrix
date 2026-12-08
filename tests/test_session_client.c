/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/ordatrix.h"
#include "ordatrix/odx_endian.h"
#include "mock_io.h"
#include "unity.h"

#include <string.h>

typedef struct {
    uint32_t exec_calls;
    uint32_t prepare_calls;
    uint32_t commit_calls;
    int32_t last_exec_arg;
} srv_app_t;

typedef struct {
    uint32_t calls;
    odx_cmd_result_t last;
    odx_session_t *relaunch_sess;
    uint16_t relaunch_cmd;
} txn_done_probe_t;

typedef struct {
    odx_mock_bus_t bus;
    odx_session_t node;
    odx_session_t host;
    uint8_t node_rx[ODX_SESSION_MIN_RX_BUF];
    uint8_t node_tx[ODX_SESSION_MIN_TX_BUF * 2U];
    uint8_t host_rx[ODX_SESSION_MIN_RX_BUF];
    uint8_t host_tx[ODX_SESSION_MIN_TX_BUF * 2U];
    srv_app_t node_app;
    odx_app_callbacks_t node_cbs;
    odx_app_callbacks_t host_cbs;
} client_pair_t;

static client_pair_t g_cp;

static odx_status_t srv_on_exec(void *ctx, uint16_t cmd_id, const uint8_t *p, uint16_t len) {
    srv_app_t *app = (srv_app_t *)ctx;
    app->exec_calls++;
    if (len > 0U) {
        odx_cbor_dec_t dec;
        odx_cbor_dec_init(&dec, p, len);
        int64_t v = 0;
        if (odx_cbor_dec_get_int(&dec, &v) == ODX_OK) { app->last_exec_arg = (int32_t)v; }
    }
    return (cmd_id == 0xDEADU) ? ODX_ERR_REJECTED : ODX_OK;
}

static odx_status_t srv_on_prepare(void *ctx, uint16_t cmd_id, const uint8_t *p, uint16_t len) {
    (void)p;
    (void)len;
    srv_app_t *app = (srv_app_t *)ctx;
    app->prepare_calls++;
    return (cmd_id == 0xBAD0U) ? ODX_ERR_REJECTED : ODX_OK;
}

static odx_status_t srv_on_commit(void *ctx, uint16_t cmd_id) {
    (void)cmd_id;
    srv_app_t *app = (srv_app_t *)ctx;
    app->commit_calls++;
    return ODX_OK;
}

static void pump_pair(client_pair_t *p) {
    uint8_t chunk[512];
    for (int round = 0; round < 8; ++round) {
        size_t n1 = odx_mock_pipe_pop(&p->bus.pipe_a_to_b, chunk, sizeof(chunk));
        if (n1 > 0U) { (void)odx_session_feed(&p->host, chunk, n1); }
        size_t n2 = odx_mock_pipe_pop(&p->bus.pipe_b_to_a, chunk, sizeof(chunk));
        if (n2 > 0U) { (void)odx_session_feed(&p->node, chunk, n2); }
        (void)odx_session_poll(&p->node, p->bus.now_ms);
        (void)odx_session_poll(&p->host, p->bus.now_ms);
        if ((n1 == 0U) && (n2 == 0U) && (p->node.tx_count == 0U) && (p->host.tx_count == 0U)) { break; }
    }
}

static void on_txn_done_probe(void *ctx, const odx_cmd_result_t *res) {
    txn_done_probe_t *probe = (txn_done_probe_t *)ctx;
    probe->calls++;
    probe->last = *res;
    if ((probe->relaunch_sess != NULL) && (probe->relaunch_cmd != 0U)) {
        uint16_t cmd = probe->relaunch_cmd;
        probe->relaunch_cmd = 0U;
        (void)odx_session_exec(probe->relaunch_sess, cmd, NULL, 0U, 200U, on_txn_done_probe, probe, NULL);
    }
}

void setUp(void) {
    memset(&g_cp, 0, sizeof(g_cp));
    odx_mock_bus_init(&g_cp.bus, false);
    g_cp.node_cbs.on_cmd_exec = srv_on_exec;
    g_cp.node_cbs.on_cmd_prepare = srv_on_prepare;
    g_cp.node_cbs.on_cmd_commit = srv_on_commit;

    odx_session_cfg_t nc = {&g_cp.bus.pipe_io_a,
                            &g_cp.bus.ctx_a,
                            &g_cp.node_cbs,
                            &g_cp.node_app,
                            g_cp.node_rx,
                            sizeof(g_cp.node_rx),
                            g_cp.node_tx,
                            sizeof(g_cp.node_tx),
                            10U,
                            0x10002000U,
                            20U,
                            500U,
                            0U,
                            0U,
                            0U,
                            0U,
                            false,
                            NULL,
                            0U};
    odx_session_cfg_t hc = {&g_cp.bus.pipe_io_b,
                            &g_cp.bus.ctx_b,
                            &g_cp.host_cbs,
                            NULL,
                            g_cp.host_rx,
                            sizeof(g_cp.host_rx),
                            g_cp.host_tx,
                            sizeof(g_cp.host_tx),
                            20U,
                            0x30004000U,
                            10U,
                            500U,
                            0U,
                            0U,
                            0U,
                            0U,
                            false,
                            NULL,
                            0U};
    (void)odx_session_init(&g_cp.node, &nc);
    (void)odx_session_init(&g_cp.host, &hc);
}

void tearDown(void) {}

static void test_pipe_client_exec_and_sbo_automation(void) {
    uint8_t cbor[16];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_cbor_enc_int(&enc, 321));
    uint16_t clen = (uint16_t)odx_cbor_enc_size(&enc);

    txn_done_probe_t probe;
    memset(&probe, 0, sizeof(probe));

    uint32_t req_id = 0U;
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_session_exec(&g_cp.host, 0x0021U, cbor, clen, 300U, on_txn_done_probe, &probe, &req_id));
    TEST_ASSERT_TRUE(odx_session_txn_busy(&g_cp.host));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY,
                            odx_session_exec_sbo(&g_cp.host, 0x0022U, NULL, 0U, 300U, on_txn_done_probe, &probe, NULL));

    uint8_t ack_pay[4] = {0U, 0U, 0U, 0U};
    uint8_t bogus_ack[ODX_DEFAULT_FRAME_SIZE];
    uint16_t bogus_len = 0U;
    odx_hdr_t bogus_hdr = {ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_ACK,     10U,     ODX_FLAG_IS_RESPONSE,
                           0x10002000U,     req_id + 77U,      g_cp.bus.now_ms, 0x0021U, 4U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &bogus_hdr, ack_pay, bogus_ack,
                                                     (uint16_t)sizeof(bogus_ack), &bogus_len, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.host, bogus_ack, bogus_len));
    TEST_ASSERT_TRUE(odx_session_txn_busy(&g_cp.host));
    TEST_ASSERT_EQUAL_UINT32(0U, probe.calls);

    pump_pair(&g_cp);
    TEST_ASSERT_FALSE(odx_session_txn_busy(&g_cp.host));
    TEST_ASSERT_EQUAL_UINT32(1U, probe.calls);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, probe.last.status);
    TEST_ASSERT_EQUAL_UINT16(ODX_NACK_NONE, probe.last.nack_reason);
    TEST_ASSERT_EQUAL_UINT16(0x0021U, probe.last.cmd_id);
    TEST_ASSERT_EQUAL_UINT32(req_id, probe.last.req_id);
    TEST_ASSERT_EQUAL_INT32(321, g_cp.node_app.last_exec_arg);

    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_session_exec(&g_cp.host, 0xDEADU, NULL, 0U, 300U, on_txn_done_probe, &probe, &req_id));
    pump_pair(&g_cp);
    TEST_ASSERT_EQUAL_UINT32(2U, probe.calls);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, probe.last.status);
    TEST_ASSERT_EQUAL_UINT16(ODX_NACK_REJECTED, probe.last.nack_reason);

    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_session_exec(&g_cp.host, 0x0023U, NULL, 0U, 150U, on_txn_done_probe, &probe, &req_id));
    odx_mock_bus_advance_ms(&g_cp.bus, 160U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_session_poll(&g_cp.host, g_cp.bus.now_ms));
    TEST_ASSERT_FALSE(odx_session_txn_busy(&g_cp.host));
    TEST_ASSERT_EQUAL_UINT32(3U, probe.calls);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, probe.last.status);
    (void)odx_mock_pipe_pop(&g_cp.bus.pipe_b_to_a, bogus_ack, sizeof(bogus_ack));

    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_session_exec_sbo(&g_cp.host, 0x0030U, cbor, clen, 400U, on_txn_done_probe, &probe, &req_id));
    pump_pair(&g_cp);
    TEST_ASSERT_FALSE(odx_session_txn_busy(&g_cp.host));
    TEST_ASSERT_EQUAL_UINT32(4U, probe.calls);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, probe.last.status);
    TEST_ASSERT_EQUAL_UINT16(0x0030U, probe.last.cmd_id);
    TEST_ASSERT_EQUAL_UINT32(req_id, probe.last.req_id);
    TEST_ASSERT_EQUAL_UINT32(1U, g_cp.node_app.prepare_calls);
    TEST_ASSERT_EQUAL_UINT32(1U, g_cp.node_app.commit_calls);

    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_session_exec_sbo(&g_cp.host, 0xBAD0U, NULL, 0U, 400U, on_txn_done_probe, &probe, &req_id));
    pump_pair(&g_cp);
    TEST_ASSERT_EQUAL_UINT32(5U, probe.calls);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, probe.last.status);
    TEST_ASSERT_EQUAL_UINT16(ODX_NACK_REJECTED, probe.last.nack_reason);
    TEST_ASSERT_EQUAL_UINT32(1U, g_cp.node_app.commit_calls);

    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_session_exec_sbo(&g_cp.host, 0x0031U, NULL, 0U, 2000U, on_txn_done_probe, &probe, &req_id));
    uint8_t wire[512];
    size_t n = odx_mock_pipe_pop(&g_cp.bus.pipe_b_to_a, wire, sizeof(wire));
    TEST_ASSERT_TRUE(n > 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, n));
    n = odx_mock_pipe_pop(&g_cp.bus.pipe_a_to_b, wire, sizeof(wire));
    TEST_ASSERT_TRUE(n > 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.host, wire, n));
    TEST_ASSERT_EQUAL_UINT8(ODX_TXN_WAIT_COMMIT_ACK, g_cp.host.client_txn.state);
    odx_mock_bus_advance_ms(&g_cp.bus, 600U);
    pump_pair(&g_cp);
    TEST_ASSERT_EQUAL_UINT32(6U, probe.calls);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SBO_EXPIRED, probe.last.status);
    TEST_ASSERT_EQUAL_UINT16(ODX_NACK_SBO_EXPIRED, probe.last.nack_reason);

    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_session_exec_sbo(&g_cp.host, 0x0032U, NULL, 0U, 300U, on_txn_done_probe, &probe, &req_id));
    n = odx_mock_pipe_pop(&g_cp.bus.pipe_b_to_a, wire, sizeof(wire));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, n));
    n = odx_mock_pipe_pop(&g_cp.bus.pipe_a_to_b, wire, sizeof(wire));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.host, wire, n));
    TEST_ASSERT_EQUAL_UINT8(ODX_TXN_WAIT_COMMIT_ACK, g_cp.host.client_txn.state);
    odx_mock_bus_advance_ms(&g_cp.bus, 310U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_session_poll(&g_cp.host, g_cp.bus.now_ms));
    TEST_ASSERT_EQUAL_UINT32(7U, probe.calls);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, probe.last.status);
    (void)odx_mock_pipe_pop(&g_cp.bus.pipe_b_to_a, wire, sizeof(wire));

    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_session_exec_sbo(&g_cp.host, 0x0033U, NULL, 0U, 500U, on_txn_done_probe, &probe, NULL));
    g_cp.node.cfg.boot_id = 0x99887766U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_heartbeat(&g_cp.node, NULL));
    n = odx_mock_pipe_pop(&g_cp.bus.pipe_a_to_b, wire, sizeof(wire));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.host, wire, n));
    TEST_ASSERT_EQUAL_UINT32(8U, probe.calls);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_BOOT_ID, probe.last.status);
    (void)odx_mock_pipe_pop(&g_cp.bus.pipe_b_to_a, wire, sizeof(wire));

    probe.relaunch_sess = &g_cp.host;
    probe.relaunch_cmd = 0x0035U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_session_exec_sbo(&g_cp.host, 0x0034U, NULL, 0U, 500U, on_txn_done_probe, &probe, NULL));
    pump_pair(&g_cp);
    TEST_ASSERT_EQUAL_UINT32(10U, probe.calls);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, probe.last.status);
    TEST_ASSERT_EQUAL_UINT16(0x0035U, probe.last.cmd_id);
}

static odx_status_t oversize_schema_cb(void *ctx, uint16_t sid, uint8_t *out, uint16_t *out_len) {
    (void)ctx;
    (void)sid;
    (void)out;
    *out_len = ODX_DEFAULT_MAX_PAYLOAD + 1U;
    return ODX_OK;
}

static odx_status_t stub_blob_chunk(void *ctx, uint32_t off, const uint8_t *d, uint16_t l) {
    (void)ctx;
    (void)off;
    (void)d;
    (void)l;
    return ODX_OK;
}

void test_pipe_null_callbacks_and_boundary_branches(void) {
    odx_app_callbacks_t ec;
    memset(&ec, 0, sizeof(ec));
    odx_session_cfg_t cfg = {&g_cp.bus.pipe_io_a,
                             &g_cp.bus.ctx_a,
                             &ec,
                             &g_cp.node_app,
                             g_cp.node_rx,
                             sizeof(g_cp.node_rx),
                             g_cp.node_tx,
                             sizeof(g_cp.node_tx),
                             10U,
                             0xAAAA5555U,
                             1U,
                             50U,
                             20U,
                             20U,
                             20U,
                             0U,
                             false,
                             NULL,
                             0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&g_cp.node, &cfg));

    uint8_t wire[ODX_DEFAULT_FRAME_SIZE];
    uint16_t wlen = 0U;
    odx_hdr_t h = {ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_CMD_EXEC, 1U, 0U, 0x11223344U, 100U, 1U, 1U, 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, NULL, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, wlen));
    h.msg_type = ODX_MSG_CMD_PREPARE;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, NULL, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, wlen));
    h.msg_type = ODX_MSG_CMD_EXEC;
    h.schema_or_cmd = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, NULL, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, wlen));

    h.schema_or_cmd = 1U;
    h.seq_or_req_id = 101U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, NULL, wire, sizeof(wire), &wlen, NULL));
    wire[wlen - 1U] ^= 0xFFU;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, wlen));
    h.node_id = 99U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, NULL, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, wlen));
    h.node_id = 1U;

    h.msg_type = ODX_MSG_SCHEMA_REQ;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, NULL, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, wlen));
    ec.on_schema_read = oversize_schema_cb;
    h.seq_or_req_id = 102U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, NULL, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, wlen));
    h.msg_type = ODX_MSG_SCHEMA_RESP;
    h.seq_or_req_id = 103U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, NULL, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, wlen));

    g_cp.node.sbo_armed = true;
    g_cp.node.sbo_cmd_id = 5U;
    g_cp.node.sbo_token = 0x1234ULL;
    g_cp.node.sbo_armed_ms = g_cp.bus.now_ms;
    uint8_t tb[8];
    odx_le_write_u64(tb, 0x1234ULL);
    h.msg_type = ODX_MSG_CMD_COMMIT;
    h.seq_or_req_id = 104U;
    h.schema_or_cmd = 5U;
    h.payload_len = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, tb, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, wlen));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_exec(&g_cp.node, 1U, NULL, 0U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_session_poll(&g_cp.node, 50U));
    g_cp.node.hb_waiting_ack = true;
    g_cp.node.hb_last_tx_ms = 50U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_session_poll(&g_cp.node, 80U));

    ec.on_blob_chunk = stub_blob_chunk;
    uint8_t pl_b[12] = {4U, 0, 0, 0, 0xA0U, 0, 0, 0, 0U, 0, 0, 0};
    uint32_t crc4 = odx_crc32c(pl_b, 4U);
    odx_le_write_u32(&pl_b[4], crc4);
    h.msg_type = ODX_MSG_BLOB_START;
    h.seq_or_req_id = 110U;
    h.schema_or_cmd = 1U;
    h.payload_len = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, pl_b, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, wlen));
    h.msg_type = ODX_MSG_BLOB_FINISH;
    h.seq_or_req_id = 111U;
    h.schema_or_cmd = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, pl_b, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, wlen));
    uint8_t ch4[12] = {0, 0, 0, 0, 4, 0, 0, 0, 4, 0, 0, 0};
    h.msg_type = ODX_MSG_BLOB_CHUNK;
    h.seq_or_req_id = 112U;
    h.schema_or_cmd = 1U;
    h.payload_len = 12U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, ch4, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, wlen));
    h.msg_type = ODX_MSG_BLOB_FINISH;
    h.seq_or_req_id = 113U;
    h.payload_len = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, pl_b, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, wlen));
    h.msg_type = ODX_MSG_BLOB_ABORT;
    h.seq_or_req_id = 114U;
    h.payload_len = 4U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, ch4, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, wlen));

    /* NULL callbacks during bad_node, hb timeout, reboot+blob_rx active, SBO commit, + ec
     * on_blob_chunk==NULL */
    ec.on_blob_chunk = NULL;
    h.msg_type = ODX_MSG_BLOB_START;
    h.seq_or_req_id = 115U;
    h.payload_len = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, pl_b, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, wlen));
    h.msg_type = ODX_MSG_BLOB_CHUNK;
    h.seq_or_req_id = 116U;
    h.payload_len = 12U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, ch4, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, wlen));
    /* Reboot with active blob_rx + empty_cbs (on_blob_abort==NULL && on_peer_reboot==NULL) */
    h.msg_type = ODX_MSG_BLOB_START;
    h.seq_or_req_id = 117U;
    h.payload_len = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, pl_b, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, wlen));
    h.boot_id = 0x55556666U;
    h.msg_type = ODX_MSG_HEARTBEAT;
    h.seq_or_req_id = 118U;
    h.payload_len = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, NULL, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, wlen));

    /* Switch callbacks to NULL for bad_node, hb timeout, and SBO commit */
    g_cp.node.cfg.callbacks = NULL;
    h.node_id = 99U;
    h.seq_or_req_id = 119U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, NULL, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, wlen));
    g_cp.node.hb_waiting_ack = true;
    g_cp.node.hb_last_tx_ms = 80U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_session_poll(&g_cp.node, 110U));
    g_cp.node.sbo_armed = true;
    g_cp.node.sbo_cmd_id = 5U;
    g_cp.node.sbo_token = 0x1234ULL;
    g_cp.node.sbo_armed_ms = 110U;
    h.node_id = 1U;
    h.msg_type = ODX_MSG_CMD_COMMIT;
    h.seq_or_req_id = 120U;
    h.schema_or_cmd = 5U;
    h.payload_len = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, tb, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, wlen));

    /* client_txn ACK finishing after pending_req overwritten by schema_req (pending_req.req_id !=
     * active_req_id) */
    uint32_t creq = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_exec(&g_cp.node, 1U, NULL, 0U, 500U, NULL, NULL, &creq));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_schema_req(&g_cp.node, 1U, NULL));
    h.msg_type = ODX_MSG_ACK;
    h.flags = ODX_FLAG_IS_RESPONSE;
    h.seq_or_req_id = creq;
    h.schema_or_cmd = 1U;
    h.payload_len = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, NULL, wire, sizeof(wire), &wlen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&g_cp.node, wire, wlen));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_pipe_client_exec_and_sbo_automation);
    RUN_TEST(test_pipe_null_callbacks_and_boundary_branches);
    return UNITY_END();
}
