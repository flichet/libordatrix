/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/ordatrix.h"
#include "mock_io.h"
#include "unity.h"

#include <string.h>

#define TEST_BLOB_2MB (2U * 1024U * 1024U)

static uint8_t s_blob_src[TEST_BLOB_2MB];
static uint8_t s_blob_dst[TEST_BLOB_2MB];

typedef struct {
    odx_schema_desc_t v1;
    odx_schema_desc_t v2;
    bool blob_started;
    bool blob_finished;
    bool blob_aborted;
    uint32_t blob_expected_sz;
    uint32_t blob_finished_crc;
    odx_status_t last_abort_reason;
    uint32_t blob_max_dst;
} node_state_t;

typedef struct {
    odx_schema_desc_t cached_v1;
    odx_field_desc_t fields_v1[ODX_SCHEMA_MAX_FIELDS];
    bool has_v1;
    odx_schema_desc_t cached_v2;
    odx_field_desc_t fields_v2[ODX_SCHEMA_MAX_FIELDS];
    bool has_v2;
    uint32_t v1_decoded_cnt;
    uint32_t v2_decoded_cnt;
    uint16_t last_v1_u16;
    float last_v1_f32;
    double last_v2_f64;
    uint8_t last_resp_type;
    uint16_t last_nack_reason;
    uint32_t schema_resp_calls;
    uint32_t comm_errors;
    odx_status_t last_comm_err;
} host_state_t;

typedef struct {
    odx_mock_bus_t bus;
    odx_session_t node_pipe;
    odx_session_t host_pipe;
    odx_dgram_tx_t node_dgram;
    odx_dgram_rx_t host_dgram;
    uint8_t n_rx[ODX_SESSION_MIN_RX_BUF];
    uint8_t n_tx[ODX_SESSION_MIN_TX_BUF * 2U];
    uint8_t h_rx[ODX_SESSION_MIN_RX_BUF];
    uint8_t h_tx[ODX_SESSION_MIN_TX_BUF * 2U];
    uint8_t dgram_tx_buf[ODX_DEFAULT_FRAME_SIZE];
    node_state_t ns;
    host_state_t hs;
    odx_app_callbacks_t n_cbs;
    odx_app_callbacks_t h_cbs;
} blob_test_rig_t;

static blob_test_rig_t g_rig;

static odx_status_t node_on_schema_read(void *app_ctx, uint16_t schema_id, uint8_t *out, uint16_t *out_len) {
    node_state_t *st = (node_state_t *)app_ctx;
    const odx_schema_desc_t *src =
        (schema_id == st->v1.schema_id) ? &st->v1 : ((schema_id == st->v2.schema_id) ? &st->v2 : NULL);
    if (src == NULL) { return ODX_ERR_SCHEMA_UNKNOWN; }
    size_t written = 0U;
    odx_status_t rc = odx_schema_encode_cbor(src, out, *out_len, &written);
    if (rc == ODX_OK) { *out_len = (uint16_t)written; }
    return rc;
}

static odx_status_t node_on_blob_start(void *app_ctx, uint16_t blob_type, uint32_t total_size, uint32_t expected_crc) {
    (void)blob_type;
    (void)expected_crc;
    node_state_t *st = (node_state_t *)app_ctx;
    if (total_size > st->blob_max_dst) { return ODX_ERR_BUFFER_TOO_SMALL; }
    st->blob_started = true;
    st->blob_finished = false;
    st->blob_aborted = false;
    st->blob_expected_sz = total_size;
    return ODX_OK;
}

static odx_status_t node_on_blob_chunk(void *app_ctx, uint32_t offset, const uint8_t *data, uint16_t len) {
    node_state_t *st = (node_state_t *)app_ctx;
    if (((uint64_t)offset + len) > st->blob_max_dst) { return ODX_ERR_BUFFER_TOO_SMALL; }
    memcpy(s_blob_dst + offset, data, len);
    return ODX_OK;
}

static odx_status_t node_on_blob_finish(void *app_ctx, uint16_t blob_type, uint32_t total_size, uint32_t actual_crc) {
    (void)blob_type;
    (void)total_size;
    node_state_t *st = (node_state_t *)app_ctx;
    st->blob_finished = true;
    st->blob_finished_crc = actual_crc;
    return ODX_OK;
}

static void node_on_blob_abort(void *app_ctx, uint16_t blob_type, odx_status_t reason) {
    (void)blob_type;
    node_state_t *st = (node_state_t *)app_ctx;
    st->blob_aborted = true;
    st->last_abort_reason = reason;
}

static void host_on_schema_resp(void *app_ctx, const odx_hdr_t *hdr, const uint8_t *payload, uint16_t len) {
    host_state_t *hs = (host_state_t *)app_ctx;
    hs->schema_resp_calls++;
    odx_field_desc_t tmp[ODX_SCHEMA_MAX_FIELDS];
    odx_schema_desc_t parsed;
    if (odx_schema_decode_cbor(payload, len, tmp, ODX_SCHEMA_MAX_FIELDS, &parsed) != ODX_OK) { return; }
    if (!hs->has_v1 && (hdr->schema_or_cmd == parsed.schema_id)) {
        memcpy(hs->fields_v1, tmp, sizeof(odx_field_desc_t) * parsed.field_count);
        hs->cached_v1 = parsed;
        hs->cached_v1.fields = hs->fields_v1;
        hs->has_v1 = true;
    } else if (hdr->schema_or_cmd == parsed.schema_id) {
        memcpy(hs->fields_v2, tmp, sizeof(odx_field_desc_t) * parsed.field_count);
        hs->cached_v2 = parsed;
        hs->cached_v2.fields = hs->fields_v2;
        hs->has_v2 = true;
    }
}

static void host_on_telemetry(void *app_ctx, const odx_hdr_t *hdr, const uint8_t *rec, uint16_t rec_sz) {
    host_state_t *hs = (host_state_t *)app_ctx;
    odx_field_val_t val;
    uint16_t idx = 0U;
    if (hs->has_v1 && (hdr->schema_or_cmd == hs->cached_v1.schema_id)) {
        if ((odx_schema_find_field(&hs->cached_v1, "seq_cnt", &idx) == ODX_OK) &&
            (odx_schema_read_field(&hs->cached_v1, idx, rec, rec_sz, &val) == ODX_OK)) {
            hs->last_v1_u16 = (uint16_t)val.v.u64;
        }
        if ((odx_schema_find_field(&hs->cached_v1, "temp", &idx) == ODX_OK) &&
            (odx_schema_read_field(&hs->cached_v1, idx, rec, rec_sz, &val) == ODX_OK)) {
            hs->last_v1_f32 = val.v.f32;
        }
        hs->v1_decoded_cnt++;
    } else if (hs->has_v2 && (hdr->schema_or_cmd == hs->cached_v2.schema_id)) {
        if ((odx_schema_find_field(&hs->cached_v2, "energy", &idx) == ODX_OK) &&
            (odx_schema_read_field(&hs->cached_v2, idx, rec, rec_sz, &val) == ODX_OK)) {
            hs->last_v2_f64 = val.v.f64;
        }
        hs->v2_decoded_cnt++;
    }
}

static void host_on_response(void *app_ctx, const odx_hdr_t *hdr, const uint8_t *payload, uint16_t len) {
    host_state_t *hs = (host_state_t *)app_ctx;
    hs->last_resp_type = hdr->msg_type;
    if ((hdr->msg_type == ODX_MSG_NACK) && (len == ODX_NACK_PAYLOAD_SIZE)) {
        hs->last_nack_reason = odx_le_read_u16(&payload[0]);
    }
}

static void host_on_comm_error(void *app_ctx, odx_status_t err, const odx_hdr_t *hdr) {
    (void)hdr;
    host_state_t *hs = (host_state_t *)app_ctx;
    hs->comm_errors++;
    hs->last_comm_err = err;
}

static void pump_pipe(blob_test_rig_t *r) {
    uint8_t buf[1500];
    for (int i = 0; i < 8; ++i) {
        size_t n1 = odx_mock_pipe_pop(&r->bus.pipe_a_to_b, buf, sizeof(buf));
        if (n1 > 0U) { (void)odx_session_feed(&r->host_pipe, buf, n1); }
        size_t n2 = odx_mock_pipe_pop(&r->bus.pipe_b_to_a, buf, sizeof(buf));
        if (n2 > 0U) { (void)odx_session_feed(&r->node_pipe, buf, n2); }
        (void)odx_session_poll(&r->node_pipe, r->bus.now_ms);
        (void)odx_session_poll(&r->host_pipe, r->bus.now_ms);
        if ((n1 == 0U) && (n2 == 0U) && (r->node_pipe.tx_count == 0U) && (r->host_pipe.tx_count == 0U)) { break; }
    }
}

void setUp(void) {
    memset(&g_rig, 0, sizeof(g_rig));
    odx_mock_bus_init(&g_rig.bus, false);
    static const odx_field_desc_t v1_fields[3] = {
        {1U, ODX_FIELD_U16, 0U, 0U, 2U, "seq_cnt"},
        {2U, ODX_FIELD_I16, 0U, 2U, 2U, "bias"},
        {3U, ODX_FIELD_F32, 0U, 4U, 4U, "temp"},
    };
    static const odx_field_desc_t v2_fields[6] = {
        {1U, ODX_FIELD_U16, 0U, 0U, 2U, "seq_cnt"},     {2U, ODX_FIELD_I16, 0U, 2U, 2U, "bias"},
        {3U, ODX_FIELD_F32, 0U, 4U, 4U, "temp"},        {4U, ODX_FIELD_F64, 0U, 8U, 8U, "energy"},
        {5U, ODX_FIELD_BITMASK, 0U, 16U, 4U, "status"}, {6U, ODX_FIELD_BYTES, 0U, 20U, 4U, "tag"},
    };
    (void)odx_schema_init(&g_rig.ns.v1, 8U, v1_fields, 3U);
    (void)odx_schema_init(&g_rig.ns.v2, 24U, v2_fields, 6U);
    g_rig.ns.blob_max_dst = TEST_BLOB_2MB;
    g_rig.n_cbs.on_schema_read = node_on_schema_read;
    g_rig.n_cbs.on_blob_start = node_on_blob_start;
    g_rig.n_cbs.on_blob_chunk = node_on_blob_chunk;
    g_rig.n_cbs.on_blob_finish = node_on_blob_finish;
    g_rig.n_cbs.on_blob_abort = node_on_blob_abort;
    g_rig.h_cbs.on_schema_resp = host_on_schema_resp;
    g_rig.h_cbs.on_telemetry = host_on_telemetry;
    g_rig.h_cbs.on_response = host_on_response;
    g_rig.h_cbs.on_comm_error = host_on_comm_error;
    odx_session_cfg_t nc = {&g_rig.bus.pipe_io_a,
                            &g_rig.bus.ctx_a,
                            &g_rig.n_cbs,
                            &g_rig.ns,
                            g_rig.n_rx,
                            sizeof(g_rig.n_rx),
                            g_rig.n_tx,
                            sizeof(g_rig.n_tx),
                            1U,
                            0xAAAA1111U,
                            2U,
                            500U,
                            0U,
                            0U,
                            0U,
                            0U,
                            false,
                            NULL,
                            0U};
    odx_session_cfg_t hc = {&g_rig.bus.pipe_io_b,
                            &g_rig.bus.ctx_b,
                            &g_rig.h_cbs,
                            &g_rig.hs,
                            g_rig.h_rx,
                            sizeof(g_rig.h_rx),
                            g_rig.h_tx,
                            sizeof(g_rig.h_tx),
                            2U,
                            0xBBBB2222U,
                            1U,
                            500U,
                            0U,
                            0U,
                            0U,
                            0U,
                            false,
                            NULL,
                            0U};
    (void)odx_session_init(&g_rig.node_pipe, &nc);
    (void)odx_session_init(&g_rig.host_pipe, &hc);
    odx_dgram_tx_cfg_t utc = {&g_rig.bus.dgram_io_a,
                              &g_rig.bus.ctx_a,
                              g_rig.dgram_tx_buf,
                              sizeof(g_rig.dgram_tx_buf),
                              1U,
                              0xAAAA1111U,
                              500U,
                              0U,
                              0U};
    odx_dgram_rx_cfg_t urc = {&g_rig.bus.dgram_io_b, &g_rig.h_cbs, &g_rig.hs, 1U, 0U, NULL, 0U, 0U};
    (void)odx_dgram_tx_init(&g_rig.node_dgram, &utc);
    (void)odx_dgram_rx_init(&g_rig.host_dgram, &urc);
}

void tearDown(void) {}

static void test_schema_evolution_and_live_dgram_decode(void) {
    TEST_ASSERT_NOT_EQUAL_UINT16(0U, g_rig.ns.v1.schema_id);
    TEST_ASSERT_NOT_EQUAL_UINT16(0U, g_rig.ns.v2.schema_id);
    TEST_ASSERT_NOT_EQUAL_UINT16(g_rig.ns.v1.schema_id, g_rig.ns.v2.schema_id);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_schema_req(&g_rig.host_pipe, g_rig.ns.v1.schema_id, NULL));
    pump_pipe(&g_rig);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_schema_req(&g_rig.host_pipe, g_rig.ns.v2.schema_id, NULL));
    pump_pipe(&g_rig);
    TEST_ASSERT_TRUE(g_rig.hs.has_v1);
    TEST_ASSERT_TRUE(g_rig.hs.has_v2);
    TEST_ASSERT_EQUAL_UINT16(3U, g_rig.hs.cached_v1.field_count);
    TEST_ASSERT_EQUAL_UINT16(6U, g_rig.hs.cached_v2.field_count);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_schema_req(&g_rig.host_pipe, 0x9999U, NULL));
    pump_pipe(&g_rig);
    TEST_ASSERT_EQUAL_UINT8(ODX_MSG_NACK, g_rig.hs.last_resp_type);
    TEST_ASSERT_EQUAL_UINT16(ODX_NACK_SCHEMA_UNKNOWN, g_rig.hs.last_nack_reason);
    uint8_t r1[8];
    odx_le_write_u16(&r1[0], 42U);
    odx_le_write_i16(&r1[2], -120);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_f32_le_write(&r1[4], 36.5F));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_push_record(&g_rig.node_dgram, g_rig.ns.v1.schema_id, 100U, r1, 8U));
    uint8_t r2[24];
    memset(r2, 0, sizeof(r2));
    odx_le_write_u16(&r2[0], 99U);
    odx_le_write_i16(&r2[2], 300);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_f32_le_write(&r2[4], 41.25F));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_f64_le_write(&r2[8], 1234.5678));
    odx_le_write_u32(&r2[16], 0xCAFE0001U);
    const uint8_t tag[4] = {'A', 'B', 'C', 'D'};
    memcpy(&r2[20], tag, sizeof(tag));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_push_record(&g_rig.node_dgram, g_rig.ns.v2.schema_id, 110U, r2, 24U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_flush(&g_rig.node_dgram));
    uint8_t dgram[ODX_DEFAULT_FRAME_SIZE];
    uint16_t dlen = 0U;
    while (odx_mock_dgram_pop(&g_rig.bus.dgram_a_to_b, dgram, &dlen)) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&g_rig.host_dgram, dgram, dlen, 120U));
    }
    TEST_ASSERT_EQUAL_UINT32(1U, g_rig.hs.v1_decoded_cnt);
    TEST_ASSERT_EQUAL_UINT32(1U, g_rig.hs.v2_decoded_cnt);
    TEST_ASSERT_EQUAL_UINT16(42U, g_rig.hs.last_v1_u16);
    TEST_ASSERT_EQUAL_FLOAT(36.5F, g_rig.hs.last_v1_f32);
    TEST_ASSERT_EQUAL_DOUBLE(1234.5678, g_rig.hs.last_v2_f64);
    odx_le_write_u32(&r1[4], 0x7FC00000U);
    odx_field_val_t val;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, odx_schema_read_field(&g_rig.hs.cached_v1, 2U, r1, 8U, &val));
    uint32_t resp_before = g_rig.hs.schema_resp_calls;
    uint32_t err_before = g_rig.hs.comm_errors;
    const uint8_t bad_nan_cbor[5] = {0xFAU, 0x7FU, 0xC0U, 0x00U, 0x00U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_frame(&g_rig.node_pipe, ODX_MSG_SCHEMA_RESP, ODX_FLAG_IS_RESPONSE,
                                                           55U, 200U, g_rig.ns.v1.schema_id, bad_nan_cbor, 5U));
    pump_pipe(&g_rig);
    TEST_ASSERT_EQUAL_UINT32(resp_before, g_rig.hs.schema_resp_calls);
    TEST_ASSERT_EQUAL_UINT32(err_before + 1U, g_rig.hs.comm_errors);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_FINITE, g_rig.hs.last_comm_err);
    const uint8_t bad_syntax_cbor[3] = {0x9FU, 0x01U, 0x02U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_frame(&g_rig.node_pipe, ODX_MSG_SCHEMA_RESP, ODX_FLAG_IS_RESPONSE,
                                                           56U, 201U, g_rig.ns.v1.schema_id, bad_syntax_cbor, 3U));
    pump_pipe(&g_rig);
    TEST_ASSERT_EQUAL_UINT32(resp_before, g_rig.hs.schema_resp_calls);
    TEST_ASSERT_EQUAL_UINT32(err_before + 2U, g_rig.hs.comm_errors);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_SYNTAX, g_rig.hs.last_comm_err);
}

static int32_t sink_send_bytes(void *ctx, const uint8_t *data, uint16_t len) {
    (void)ctx;
    (void)data;
    return (int32_t)len;
}

static uint32_t sink_tick_ms(void *ctx) {
    (void)ctx;
    return 100U;
}

static void test_blob_2mb_transfer_and_negative_cases(void) {
    for (size_t i = 0U; i < TEST_BLOB_2MB; ++i) {
        s_blob_src[i] = (uint8_t)((i * 37U + (i >> 11U)) & 0xFFU);
    }
    memset(s_blob_dst, 0, sizeof(s_blob_dst));
    odx_blob_tx_t btx;
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_blob_tx_init(&btx, &g_rig.host_pipe, 0x0001U, s_blob_src, TEST_BLOB_2MB, ODX_BLOB_MAX_CHUNK_DATA));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_send_start(&btx, NULL));
    pump_pipe(&g_rig);
    TEST_ASSERT_TRUE(g_rig.ns.blob_started);
    while (btx.offset < btx.total_size) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_send_next_chunk(&btx, NULL));
        pump_pipe(&g_rig);
        TEST_ASSERT_EQUAL_UINT8(ODX_MSG_ACK, g_rig.hs.last_resp_type);
    }
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_send_finish(&btx, NULL));
    pump_pipe(&g_rig);
    TEST_ASSERT_TRUE(g_rig.ns.blob_finished);
    TEST_ASSERT_EQUAL_UINT8(ODX_MSG_ACK, g_rig.hs.last_resp_type);
    TEST_ASSERT_EQUAL_HEX32(odx_crc32c(s_blob_src, TEST_BLOB_2MB), g_rig.ns.blob_finished_crc);
    TEST_ASSERT_EQUAL_MEMORY(s_blob_src, s_blob_dst, TEST_BLOB_2MB);

    uint8_t small[64];
    memset(small, 0x5A, sizeof(small));
    uint32_t good_crc = odx_crc32c(small, sizeof(small));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_blob_start(&g_rig.host_pipe, 2U, 64U, good_crc, NULL));
    pump_pipe(&g_rig);
    small[0] ^= 0xFFU;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_blob_chunk(&g_rig.host_pipe, 2U, 0U, small, 64U, NULL));
    pump_pipe(&g_rig);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_blob_finish(&g_rig.host_pipe, 2U, 64U, good_crc, NULL));
    pump_pipe(&g_rig);
    TEST_ASSERT_EQUAL_UINT8(ODX_MSG_NACK, g_rig.hs.last_resp_type);
    TEST_ASSERT_EQUAL_UINT16(ODX_NACK_BLOB_CRC, g_rig.hs.last_nack_reason);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BLOB_CRC, g_rig.ns.last_abort_reason);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_blob_start(&g_rig.host_pipe, 2U, 64U, good_crc, NULL));
    pump_pipe(&g_rig);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_blob_chunk(&g_rig.host_pipe, 2U, 8U, small, 16U, NULL));
    pump_pipe(&g_rig);
    TEST_ASSERT_EQUAL_UINT8(ODX_MSG_NACK, g_rig.hs.last_resp_type);
    TEST_ASSERT_EQUAL_UINT16(ODX_NACK_BLOB_OFFSET, g_rig.hs.last_nack_reason);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_blob_start(&g_rig.host_pipe, 3U, 64U, good_crc, NULL));
    pump_pipe(&g_rig);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_blob_abort(&g_rig.host_pipe, 3U, ODX_ERR_REJECTED, NULL));
    pump_pipe(&g_rig);
    TEST_ASSERT_TRUE(g_rig.ns.blob_aborted);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, g_rig.ns.last_abort_reason);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_blob_start(&g_rig.host_pipe, 4U, 64U, good_crc, NULL));
    pump_pipe(&g_rig);
    g_rig.ns.blob_aborted = false;
    g_rig.host_pipe.cfg.boot_id = 0x99998888U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_heartbeat(&g_rig.host_pipe, NULL));
    pump_pipe(&g_rig);
    TEST_ASSERT_TRUE(g_rig.ns.blob_aborted);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_BOOT_ID, g_rig.ns.last_abort_reason);

    static uint8_t rx4k[2U * ODX_MAX_FRAME_SIZE], tx4k[ODX_MAX_FRAME_SIZE];
    odx_pipe_io_t sio = {sink_send_bytes, sink_tick_ms, NULL};
    odx_session_t s4k;
    odx_session_cfg_t c4k = {
        &sio, NULL, &g_rig.h_cbs, &g_rig.hs, rx4k, sizeof(rx4k),       tx4k,  sizeof(tx4k), 2U, 0x33445566U,
        1U,   500U, 0U,           0U,        0U,   ODX_MAX_FRAME_SIZE, false, NULL,         0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&s4k, &c4k));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_configure_mtu(&s4k, ODX_MAX_FRAME_SIZE, ODX_CRC8_FAST, false));
    TEST_ASSERT_EQUAL_UINT16(4071U, s4k.effective_max_payload);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_init(&btx, &s4k, 5U, s_blob_src, 4063U, 4063U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_send_next_chunk(&btx, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_configure_mtu(&s4k, ODX_MAX_FRAME_SIZE, ODX_CRC16_K4, false));
    TEST_ASSERT_EQUAL_UINT16(4069U, s4k.effective_max_payload);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_init(&btx, &s4k, 6U, s_blob_src, 4061U, 4061U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_tx_send_next_chunk(&btx, NULL));
}

#pragma pack(push, 1)
typedef struct {
    uint16_t seq_cnt;
    int16_t bias;
    float temp;
    uint32_t flags;
    uint8_t tag[4];
} decl_sample_t;
#pragma pack(pop)

ODX_FIELD_ASSERT(decl_sample_t, seq_cnt, ODX_FIELD_U16);
ODX_FIELD_ASSERT(decl_sample_t, bias, ODX_FIELD_I16);
ODX_FIELD_ASSERT(decl_sample_t, temp, ODX_FIELD_F32);
ODX_FIELD_ASSERT(decl_sample_t, flags, ODX_FIELD_BITMASK);
ODX_FIELD_ASSERT(decl_sample_t, tag, ODX_FIELD_BYTES);

typedef struct {
    uint16_t seq_cnt;
    uint16_t bias;
} decl_dup_sample_t;

static void test_schema_declarative_macros_and_push_struct(void) {
    static const odx_field_desc_t decl_fields[5] = {
        ODX_FIELD(decl_sample_t, seq_cnt, 1U, ODX_FIELD_U16),
        ODX_FIELD(decl_sample_t, bias, 2U, ODX_FIELD_I16),
        ODX_FIELD(decl_sample_t, temp, 3U, ODX_FIELD_F32),
        ODX_FIELD_NAMED(decl_sample_t, flags, 4U, ODX_FIELD_BITMASK, "status_bits"),
        ODX_FIELD(decl_sample_t, tag, 5U, ODX_FIELD_BYTES),
    };
    odx_schema_desc_t decl_schema;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, ODX_SCHEMA_INIT_FOR(&decl_schema, decl_sample_t, decl_fields));
    TEST_ASSERT_EQUAL_UINT16((uint16_t)sizeof(decl_sample_t), decl_schema.rec_size);
    TEST_ASSERT_EQUAL_UINT16(5U, decl_schema.field_count);
    TEST_ASSERT_EQUAL_UINT16(odx_schema_compute_id((uint16_t)sizeof(decl_sample_t), decl_fields, 5U),
                             decl_schema.schema_id);

    static const odx_field_desc_t dup_fields[2] = {
        ODX_FIELD(decl_dup_sample_t, seq_cnt, 7U, ODX_FIELD_U16),
        ODX_FIELD(decl_dup_sample_t, bias, 7U, ODX_FIELD_U16),
    };
    odx_schema_desc_t bad_schema;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_INVALID, ODX_SCHEMA_INIT_FOR(&bad_schema, decl_dup_sample_t, dup_fields));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_schema_init(NULL, 4U, dup_fields, 2U));

    g_rig.ns.v1 = decl_schema;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_schema_req(&g_rig.host_pipe, decl_schema.schema_id, NULL));
    pump_pipe(&g_rig);
    TEST_ASSERT_TRUE(g_rig.hs.has_v1);
    TEST_ASSERT_EQUAL_UINT16(decl_schema.schema_id, g_rig.hs.cached_v1.schema_id);
    TEST_ASSERT_EQUAL_UINT16(5U, g_rig.hs.cached_v1.field_count);

    decl_sample_t s;
    s.seq_cnt = 123U;
    s.bias = -77;
    s.temp = 44.5F;
    s.flags = 0xA5A50001U;
    memcpy(s.tag, "ODX1", 4U);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, ODX_DGRAM_PUSH_STRUCT(&g_rig.node_dgram, decl_schema.schema_id, 900U, &s));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_flush(&g_rig.node_dgram));

    uint8_t dgram[ODX_DEFAULT_FRAME_SIZE];
    uint16_t dlen = 0U;
    TEST_ASSERT_TRUE(odx_mock_dgram_pop(&g_rig.bus.dgram_a_to_b, dgram, &dlen));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&g_rig.host_dgram, dgram, dlen, 910U));
    TEST_ASSERT_EQUAL_UINT32(1U, g_rig.hs.v1_decoded_cnt);
    TEST_ASSERT_EQUAL_UINT16(123U, g_rig.hs.last_v1_u16);
    TEST_ASSERT_EQUAL_FLOAT(44.5F, g_rig.hs.last_v1_f32);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_schema_evolution_and_live_dgram_decode);
    RUN_TEST(test_blob_2mb_transfer_and_negative_cases);
    RUN_TEST(test_schema_declarative_macros_and_push_struct);
    return UNITY_END();
}
