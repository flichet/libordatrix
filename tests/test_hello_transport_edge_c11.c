/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include <string.h>
#include "mock_io.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_xfer.h"
#include "ordatrix/ordatrix.h"

void setUp(void) {}

void tearDown(void) {}

static void sd_hello_cb(void *ctx, odx_status_t st, const odx_link_hello_info_t *info) {
    (void)info;
    *(odx_status_t *)ctx = st;
}

static int32_t sd2_fail_Rc = -1;

static int32_t sd2_dgram_send(void *c, const uint8_t *f, uint16_t l) {
    (void)c;
    (void)f;
    return (sd2_fail_Rc < 0) ? sd2_fail_Rc : (int32_t)l;
}

static int32_t sd2_pipe_send(void *c, const uint8_t *d, uint16_t l) {
    (void)c;
    (void)d;
    return (int32_t)l;
}

static bool sd2_tr_ok_v = false;

static int32_t sd2_tr_fail_rel(void *c, const uint8_t *d, uint16_t l) {
    (void)c;
    (void)d;
    return sd2_tr_ok_v ? (int32_t)l : (int32_t)ODX_ERR_IO;
}

static bool sd2_ready_v = false;

static bool sd2_tr_ready(void *c) {
    (void)c;
    return sd2_ready_v;
}

void test_hello_dgram_and_transport_matrix(void) {
    static uint8_t utx[512], trx[1024], ttx[512], rxb[256], reasm[256];
    odx_link_entry_t ent[2];
    odx_link_rx_sample_t rxc[2];
    const odx_dgram_io_t dio = {sd2_dgram_send, NULL, NULL};
    const odx_pipe_io_t pio = {sd2_pipe_send, NULL, NULL};
    odx_transport_t tr;
    memset(&tr, 0, sizeof(tr));
    tr.send_reliable = sd2_tr_fail_rel;
    tr.is_ready = sd2_tr_ready;
    odx_link_t lnk;
    odx_link_cfg_t cfg;

    /* Hello local_caps clamp (dgram_tx_buf_cap, CRC16_K4 hd_cap), hello cmd/resp error paths */
    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.dgram_io = &dio;
    cfg.dgram_tx_buf = utx;
    cfg.dgram_tx_buf_cap = sizeof(utx);
    cfg.pipe_io = &pio;
    cfg.pipe_rx_buf = trx;
    cfg.pipe_rx_buf_cap = sizeof(trx);
    cfg.pipe_tx_buf = ttx;
    cfg.pipe_tx_buf_cap = sizeof(ttx);
    cfg.entries = ent;
    cfg.entries_cap = 2U;
    cfg.rx_cache = rxc;
    cfg.rx_cache_cap = 2U;
    cfg.dgram_max_frame = 256U;
    cfg.pipe_max_frame = 512U;
    cfg.crc_profile = ODX_CRC16_K4;
    cfg.strict_hd6 = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    lnk.cfg.dgram_tx_buf_cap = 128U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&lnk, 50U, sd_hello_cb, NULL));
    /* Configure non-unified DGRAM-only link */
    cfg.pipe_io = NULL;
    cfg.pipe_rx_buf = NULL;
    cfg.pipe_tx_buf = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));

    /* Minimal frame unified connect where CBOR > hello_budget with and without local_dgram_ep +
     * ready=false */
    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.transport = &tr;
    cfg.pipe_rx_buf = trx;
    cfg.pipe_rx_buf_cap = sizeof(trx);
    cfg.pipe_tx_buf = ttx;
    cfg.pipe_tx_buf_cap = sizeof(ttx);
    cfg.dgram_tx_buf = utx;
    cfg.dgram_tx_buf_cap = sizeof(utx);
    cfg.pipe_max_frame = ODX_MIN_FRAME_SIZE;
    cfg.dgram_max_frame = ODX_MIN_FRAME_SIZE;
    cfg.entries = ent;
    cfg.entries_cap = 2U;
    sd2_ready_v = false;
    sd2_tr_ok_v = true;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&lnk, 50U, sd_hello_cb, NULL));
    sd2_tr_ok_v = false;
    cfg.local_dgram_ep = 9U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_link_connect_async(&lnk, 50U, sd_hello_cb, NULL));

    /* Hello cmd & resp crc > uint32 max + invalid peer_pipe_mtu via wire hello */
    uint8_t hc[96];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, hc, sizeof(hc));
    (void)odx_cbor_enc_map(&enc, 2U);
    (void)odx_cbor_enc_cstr(&enc, "dgram_ep");
    (void)odx_cbor_enc_uint(&enc, 1U);
    (void)odx_cbor_enc_cstr(&enc, "crc");
    (void)odx_cbor_enc_uint(&enc, 0x100000000ULL);
    TEST_ASSERT_NOT_EQUAL_INT32(
        ODX_OK, lnk.pipe_cbs.on_cmd_exec(&lnk, ODX_LINK_SYS_HELLO, hc, (uint16_t)odx_cbor_enc_size(&enc)));

    /* Clockless first_poll with active pending_schema/tx_xfer/pending_singles + duplicate buf_bind
     * + dgram_poll IO fail */
    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.dgram_io = &dio;
    cfg.dgram_tx_buf = utx;
    cfg.dgram_tx_buf_cap = sizeof(utx);
    cfg.pipe_io = &pio;
    cfg.pipe_rx_buf = trx;
    cfg.pipe_rx_buf_cap = sizeof(trx);
    cfg.pipe_tx_buf = ttx;
    cfg.pipe_tx_buf_cap = sizeof(ttx);
    cfg.entries = ent;
    cfg.entries_cap = 2U;
    cfg.dgram_flush_interval_ms = 0U;
    cfg.dgram_max_frame = 64U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    int32_t s0 = 1;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_buf_bind(&lnk, 10U, "b1", rxb, 16U, ODX_RW, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_buf_bind(&lnk, 10U, "b2", rxb, 16U, ODX_RW, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_i32(&lnk, 11U, "s1", &s0, 1U));
    lnk.pending_schema_kind = 1U;
    lnk.tx_xfer.active = true;
    lnk.pending_singles[0].active = true;
    lnk.pending_singles[0].req_id = 1U;
    lnk.pending_singles[0].timeout_ms = 5U;
    uint8_t big_rec[40] = {0};
    sd2_fail_Rc = (int32_t)ODX_ERR_IO;
    (void)odx_dgram_push_record(&lnk.dgram_tx, 11U, 1U, big_rec, sizeof(big_rec));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_link_poll(&lnk, 5U));

    /* Dgram frag bad headers + interrupted frag + wrong dst_node_id with NULL callbacks + tx flush
     * fail */
    odx_dgram_tx_t dtx;
    odx_dgram_tx_cfg_t tcfg;
    memset(&tcfg, 0, sizeof(tcfg));
    tcfg.io = &dio;
    tcfg.tx_buf = utx;
    tcfg.tx_buf_cap = sizeof(utx);
    tcfg.node_id = 1U;
    tcfg.boot_id = 1U;
    tcfg.max_frame_size = 64U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_init(&dtx, &tcfg));
    uint8_t d4[4] = {1U, 2U, 3U, 4U};
    sd2_fail_Rc = (int32_t)ODX_ERR_TX_BUSY;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_push_record(&dtx, 10U, 1U, d4, 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_dgram_push_record(&dtx, 11U, 1U, d4, 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_dgram_tx_configure_mtu(&dtx, 64U, ODX_CRC32C, false));

    odx_dgram_rx_t drx;
    odx_dgram_rx_cfg_t rcfg;
    memset(&rcfg, 0, sizeof(rcfg));
    rcfg.reasm_buf = reasm;
    rcfg.reasm_buf_cap = sizeof(reasm);
    rcfg.max_frame_size = 64U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_init(&drx, &rcfg));
    odx_dgram_rx_set_local_node_id(&drx, 2U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_rx_configure_mtu(&drx, 0U, (odx_crc_profile_t)99, false));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_rx_configure_mtu(&drx, 10U, ODX_CRC32C, false));
    uint8_t fr[128], fp[48] = {0};
    odx_hdr_t dh = {0};
    uint16_t dfl = 0U;
    dh.magic = ODX_FRAME_MAGIC;
    dh.proto_ver = ODX_PROTO_VERSION;
    dh.msg_type = ODX_MSG_TELEMETRY_FRAG;
    dh.node_id = 1U;
    dh.boot_id = 1U;
    dh.tick_ms = 1U;
    dh.schema_or_cmd = 10U;
    dh.payload_len = 16U;
    dh.seq_or_req_id = 1U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 64U, &dh, fp, fr, sizeof(fr), &dfl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_dgram_feed(&drx, fr, dfl, 1U)); /* total_size == 0 */
    odx_le_write_u32(&fp[0], 1U);
    odx_le_write_u16(&fp[4], 40U);
    odx_le_write_u16(&fp[6], 0U);
    odx_le_write_u16(&fp[8], 2U);
    dh.payload_len = 36U;
    dh.seq_or_req_id = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 64U, &dh, fp, fr, sizeof(fr), &dfl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&drx, fr, dfl, 1U));
    dh.schema_or_cmd = 11U;
    dh.seq_or_req_id = 3U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 64U, &dh, fp, fr, sizeof(fr), &dfl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_dgram_feed(&drx, fr, dfl, 1U)); /* schema mismatch */
    odx_le_write_u32(&fp[0], 2U);
    dh.schema_or_cmd = 10U;
    dh.seq_or_req_id = 4U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 64U, &dh, fp, fr, sizeof(fr), &dfl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&drx, fr, dfl, 1U)); /* incomplete_frags++ */
    dh.msg_type = ODX_MSG_TELEMETRY_BATCH;
    dh.payload_len = 8U;
    dh.seq_or_req_id = 5U;
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_encode_addressed(ODX_CHANNEL_DGRAM, 64U, &dh, 99U, fp, fr, sizeof(fr), &dfl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&drx, fr, dfl, 1U));

    /* Hello wire negotiation resp: invalid peer_pipe_mtu, CRC16_K4 vs CRC32C strict_hd6 clamp,
     * rx_cache evict order, SBO/reboot NULL cbs */
    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.dgram_io = &dio;
    cfg.dgram_tx_buf = utx;
    cfg.dgram_tx_buf_cap = sizeof(utx);
    cfg.pipe_io = &pio;
    cfg.pipe_rx_buf = trx;
    cfg.pipe_rx_buf_cap = sizeof(trx);
    cfg.pipe_tx_buf = ttx;
    cfg.pipe_tx_buf_cap = sizeof(ttx);
    cfg.entries = ent;
    cfg.entries_cap = 2U;
    cfg.rx_cache = rxc;
    cfg.rx_cache_cap = 2U;
    cfg.pipe_max_frame = 512U;
    cfg.dgram_max_frame = 256U;
    cfg.crc_profile = ODX_CRC16_K4;
    sd2_fail_Rc = 0;
    odx_status_t hst2 = ODX_OK;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&lnk, 100U, sd_hello_cb, &hst2));
    odx_cbor_enc_init(&enc, hc, sizeof(hc));
    (void)odx_cbor_enc_map(&enc, 6U);
    (void)odx_cbor_enc_cstr(&enc, "node_id");
    (void)odx_cbor_enc_uint(&enc, 2U);
    (void)odx_cbor_enc_cstr(&enc, "dgram_ep");
    (void)odx_cbor_enc_uint(&enc, 1U);
    (void)odx_cbor_enc_cstr(&enc, "dgram_mtu");
    (void)odx_cbor_enc_uint(&enc, 1024U);
    (void)odx_cbor_enc_cstr(&enc, "pipe_mtu");
    (void)odx_cbor_enc_uint(&enc, 10U);
    (void)odx_cbor_enc_cstr(&enc, "crc");
    (void)odx_cbor_enc_uint(&enc, ODX_CRC16_K4);
    (void)odx_cbor_enc_cstr(&enc, "strict_hd6");
    (void)odx_cbor_enc_uint(&enc, 0U);
    odx_hdr_t hh = {ODX_FRAME_MAGIC,           ODX_PROTO_VERSION,
                    ODX_MSG_SCHEMA_RESP,       2U,
                    ODX_FLAG_IS_RESPONSE,      20U,
                    lnk.pending_schema_req_id, 1U,
                    ODX_LINK_SYS_HELLO,        (uint16_t)odx_cbor_enc_size(&enc)};
    uint8_t hfr[192];
    uint16_t hfl = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 512U, &hh, hc, hfr, sizeof(hfr), &hfl, NULL));
    lnk.session.pending_req.active = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, hfr, hfl));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&lnk, 100U, sd_hello_cb, &hst2));
    odx_cbor_enc_init(&enc, hc, sizeof(hc));
    (void)odx_cbor_enc_map(&enc, 6U);
    (void)odx_cbor_enc_cstr(&enc, "node_id");
    (void)odx_cbor_enc_uint(&enc, 2U);
    (void)odx_cbor_enc_cstr(&enc, "dgram_ep");
    (void)odx_cbor_enc_uint(&enc, 1U);
    (void)odx_cbor_enc_cstr(&enc, "dgram_mtu");
    (void)odx_cbor_enc_uint(&enc, 1024U);
    (void)odx_cbor_enc_cstr(&enc, "pipe_mtu");
    (void)odx_cbor_enc_uint(&enc, 1024U);
    (void)odx_cbor_enc_cstr(&enc, "crc");
    (void)odx_cbor_enc_uint(&enc, ODX_CRC32C);
    (void)odx_cbor_enc_cstr(&enc, "strict_hd6");
    (void)odx_cbor_enc_uint(&enc, 1U);
    hh.seq_or_req_id = lnk.pending_schema_req_id;
    hh.payload_len = (uint16_t)odx_cbor_enc_size(&enc);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 512U, &hh, hc, hfr, sizeof(hfr), &hfl, NULL));
    lnk.session.pending_req.active = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, hfr, hfl));

    /* rx_cache eviction when slot[0] is NEWER than slot[1] & equal tick_ms */
    uint8_t srec[12] = {0};
    srec[2] = (uint8_t)ODX_VAL_I32;
    odx_hdr_t sh = {0};
    sh.msg_type = ODX_MSG_TELEMETRY_BATCH;
    odx_le_write_u16(&srec[0], 10U);
    sh.tick_ms = 200U;
    lnk.dgram_cbs.on_telemetry(&lnk, &sh, srec, 12U);
    odx_le_write_u16(&srec[0], 11U);
    sh.tick_ms = 100U;
    lnk.dgram_cbs.on_telemetry(&lnk, &sh, srec, 12U);
    odx_le_write_u16(&srec[0], 12U);
    sh.tick_ms = 300U;
    lnk.dgram_cbs.on_telemetry(&lnk, &sh, srec, 12U);
    odx_le_write_u16(&srec[0], 10U);
    sh.tick_ms = 300U;
    lnk.dgram_cbs.on_telemetry(&lnk, &sh, srec, 12U);
    odx_le_write_u16(&srec[0], 11U);
    sh.tick_ms = 400U;
    lnk.dgram_cbs.on_telemetry(&lnk, &sh, srec, 12U);

    /* Dgram TX > 64 frag parts & Dgram RX broadcast / local_node_id==0 / part_total==0 /
     * frag_part_total mismatch */
    static uint8_t rec_big[2000] = {0};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED, odx_dgram_push_record(&dtx, 10U, 1U, rec_big, sizeof(rec_big)));
    odx_le_write_u32(&fp[0], 1U);
    odx_le_write_u16(&fp[4], 40U);
    odx_le_write_u16(&fp[8], 0U);
    dh.msg_type = ODX_MSG_TELEMETRY_FRAG;
    dh.payload_len = 16U;
    dh.seq_or_req_id = 6U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 64U, &dh, fp, fr, sizeof(fr), &dfl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_dgram_feed(&drx, fr, dfl, 1U)); /* part_total == 0 */
    memset(fp, 0, sizeof(fp));
    odx_le_write_u16(&fp[0], 4U);
    odx_le_write_u16(&fp[2], 1U);
    odx_le_write_u16(&fp[8], 4U);
    dh.msg_type = ODX_MSG_TELEMETRY_BATCH;
    dh.payload_len = 16U;
    dh.seq_or_req_id = 7U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode_addressed(ODX_CHANNEL_DGRAM, 64U, &dh, ODX_NODE_ID_BROADCAST, fp,
                                                               fr, sizeof(fr), &dfl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&drx, fr, dfl, 1U)); /* dst == BROADCAST */
    odx_dgram_rx_set_local_node_id(&drx, 0U);
    dh.seq_or_req_id = 8U;
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_encode_addressed(ODX_CHANNEL_DGRAM, 64U, &dh, 99U, fp, fr, sizeof(fr), &dfl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&drx, fr, dfl, 1U)); /* local_node_id == 0 */
}

static void test_hello_caps_strict_hd6_and_dgram_only_edges(void) {
    static uint8_t dtx_b[512], reasm[2048], prx[2048], ptx[2048];
    static odx_link_entry_t ent[2];
    const odx_dgram_io_t dio = {sd2_dgram_send, NULL, NULL};
    const odx_pipe_io_t pio = {sd2_pipe_send, NULL, NULL};
    odx_link_t lnk;
    odx_link_cfg_t cfg;
    odx_link_cfg_init(&cfg, 1U, 1U);
    cfg.dgram_io = &dio;
    cfg.dgram_tx_buf = dtx_b;
    cfg.dgram_tx_buf_cap = (uint16_t)sizeof(dtx_b);
    cfg.dgram_max_frame = 512U;
    cfg.crc_profile = ODX_CRC32C;
    cfg.strict_hd6 = true;
    cfg.entries = ent;
    cfg.entries_cap = 2U;
    sd2_fail_Rc = 0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_connect_async(NULL, 100U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_connect_async(&lnk, 100U, NULL, NULL));

    /* Pipe + strict_hd6 + small dgram_tx_buf_cap + unified clamping via HELLO wire resp */
    odx_link_cfg_init(&cfg, 1U, 1U);
    cfg.pipe_io = &pio;
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.dgram_tx_buf = reasm;
    cfg.dgram_tx_buf_cap = (uint16_t)sizeof(reasm);
    cfg.pipe_max_frame = 1024U;
    cfg.crc_profile = ODX_CRC32C;
    cfg.strict_hd6 = true;
    cfg.entries = ent;
    cfg.entries_cap = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    odx_status_t hst = ODX_OK;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&lnk, 100U, sd_hello_cb, &hst));
    uint8_t hc[96], hfr[192];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, hc, sizeof(hc));
    (void)odx_cbor_enc_map(&enc, 6U);
    (void)odx_cbor_enc_cstr(&enc, "node_id");
    (void)odx_cbor_enc_uint(&enc, 2U);
    (void)odx_cbor_enc_cstr(&enc, "dgram_ep");
    (void)odx_cbor_enc_uint(&enc, 1U);
    (void)odx_cbor_enc_cstr(&enc, "dgram_mtu");
    (void)odx_cbor_enc_uint(&enc, 1024U);
    (void)odx_cbor_enc_cstr(&enc, "pipe_mtu");
    (void)odx_cbor_enc_uint(&enc, 256U);
    (void)odx_cbor_enc_cstr(&enc, "crc");
    (void)odx_cbor_enc_uint(&enc, ODX_CRC32C);
    (void)odx_cbor_enc_cstr(&enc, "strict_hd6");
    (void)odx_cbor_enc_uint(&enc, 1U);
    odx_hdr_t hh = {ODX_FRAME_MAGIC,           ODX_PROTO_VERSION,
                    ODX_MSG_SCHEMA_RESP,       2U,
                    ODX_FLAG_IS_RESPONSE,      20U,
                    lnk.pending_schema_req_id, 1U,
                    ODX_LINK_SYS_HELLO,        (uint16_t)odx_cbor_enc_size(&enc)};
    uint16_t hfl = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 512U, &hh, hc, hfr, sizeof(hfr), &hfl, NULL));
    lnk.session.pending_req.active = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, hfr, hfl));
    TEST_ASSERT_TRUE(lnk.negotiated_dgram_mtu <= lnk.negotiated_pipe_mtu);

    /* Incoming HELLO command with pipe_mtu > hd6 clamps negotiation */
    hh.msg_type = ODX_MSG_CMD_EXEC;
    hh.flags = ODX_FLAG_NONE;
    hh.seq_or_req_id = 99U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 512U, &hh, hc, hfr, sizeof(hfr), &hfl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, hfr, hfl));
    (void)reasm;
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_hello_dgram_and_transport_matrix);
    RUN_TEST(test_hello_caps_strict_hd6_and_dgram_only_edges);
    return UNITY_END();
}
