/* SPDX-License-Identifier: Apache-2.0 */
#include <string.h>

#include "mock_io.h"
#include "unity.h"

typedef struct {
    uint32_t exec_cnt;
    uint16_t cmds[16];
    uint8_t last_pl[128];
    uint16_t last_pl_len;
    uint32_t dg_cnt;
    uint8_t last_dg[128];
    uint16_t last_dg_len;
    odx_session_t *sess;
    bool inject_reent;
    uint8_t reent_buf[128];
    uint16_t reent_len;
    odx_status_t reent_st;
    uint8_t overflow_buf[64];
    odx_status_t overflow_st;
} bip_obs_t;

static odx_mock_bus_t g_bus;
static bip_obs_t g_obs;

void setUp(void) { memset(&g_obs, 0, sizeof(g_obs)); }
void tearDown(void) {}

static void make_cbor_bstr(uint8_t *dst, uint8_t total_len, uint8_t seed) {
    uint8_t hdr = (total_len <= 24U) ? 1U : 2U;
    uint8_t data_len = (uint8_t)(total_len - hdr);
    if (hdr == 1U) {
        dst[0] = (uint8_t)(0x40U + data_len);
    } else {
        dst[0] = 0x58U;
        dst[1] = data_len;
    }
    for (uint8_t i = 0U; i < data_len; ++i) {
        dst[hdr + i] = (uint8_t)(seed + i * 17U);
    }
}

static odx_status_t on_cmd(void *ctx, uint16_t cmd_id, const uint8_t *p, uint16_t l) {
    bip_obs_t *o = (bip_obs_t *)ctx;
    if (o->exec_cnt < 16U) { o->cmds[o->exec_cnt] = cmd_id; }
    o->exec_cnt++;
    o->last_pl_len = l;
    if ((l > 0U) && (l <= sizeof(o->last_pl))) { memcpy(o->last_pl, p, l); }
    if (o->inject_reent) {
        o->inject_reent = false;
        o->reent_st = odx_session_feed(o->sess, o->reent_buf, o->reent_len);
        o->overflow_st = odx_session_feed(o->sess, o->overflow_buf, sizeof(o->overflow_buf));
    }
    return ODX_OK;
}

static void on_dgram(void *ctx, const uint8_t *raw, uint16_t len, uint32_t now_ms) {
    (void)now_ms;
    bip_obs_t *o = (bip_obs_t *)ctx;
    o->dg_cnt++;
    o->last_dg_len = len;
    if ((len > 0U) && (len <= sizeof(o->last_dg))) { memcpy(o->last_dg, raw, len); }
}

static void test_crc_compute_2seg_all_profiles(void) {
    static uint8_t data[160];
    for (size_t i = 0U; i < sizeof(data); ++i) {
        data[i] = (uint8_t)((i * 37U + 11U) & 0xFFU);
    }
    const odx_crc_profile_t profs[4] = {ODX_CRC8_FAST, ODX_CRC16_K4, ODX_CRC32C, ODX_CRC32_K6};
    const size_t lens[8] = {0U, 1U, 2U, 15U, 24U, 31U, 64U, 137U};

    for (size_t p = 0U; p < 4U; ++p) {
        for (size_t li = 0U; li < 8U; ++li) {
            size_t len = lens[li];
            uint32_t full = odx_crc_compute(profs[p], data, len);
            for (size_t k = 0U; k <= len; ++k) {
                uint32_t two = odx_crc_compute_2seg(profs[p], data, k, data + k, len - k);
                TEST_ASSERT_EQUAL_HEX32(full, two);
            }
            TEST_ASSERT_EQUAL_HEX32(full, odx_crc_compute_2seg(profs[p], NULL, 0U, data, len));
            TEST_ASSERT_EQUAL_HEX32(full, odx_crc_compute_2seg(profs[p], data, len, NULL, 0U));
        }
    }
    TEST_ASSERT_EQUAL_UINT32(0U, odx_crc_compute_2seg((odx_crc_profile_t)99, data, 10U, data, 10U));
}

static void init_pipe_sess(odx_session_t *s, uint8_t *rx, size_t rx_cap, uint8_t *tx, size_t tx_cap, uint16_t max_frame,
                           odx_crc_profile_t prof, bool dgram) {
    static odx_app_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_cmd_exec = on_cmd;
    odx_mock_bus_init(&g_bus, false);
    odx_session_cfg_t cfg = {&g_bus.pipe_io_a,
                             &g_bus.ctx_a,
                             &cbs,
                             &g_obs,
                             rx,
                             rx_cap,
                             tx,
                             tx_cap,
                             1U,
                             0x11110001U,
                             2U,
                             500U,
                             0U,
                             0U,
                             0U,
                             max_frame,
                             dgram,
                             dgram ? on_dgram : NULL,
                             0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(s, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_configure_mtu(s, max_frame, prof, false));
}

static void run_cut_branch1(odx_crc_profile_t prof, bool dgram) {
    static uint8_t rx[16384], tx[256];
    uint8_t pl[20], raw[64];
    make_cbor_bstr(pl, 20U, 0x21U);
    uint16_t rlen = 0U;
    odx_hdr_t h = {ODX_FRAME_MAGIC,
                   ODX_PROTO_VERSION,
                   dgram ? ODX_MSG_TELEMETRY_BATCH : ODX_MSG_CMD_EXEC,
                   2U,
                   odx_flags_with_crc_profile(0U, prof),
                   0x22220002U,
                   1U,
                   1U,
                   10U,
                   20U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(dgram ? ODX_CHANNEL_UNIFIED : ODX_CHANNEL_PIPE, 128U, &h, pl, raw,
                                                     sizeof(raw), &rlen, NULL));

    for (uint16_t k = 1U; k < rlen; ++k) {
        odx_session_t s;
        memset(&g_obs, 0, sizeof(g_obs));
        memset(rx, 0xA5U, sizeof(rx));
        init_pipe_sess(&s, rx, sizeof(rx), tx, sizeof(tx), 128U, prof, dgram);
        /* Seed rx_off = sizeof(rx) - k without scanning the 16 KB hole */
        s.rx_off = sizeof(rx) - k;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, raw, rlen));
        if (dgram) {
            TEST_ASSERT_EQUAL_UINT32(1U, g_obs.dg_cnt);
            TEST_ASSERT_EQUAL_UINT16(rlen, g_obs.last_dg_len);
            TEST_ASSERT_EQUAL_MEMORY(raw, g_obs.last_dg, rlen);
        } else {
            TEST_ASSERT_EQUAL_UINT32(1U, g_obs.exec_cnt);
            TEST_ASSERT_EQUAL_UINT16(20U, g_obs.last_pl_len);
            TEST_ASSERT_EQUAL_MEMORY(pl, g_obs.last_pl, 20U);
        }
        TEST_ASSERT_EQUAL_UINT64(0ULL, s.rx_count);
        TEST_ASSERT_EQUAL_UINT64(0ULL, s.rx_off);
        TEST_ASSERT_EQUAL_UINT8(0xA5U, rx[sizeof(rx) / 2U]);
    }
}

static void test_exhaustive_wraparound_all_cut_points(void) {
    const odx_crc_profile_t profs[4] = {ODX_CRC8_FAST, ODX_CRC16_K4, ODX_CRC32C, ODX_CRC32_K6};
    for (size_t i = 0U; i < 4U; ++i) {
        run_cut_branch1(profs[i], false);
    }
    run_cut_branch1(ODX_CRC32C, true);

    /* Branch 2 (rx_count > rx_off) + pipelined 2nd frame + 0-payload fast path */
    static uint8_t rx[128], tx[128];
    uint8_t p1[32], p2s[12], f1[64], f2[64], coal[128], zero_f[32];
    make_cbor_bstr(p1, 32U, 0x77U);
    make_cbor_bstr(p2s, 12U, 0x31U);
    uint16_t l1 = 0U, l2 = 0U, lz = 0U;
    odx_hdr_t h1 = {ODX_FRAME_MAGIC,
                    ODX_PROTO_VERSION,
                    ODX_MSG_CMD_EXEC,
                    2U,
                    ODX_FLAG_NONE,
                    0x22220002U,
                    10U,
                    2U,
                    0x11U,
                    32U}; /* 60 B */
    odx_hdr_t h2 = {ODX_FRAME_MAGIC,
                    ODX_PROTO_VERSION,
                    ODX_MSG_CMD_EXEC,
                    2U,
                    ODX_FLAG_NONE,
                    0x22220002U,
                    11U,
                    3U,
                    0x22U,
                    12U}; /* 40 B */
    odx_hdr_t hz = {ODX_FRAME_MAGIC,
                    ODX_PROTO_VERSION,
                    ODX_MSG_CMD_EXEC,
                    2U,
                    ODX_FLAG_NONE,
                    0x22220002U,
                    12U,
                    4U,
                    0x33U,
                    0U}; /* 28 B */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 64U, &h1, p1, f1, sizeof(f1), &l1, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 64U, &h2, p2s, f2, sizeof(f2), &l2, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_PIPE, 64U, &hz, NULL, zero_f, sizeof(zero_f), &lz, NULL));
    memcpy(coal, f1, l1);
    memcpy(coal + l1, f2, l2);

    for (uint16_t k = 1U; k < l1; ++k) {
        odx_session_t s;
        memset(&g_obs, 0, sizeof(g_obs));
        init_pipe_sess(&s, rx, sizeof(rx), tx, sizeof(tx), 64U, ODX_CRC32C, false);
        s.rx_off = sizeof(rx) - k;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, coal, (size_t)(l1 + l2)));
        TEST_ASSERT_EQUAL_UINT32(2U, g_obs.exec_cnt);
        TEST_ASSERT_EQUAL_UINT16(0x11U, g_obs.cmds[0]);
        TEST_ASSERT_EQUAL_UINT16(0x22U, g_obs.cmds[1]);
        TEST_ASSERT_EQUAL_MEMORY(p2s, g_obs.last_pl, 12U);
        TEST_ASSERT_EQUAL_UINT64(0ULL, s.rx_count);
    }
    for (uint16_t k = 1U; k < lz; ++k) {
        odx_session_t s;
        memset(&g_obs, 0, sizeof(g_obs));
        init_pipe_sess(&s, rx, sizeof(rx), tx, sizeof(tx), 64U, ODX_CRC32C, false);
        s.rx_off = sizeof(rx) - k;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, zero_f, lz));
        TEST_ASSERT_EQUAL_UINT32(1U, g_obs.exec_cnt);
        TEST_ASSERT_EQUAL_UINT16(0x33U, g_obs.cmds[0]);
    }
}

static void test_noise_stream_20x_cap_and_zero_move_resync(void) {
    static uint8_t rx[256], tx[128], noise[5600];
    odx_session_t s;
    init_pipe_sess(&s, rx, sizeof(rx), tx, sizeof(tx), 128U, ODX_CRC32C, false);

    uint8_t pl[12], raw[64], bad_f[64];
    make_cbor_bstr(pl, 12U, 0x45U);
    uint16_t rlen = 0U;
    odx_hdr_t h = {
        ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_CMD_EXEC, 2U, ODX_FLAG_NONE, 0x22220002U, 50U, 9U, 0x44U, 12U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 128U, &h, pl, raw, sizeof(raw), &rlen, NULL));
    memcpy(bad_f, raw, rlen);
    bad_f[rlen - 1U] ^= 0x5AU; /* valid magic+HEC, bad trailing CRC */

    size_t pos = 0U;
    uint32_t rng = 0x12345678U;
    while (pos + rlen < sizeof(noise)) {
        if ((pos % 199U) < 4U) {
            memcpy(noise + pos, bad_f, rlen);
            pos += rlen;
        } else {
            rng = rng * 1664525U + 1013904223U;
            noise[pos] = (uint8_t)((pos % 7U == 0U) ? 0x4FU : ((pos % 7U == 1U) ? 0x58U : (rng >> 24U)));
            pos++;
        }
    }
    const size_t steps[3] = {1U, 7U, 37U};
    size_t fed = 0U, idx = 0U;
    while (fed < pos) {
        size_t chunk = steps[idx++ % 3U];
        if (chunk > (pos - fed)) { chunk = pos - fed; }
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, noise + fed, chunk));
        fed += chunk;
    }
    size_t leftover = s.rx_count;
    TEST_ASSERT_TRUE((s.stats.resync_bytes + leftover) == pos);

    /* Ensure trailing clean byte drops any false partial prefix cleanly before real frame */
    uint8_t pad[32];
    memset(pad, 0xAAU, sizeof(pad));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, pad, sizeof(pad)));
    s.rx_off = 240U; /* position next frame across 256 B wrap boundary */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, raw, rlen));
    TEST_ASSERT_EQUAL_UINT32(1U, g_obs.exec_cnt);
    TEST_ASSERT_EQUAL_UINT16(0x44U, g_obs.cmds[0]);
    TEST_ASSERT_EQUAL_MEMORY(pl, g_obs.last_pl, 12U);
}

static void test_reentrant_feed_wraps_into_part_b_no_overflow(void) {
    static uint8_t rx[128], tx[128];
    odx_session_t s;
    init_pipe_sess(&s, rx, sizeof(rx), tx, sizeof(tx), 64U, ODX_CRC32C, false);

    uint8_t f1[32], p2[36], stream[128];
    uint16_t l1 = 0U;
    odx_hdr_t h1 = {ODX_FRAME_MAGIC,
                    ODX_PROTO_VERSION,
                    ODX_MSG_CMD_EXEC,
                    2U,
                    ODX_FLAG_NONE,
                    0x22220002U,
                    1U,
                    1U,
                    0x01U,
                    0U}; /* 28 B */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 64U, &h1, NULL, f1, sizeof(f1), &l1, NULL));

    make_cbor_bstr(p2, 36U, 0x81U);
    odx_hdr_t h2 = {ODX_FRAME_MAGIC,
                    ODX_PROTO_VERSION,
                    ODX_MSG_CMD_EXEC,
                    2U,
                    ODX_FLAG_NONE,
                    0x22220002U,
                    2U,
                    2U,
                    0x02U,
                    36U}; /* 64 B */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 64U, &h2, p2, g_obs.reent_buf,
                                                     sizeof(g_obs.reent_buf), &g_obs.reent_len, NULL));
    TEST_ASSERT_EQUAL_UINT16(64U, g_obs.reent_len);

    /* Feed 96B garbage + 28B f1 -> rx_off=96, f1 at [96..124), tail_free=4B, Part B [0..96)=96B */
    memset(stream, 0x33U, 96U);
    memcpy(stream + 96U, f1, l1);
    g_obs.sess = &s;
    g_obs.inject_reent = true;
    g_obs.reent_st = ODX_ERR_INVALID_ARG;
    g_obs.overflow_st = ODX_OK;

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&s, stream, 96U + l1));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, g_obs.reent_st);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, g_obs.overflow_st);
    TEST_ASSERT_EQUAL_UINT32(2U, g_obs.exec_cnt);
    TEST_ASSERT_EQUAL_UINT16(0x01U, g_obs.cmds[0]);
    TEST_ASSERT_EQUAL_UINT16(0x02U, g_obs.cmds[1]);
    TEST_ASSERT_EQUAL_UINT16(36U, g_obs.last_pl_len);
    TEST_ASSERT_EQUAL_MEMORY(p2, g_obs.last_pl, 36U);
    TEST_ASSERT_EQUAL_UINT64(0ULL, s.rx_count);
    TEST_ASSERT_EQUAL_UINT64(0ULL, s.rx_off);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_crc_compute_2seg_all_profiles);
    RUN_TEST(test_exhaustive_wraparound_all_cut_points);
    RUN_TEST(test_noise_stream_20x_cap_and_zero_move_resync);
    RUN_TEST(test_reentrant_feed_wraps_into_part_b_no_overflow);
    return UNITY_END();
}
