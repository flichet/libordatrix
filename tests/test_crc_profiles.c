/* SPDX-License-Identifier: Apache-2.0 */
#include "mock_io.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/ordatrix.h"
#include "unity.h"
#include <string.h>

void setUp(void) {}

void tearDown(void) {}

static uint32_t lfsr_ref_crc(uint8_t width, uint32_t ref_poly, const void *data, size_t len) {
    uint32_t init = (width == 8U) ? 0xFFU : ((width == 16U) ? 0xFFFFU : 0xFFFFFFFFU);
    uint32_t mask = (width >= 32U) ? 0xFFFFFFFFU : ((1U << width) - 1U);
    uint32_t crc = init;
    const uint8_t *p = (const uint8_t *)data;
    for (size_t i = 0U; i < len; ++i) {
        crc ^= (uint32_t)p[i];
        for (int b = 0; b < 8; ++b) {
            if ((crc & 1U) != 0U) {
                crc = (crc >> 1U) ^ ref_poly;
            } else {
                crc >>= 1U;
            }
        }
    }
    return (crc ^ init) & mask;
}

static void fill_pattern(uint8_t *buf, size_t len, uint32_t seed) {
    uint32_t x = seed;
    for (size_t i = 0U; i < len; ++i) {
        x = x * 1664525U + 1013904223U;
        buf[i] = (uint8_t)(x >> 24U);
    }
}

static int32_t dummy_buf_reader(void *ctx, uint32_t offset, uint8_t *dst, uint16_t len) {
    (void)ctx;
    (void)offset;
    (void)dst;
    (void)len;
    return 0;
}

static void set_link_cfg(odx_link_cfg_t *c, uint16_t id, uint32_t boot, const odx_transport_t *t, void *tctx,
                         uint8_t *dtx, size_t dtx_cap, uint8_t *prx, size_t prx_cap, uint8_t *ptx, size_t ptx_cap,
                         odx_link_entry_t *ent, uint16_t ent_cap, uint16_t mtu, odx_crc_profile_t prof, bool hd6) {
    odx_link_cfg_init(c, id, boot);
    c->transport = t;
    c->transport_ctx = tctx;
    c->dgram_tx_buf = dtx;
    c->dgram_tx_buf_cap = (uint16_t)dtx_cap;
    c->pipe_rx_buf = prx;
    c->pipe_rx_buf_cap = prx_cap;
    c->pipe_tx_buf = ptx;
    c->pipe_tx_buf_cap = ptx_cap;
    c->entries = ent;
    c->entries_cap = ent_cap;
    c->dgram_max_frame = mtu;
    c->pipe_max_frame = mtu;
    c->crc_profile = prof;
    c->strict_hd6 = hd6;
}

static void test_koopman_lfsr_vectors_and_sizes(void) {
    static const char kStd[] = "123456789";
    TEST_ASSERT_EQUAL_HEX8(0xD8U, odx_crc8_fast(kStd, 9U));
    TEST_ASSERT_EQUAL_HEX16(0x4E4CU, odx_crc16_k4(kStd, 9U));
    TEST_ASSERT_EQUAL_HEX32(0xE3069283U, odx_crc32c(kStd, 9U));
    TEST_ASSERT_EQUAL_HEX32(0xEEB754CCU, odx_crc32_k6(kStd, 9U));

    TEST_ASSERT_EQUAL_HEX32(0xD8U, odx_crc_compute(ODX_CRC8_FAST, kStd, 9U));
    TEST_ASSERT_EQUAL_HEX32(0x4E4CU, odx_crc_compute(ODX_CRC16_K4, kStd, 9U));
    TEST_ASSERT_EQUAL_HEX32(0xE3069283U, odx_crc_compute(ODX_CRC32C, kStd, 9U));
    TEST_ASSERT_EQUAL_HEX32(0xEEB754CCU, odx_crc_compute(ODX_CRC32_K6, kStd, 9U));
    TEST_ASSERT_EQUAL_UINT32(0U, odx_crc_compute((odx_crc_profile_t)99, kStd, 9U));

    TEST_ASSERT_EQUAL_HEX8(0U, odx_crc8_fast(NULL, 0U));
    TEST_ASSERT_EQUAL_HEX16(0U, odx_crc16_k4(NULL, 0U));
    TEST_ASSERT_EQUAL_HEX32(0U, odx_crc32_k6(NULL, 0U));
    TEST_ASSERT_EQUAL_HEX8(odx_crc8_fast_init(), odx_crc8_fast_update(odx_crc8_fast_init(), NULL, 3U));
    TEST_ASSERT_EQUAL_HEX16(odx_crc16_k4_init(), odx_crc16_k4_update(odx_crc16_k4_init(), NULL, 3U));
    TEST_ASSERT_EQUAL_HEX32(odx_crc32_k6_init(), odx_crc32_k6_update(odx_crc32_k6_init(), NULL, 3U));

    uint8_t c8 = odx_crc8_fast_update(odx_crc8_fast_init(), kStd, 4U);
    TEST_ASSERT_EQUAL_HEX8(0xD8U, odx_crc8_fast_finalize(odx_crc8_fast_update(c8, kStd + 4U, 5U)));
    uint16_t c16 = odx_crc16_k4_update(odx_crc16_k4_init(), kStd, 5U);
    TEST_ASSERT_EQUAL_HEX16(0x4E4CU, odx_crc16_k4_finalize(odx_crc16_k4_update(c16, kStd + 5U, 4U)));
    uint32_t c32 = odx_crc32_k6_update(odx_crc32_k6_init(), kStd, 3U);
    TEST_ASSERT_EQUAL_HEX32(0xEEB754CCU, odx_crc32_k6_finalize(odx_crc32_k6_update(c32, kStd + 3U, 6U)));

    static uint8_t buf[ODX_MAX_FRAME_SIZE];
    fill_pattern(buf, sizeof(buf), 0x13572468U);
    const size_t lens[] = {0U, 1U, 2U, 7U, 16U, 31U, 64U, 255U, 659U, 1024U, 4095U, 4096U};
    for (size_t i = 0U; i < sizeof(lens) / sizeof(lens[0]); ++i) {
        size_t n = lens[i];
        TEST_ASSERT_EQUAL_HEX8((uint8_t)lfsr_ref_crc(8U, 0xB2U, buf, n), odx_crc8_fast(buf, n));
        TEST_ASSERT_EQUAL_HEX16((uint16_t)lfsr_ref_crc(16U, 0xD745U, buf, n), odx_crc16_k4(buf, n));
        TEST_ASSERT_EQUAL_HEX32(lfsr_ref_crc(32U, 0x82F63B78U, buf, n), odx_crc32c(buf, n));
        TEST_ASSERT_EQUAL_HEX32(lfsr_ref_crc(32U, 0x992C1A4CU, buf, n), odx_crc32_k6(buf, n));
    }
}

static void test_hdr_crc8_exhaustive_1bit_2bit_and_resync(void) {
    odx_hdr_t hdr = {ODX_FRAME_MAGIC,
                     ODX_PROTO_VERSION,
                     ODX_MSG_CMD_EXEC,
                     0x1234U,
                     odx_flags_with_crc_profile(ODX_FLAG_IS_RESPONSE, ODX_CRC32_K6),
                     0xAABBCCDDU,
                     77U,
                     9999U,
                     0x0102U,
                     42U};
    uint8_t wire[ODX_HDR_SIZE];
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_hdr_encode(wire, &hdr));
    TEST_ASSERT_EQUAL_HEX8(wire[23], odx_hdr_compute_crc8(wire));
    TEST_ASSERT_EQUAL_HEX8(0U, odx_hdr_compute_crc8(NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_hdr_encode(NULL, &hdr));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_hdr_decode(NULL, &hdr));

    odx_hdr_t dec;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_hdr_decode(wire, &dec));
    TEST_ASSERT_EQUAL_MEMORY(&hdr, &dec, sizeof(hdr));

    /* All 184 single-bit flips in bytes 0..22 + 8 flips in byte 23 = 192 */
    odx_hdr_t sentinel;
    memset(&sentinel, 0x5A, sizeof(sentinel));
    for (size_t b = 0U; b < 192U; ++b) {
        uint8_t bad[ODX_HDR_SIZE];
        memcpy(bad, wire, sizeof(wire));
        bad[b / 8U] ^= (uint8_t)(1U << (b % 8U));
        odx_hdr_t out = sentinel;
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_CRC, odx_hdr_decode(bad, &out));
        TEST_ASSERT_EQUAL_MEMORY(&sentinel, &out, sizeof(sentinel));
    }

    /* All 16,836 double-bit flips across header bytes 0..22 (184 bits) */
    uint32_t checked_2bit = 0U;
    for (size_t b1 = 0U; b1 < 184U; ++b1) {
        for (size_t b2 = b1 + 1U; b2 < 184U; ++b2) {
            uint8_t bad[ODX_HDR_SIZE];
            memcpy(bad, wire, sizeof(wire));
            bad[b1 / 8U] ^= (uint8_t)(1U << (b1 % 8U));
            bad[b2 / 8U] ^= (uint8_t)(1U << (b2 % 8U));
            odx_hdr_t out = sentinel;
            TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_CRC, odx_hdr_decode(bad, &out));
            checked_2bit++;
        }
    }
    TEST_ASSERT_EQUAL_UINT32(16836U, checked_2bit);

    /* Reserved / out-of-range v1 flags fail-closed -> ODX_ERR_BAD_VERSION */
    const uint16_t bad_flags[] = {ODX_FLAG_TICK_US, ODX_FLAG_AUTH, 0x0800U, 0x1000U, 0x8000U};
    for (size_t i = 0U; i < sizeof(bad_flags) / sizeof(bad_flags[0]); ++i) {
        odx_hdr_t rf = hdr;
        rf.flags = bad_flags[i];
        uint8_t tmp[ODX_HDR_SIZE];
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_VERSION, odx_hdr_encode(tmp, &rf));
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_VERSION, odx_frame_validate_header(&rf, ODX_CHANNEL_PIPE, 256U));
        /* Also craft wire bytes with valid hdr_crc8 + reserved v1 flag bit set -> BAD_VERSION */
        if ((bad_flags[i] & ODX_FLAG_WIRE_MASK) == bad_flags[i]) {
            uint8_t craft[ODX_HDR_SIZE];
            memcpy(craft, wire, sizeof(craft));
            uint32_t packed = ((uint32_t)bad_flags[i] & 0x0FFFU) | ((uint32_t)hdr.payload_len << 12U);
            craft[20] = (uint8_t)(packed & 0xFFU);
            craft[21] = (uint8_t)((packed >> 8U) & 0xFFU);
            craft[22] = (uint8_t)((packed >> 16U) & 0xFFU);
            craft[23] = odx_hdr_compute_crc8(craft);
            TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_VERSION, odx_hdr_decode(craft, &dec));
        }
    }

    /* Minimum frame length ODX_HDR_SIZE + 1U for 25-byte CRC8_FAST empty frame + O(1) session
     * resync */
    static odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    static uint8_t rx_buf[512], tx_buf[256];
    odx_session_cfg_t scfg;
    memset(&scfg, 0, sizeof(scfg));
    scfg.io = &bus.pipe_io_b;
    scfg.io_ctx = &bus.ctx_b;
    scfg.rx_buf = rx_buf;
    scfg.rx_buf_cap = sizeof(rx_buf);
    scfg.tx_buf = tx_buf;
    scfg.tx_buf_cap = sizeof(tx_buf);
    scfg.node_id = 1U;
    scfg.boot_id = 0x1001U;
    scfg.expected_node_id = 2U;
    scfg.max_frame_size = 256U;
    odx_session_t sess;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&sess, &scfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_configure_mtu(&sess, 256U, ODX_CRC8_FAST, false));

    odx_hdr_t empty8 = {ODX_FRAME_MAGIC,
                        ODX_PROTO_VERSION,
                        ODX_MSG_HEARTBEAT,
                        2U,
                        odx_flags_with_crc_profile(ODX_FLAG_HEARTBEAT_ACK, ODX_CRC8_FAST),
                        0x2002U,
                        1U,
                        10U,
                        0U,
                        0U};
    uint8_t f25[32];
    uint16_t f25_len = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_PIPE, 256U, &empty8, NULL, f25, sizeof(f25), &f25_len, NULL));
    TEST_ASSERT_EQUAL_UINT16(25U, f25_len);
    uint8_t junk_hdr[ODX_HDR_SIZE];
    memcpy(junk_hdr, f25, ODX_HDR_SIZE);
    junk_hdr[23] ^= 0x01U; /* forged length or corrupted HEC after "OX" magic */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&sess, junk_hdr, sizeof(junk_hdr)));
    TEST_ASSERT_TRUE(sess.stats.frames_bad_header >= 1U);
    TEST_ASSERT_TRUE(sess.stats.resync_bytes >= 1U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&sess, f25, f25_len));
    TEST_ASSERT_EQUAL_UINT64(1ULL, sess.stats.frames_rx_ok);
}

static void test_ceilings_and_max_blob_size_guards(void) {
    TEST_ASSERT_EQUAL_UINT16(4096U, ODX_MAX_FRAME_SIZE);
    TEST_ASSERT_EQUAL_UINT32(268435451U, ODX_MAX_BLOB_SIZE);
    TEST_ASSERT_EQUAL_UINT16(4096U, odx_crc_profile_max_frame(ODX_CRC8_FAST, false));
    TEST_ASSERT_EQUAL_UINT16(0U, odx_crc_profile_max_frame(ODX_CRC8_FAST, true));
    TEST_ASSERT_EQUAL_UINT16(4095U, odx_crc_profile_max_frame(ODX_CRC16_K4, false));
    TEST_ASSERT_EQUAL_UINT16(0U, odx_crc_profile_max_frame(ODX_CRC16_K4, true));
    TEST_ASSERT_EQUAL_UINT16(659U, odx_crc_profile_max_frame(ODX_CRC32C, true));
    TEST_ASSERT_EQUAL_UINT16(4096U, odx_crc_profile_max_frame(ODX_CRC32C, false));
    TEST_ASSERT_EQUAL_UINT16(4096U, odx_crc_profile_max_frame(ODX_CRC32_K6, true));

    static uint8_t pl[4096], frame[4096];
    memset(pl, 0x3C, sizeof(pl));
    uint16_t fl = 0U;
    /* CRC16_K4: 4095B OK, 4096B MTU_EXCEEDED */
    odx_hdr_t h16_ok = {ODX_FRAME_MAGIC,
                        ODX_PROTO_VERSION,
                        ODX_MSG_CMD_EXEC,
                        1U,
                        odx_flags_with_crc_profile(0U, ODX_CRC16_K4),
                        10U,
                        1U,
                        1U,
                        1U,
                        4069U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_PIPE, 4096U, &h16_ok, pl, frame, sizeof(frame), &fl, NULL));
    TEST_ASSERT_EQUAL_UINT16(4095U, fl);
    h16_ok.payload_len = 4070U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED,
                            odx_frame_encode(ODX_CHANNEL_PIPE, 4096U, &h16_ok, pl, frame, sizeof(frame), &fl, NULL));

    /* BLOB / Link oversize guards (> ODX_MAX_BLOB_SIZE) */
    static odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    static uint8_t n_dtx[512], h_dtx[512], n_prx[1024], n_ptx[512], h_prx[1024], h_ptx[512];
    static odx_link_entry_t n_ent[4], h_ent[4];
    odx_link_cfg_t nc, hc;
    set_link_cfg(&nc, 1U, 0xA001U, &bus.transport_a, &bus.ctx_a, n_dtx, sizeof(n_dtx), n_prx, sizeof(n_prx), n_ptx,
                 sizeof(n_ptx), n_ent, 4U, 512U, ODX_CRC32C, false);
    set_link_cfg(&hc, 2U, 0xB002U, &bus.transport_b, &bus.ctx_b, h_dtx, sizeof(h_dtx), h_prx, sizeof(h_prx), h_ptx,
                 sizeof(h_ptx), h_ent, 4U, 512U, ODX_CRC32C, false);

    odx_link_t node, host;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&node, &nc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&host, &hc));

    odx_blob_tx_t btx;
    uint8_t tiny_dummy[8] = {0};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED, odx_blob_tx_init(&btx, &host.session, 1U, tiny_dummy,
                                                                   (uint32_t)ODX_MAX_BLOB_SIZE + 1U, 64U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED, odx_send_buf(&host, 10U, tiny_dummy, (uint32_t)ODX_MAX_BLOB_SIZE + 1U,
                                                               ODX_QOS_BULK, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED,
                            odx_send_buf_reader(&host, 10U, (uint32_t)ODX_MAX_BLOB_SIZE + 1U, dummy_buf_reader, NULL,
                                                ODX_QOS_BULK, NULL, NULL));

    uint8_t bstart_pl[ODX_BLOB_START_HDR_SIZE];
    odx_le_write_u32(&bstart_pl[0], (uint32_t)ODX_MAX_BLOB_SIZE + 1U);
    odx_le_write_u32(&bstart_pl[4], 0x12345678U);
    odx_hdr_t bh = {
        ODX_FRAME_MAGIC,        ODX_PROTO_VERSION, ODX_MSG_BLOB_START, 2U, ODX_FLAG_NONE, 0xB002U, 99U, 10U, 10U,
        ODX_BLOB_START_HDR_SIZE};
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_PIPE, 512U, &bh, bstart_pl, frame, sizeof(frame), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&node, frame, fl));
    (void)odx_link_poll(&node, 11U);
    uint8_t nack_wire[64];
    size_t nack_got = odx_mock_pipe_pop(&bus.pipe_a_to_b, nack_wire, sizeof(nack_wire));
    TEST_ASSERT_TRUE(nack_got > ODX_HDR_SIZE);
    odx_hdr_t nack_h;
    const uint8_t *nack_p = NULL;
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_validate(ODX_CHANNEL_PIPE, 512U, nack_wire, (uint16_t)nack_got, &nack_h, &nack_p, NULL));
    TEST_ASSERT_EQUAL_UINT8(ODX_MSG_NACK, nack_h.msg_type);
    TEST_ASSERT_EQUAL_UINT16(ODX_NACK_TOO_LARGE, odx_le_read_u16(&nack_p[0]));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED, odx_le_read_i32(&nack_p[4]));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_koopman_lfsr_vectors_and_sizes);
    RUN_TEST(test_hdr_crc8_exhaustive_1bit_2bit_and_resync);
    RUN_TEST(test_ceilings_and_max_blob_size_guards);
    return UNITY_END();
}
