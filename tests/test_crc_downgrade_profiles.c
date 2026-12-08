/* SPDX-License-Identifier: Apache-2.0 */
#include "mock_io.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/ordatrix.h"
#include "unity.h"
#include <string.h>

void setUp(void) {}

void tearDown(void) {}

static void fill_pattern(uint8_t *buf, size_t len, uint32_t seed) {
    uint32_t x = seed;
    for (size_t i = 0U; i < len; ++i) {
        x = x * 1664525U + 1013904223U;
        buf[i] = (uint8_t)(x >> 24U);
    }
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

typedef struct {
    bool hello_done;
    odx_status_t hello_st;
    uint32_t reboots;
} dg_obs_t;

static void on_dg_hello(void *ctx, odx_status_t st, const odx_link_hello_info_t *info) {
    (void)info;
    dg_obs_t *o = (dg_obs_t *)ctx;
    o->hello_done = true;
    o->hello_st = st;
}

static void on_dg_reboot(void *ctx, uint16_t nid, uint32_t old_b, uint32_t new_b) {
    (void)nid;
    (void)old_b;
    (void)new_b;
    ((dg_obs_t *)ctx)->reboots++;
}

static odx_status_t noop_cmd(void *ctx, int64_t arg) {
    (void)ctx;
    (void)arg;
    return ODX_OK;
}

static void run_hello_boundary(uint16_t mtu, uint16_t ep) {
    static odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    static uint8_t s_rx[512], s_tx[256], s_dt[256], c_rx[512], c_tx[256], c_dt[256];
    static odx_link_entry_t s_ent[4], c_ent[4];
    dg_obs_t obs = {false, ODX_OK, 0U};
    odx_link_cfg_t sc, cc;
    set_link_cfg(&sc, 1U, 0x33330001U, &bus.transport_a, &bus.ctx_a, s_dt, sizeof(s_dt), s_rx, sizeof(s_rx), s_tx,
                 sizeof(s_tx), s_ent, 4U, mtu, ODX_CRC8_FAST, false);
    sc.local_dgram_ep = ep;
    set_link_cfg(&cc, 2U, 0x44440001U, &bus.transport_b, &bus.ctx_b, c_dt, sizeof(c_dt), c_rx, sizeof(c_rx), c_tx,
                 sizeof(c_tx), c_ent, 4U, mtu, ODX_CRC8_FAST, false);
    cc.local_dgram_ep = ep;
    odx_link_t srv, cli;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&srv, &sc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&cli, &cc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&cli, 500U, on_dg_hello, &obs));
    for (int i = 0; i < 12; ++i) {
        odx_mock_bus_advance_ms(&bus, 1U);
        (void)odx_link_poll(&srv, bus.now_ms);
        (void)odx_link_poll(&cli, bus.now_ms);
    }
    TEST_ASSERT_TRUE(obs.hello_done && (obs.hello_st == ODX_OK));
}

static void test_downgrade_guard_reboot_exception_and_asymmetric_hello(void) {
    static odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    static uint8_t n_dtx[ODX_MAX_FRAME_SIZE], h_dtx[ODX_MAX_FRAME_SIZE];
    static uint8_t n_prx[2U * ODX_MAX_FRAME_SIZE], n_ptx[ODX_MAX_FRAME_SIZE];
    static uint8_t h_prx[2U * ODX_MAX_FRAME_SIZE], h_ptx[ODX_MAX_FRAME_SIZE];
    static odx_link_entry_t n_ent[8], h_ent[8];
    dg_obs_t n_obs = {false, ODX_OK, 0U};
    dg_obs_t h_obs = {false, ODX_OK, 0U};
    odx_link_callbacks_t ncbs, hcbs;
    memset(&ncbs, 0, sizeof(ncbs));
    memset(&hcbs, 0, sizeof(hcbs));
    ncbs.on_peer_reboot = on_dg_reboot;
    hcbs.on_peer_reboot = on_dg_reboot;

    odx_link_cfg_t nc, hc;
    set_link_cfg(&nc, 1U, 0x11110001U, &bus.transport_a, &bus.ctx_a, n_dtx, sizeof(n_dtx), n_prx, sizeof(n_prx), n_ptx,
                 sizeof(n_ptx), n_ent, 8U, 1460U, ODX_CRC8_FAST, false);
    nc.callbacks = &ncbs;
    nc.app_ctx = &n_obs;
    set_link_cfg(&hc, 2U, 0x22220001U, &bus.transport_b, &bus.ctx_b, h_dtx, sizeof(h_dtx), h_prx, sizeof(h_prx), h_ptx,
                 sizeof(h_ptx), h_ent, 8U, 1460U, ODX_CRC32_K6, true);
    hc.callbacks = &hcbs;
    hc.app_ctx = &h_obs;
    hc.expected_node_id = 1U;

    odx_link_t node, host;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&node, &nc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&host, &hc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&node, 10U, "cmd", noop_cmd, NULL, ODX_RW));
    TEST_ASSERT_FALSE(node.session.crc_negotiated);
    TEST_ASSERT_FALSE(host.session.crc_negotiated);

    /* Asymmetric CRC8_FAST <-> CRC32_K6 handshake succeeds via ODX_CRC32C bootstrap */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&host, 500U, on_dg_hello, &h_obs));
    for (int i = 0; i < 12; ++i) {
        odx_mock_bus_advance_ms(&bus, 1U);
        (void)odx_link_poll(&node, bus.now_ms);
        (void)odx_link_poll(&host, bus.now_ms);
    }
    TEST_ASSERT_TRUE(h_obs.hello_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, h_obs.hello_st);
    TEST_ASSERT_EQUAL_INT32(ODX_CRC32_K6, node.active_crc_profile);
    TEST_ASSERT_EQUAL_INT32(ODX_CRC32_K6, host.active_crc_profile);
    TEST_ASSERT_TRUE(node.session.crc_negotiated);
    TEST_ASSERT_TRUE(host.session.crc_negotiated);

    /* Datagram Downgrade Guard: odx_dgram_feed rejects CRC8_FAST when expecting CRC32_K6 */
    uint8_t dgram_f[128];
    uint16_t dfl = 0U;
    uint8_t dpl[8] = {0x01U, 0x00U, 0x01U, 0x00U, 0U, 0U, 0U, 0U};
    odx_hdr_t dh = {ODX_FRAME_MAGIC,
                    ODX_PROTO_VERSION,
                    ODX_MSG_TELEMETRY_BATCH,
                    2U,
                    odx_flags_with_crc_profile(0U, ODX_CRC8_FAST),
                    0x22220001U,
                    1U,
                    5U,
                    10U,
                    8U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_DGRAM, 1472U, &dh, dpl, dgram_f, sizeof(dgram_f), &dfl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_CRC, odx_link_feed_dgram(&node, dgram_f, dfl, 10U));

    /* Session Downgrade Guard: forged CMD_EXEC(10) in CRC8_FAST & CRC32C rejected even with new
     * boot_id */
    uint8_t forge[700];
    uint16_t ffl = 0U;
    uint64_t bad_before = node.session.stats.frames_bad_crc;
    odx_hdr_t fc = {ODX_FRAME_MAGIC,
                    ODX_PROTO_VERSION,
                    ODX_MSG_CMD_EXEC,
                    2U,
                    odx_flags_with_crc_profile(0U, ODX_CRC8_FAST),
                    0x22220099U,
                    50U,
                    10U,
                    10U,
                    0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_PIPE, 4096U, &fc, NULL, forge, sizeof(forge), &ffl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&node, forge, ffl));
    TEST_ASSERT_EQUAL_UINT64(bad_before + 1ULL, node.session.stats.frames_bad_crc);
    TEST_ASSERT_EQUAL_UINT32(0U, n_obs.reboots);

    /* Same-boot_id HEARTBEAT on CRC32C rejected */
    odx_hdr_t hb_same = {ODX_FRAME_MAGIC,
                         ODX_PROTO_VERSION,
                         ODX_MSG_HEARTBEAT,
                         2U,
                         odx_flags_with_crc_profile(0U, ODX_CRC32C),
                         0x22220001U,
                         51U,
                         10U,
                         0U,
                         0U};
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 4096U, &hb_same, NULL, forge, sizeof(forge), &ffl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&node, forge, ffl));
    TEST_ASSERT_EQUAL_UINT64(bad_before + 2ULL, node.session.stats.frames_bad_crc);

    /* Negotiated ODX_CRC32_K6 rejects same-boot_id CMD_EXEC(0xFF00) & SCHEMA_RESP(0xFF00) in
     * ODX_CRC32C */
    odx_hdr_t c_hello = {ODX_FRAME_MAGIC,
                         ODX_PROTO_VERSION,
                         ODX_MSG_CMD_EXEC,
                         2U,
                         odx_flags_with_crc_profile(0U, ODX_CRC32C),
                         0x22220001U,
                         51U,
                         10U,
                         0xFF00U,
                         2U};
    uint8_t empty_map[2] = {0xA0U, 0U};
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 4096U, &c_hello, empty_map, forge, sizeof(forge), &ffl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&node, forge, ffl));
    TEST_ASSERT_EQUAL_UINT64(bad_before + 3ULL, node.session.stats.frames_bad_crc);

    odx_hdr_t s_hello = {ODX_FRAME_MAGIC,
                         ODX_PROTO_VERSION,
                         ODX_MSG_SCHEMA_RESP,
                         1U,
                         odx_flags_with_crc_profile(ODX_FLAG_IS_RESPONSE, ODX_CRC32C),
                         0x11110001U,
                         51U,
                         10U,
                         0xFF00U,
                         1U};
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 4096U, &s_hello, empty_map, forge, sizeof(forge), &ffl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&host, forge, ffl));
    TEST_ASSERT_EQUAL_UINT64(1ULL, host.session.stats.frames_bad_crc);

    /* Rebooted HEARTBEAT (> 659B or CRC8_FAST) rejected; short <= 659B CRC32C reboot accepted &
     * ACKed in CRC32C */
    odx_hdr_t hb_big = {ODX_FRAME_MAGIC,
                        ODX_PROTO_VERSION,
                        ODX_MSG_HEARTBEAT,
                        2U,
                        odx_flags_with_crc_profile(0U, ODX_CRC32C),
                        0x22220099U,
                        52U,
                        10U,
                        0U,
                        636U};
    uint8_t zeros[640];
    memset(zeros, 0, sizeof(zeros));
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 4096U, &hb_big, zeros, forge, sizeof(forge), &ffl, NULL));
    TEST_ASSERT_TRUE(ffl > 659U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&node, forge, ffl));
    TEST_ASSERT_EQUAL_UINT64(bad_before + 4ULL, node.session.stats.frames_bad_crc);
    TEST_ASSERT_EQUAL_UINT32(0U, n_obs.reboots);

    uint8_t drain[256];
    while (odx_mock_pipe_pop(&bus.pipe_a_to_b, drain, sizeof(drain)) > 0U) {}
    odx_hdr_t hb_reb = {ODX_FRAME_MAGIC,
                        ODX_PROTO_VERSION,
                        ODX_MSG_HEARTBEAT,
                        2U,
                        odx_flags_with_crc_profile(0U, ODX_CRC32C),
                        0x22220099U,
                        53U,
                        10U,
                        0U,
                        0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_PIPE, 4096U, &hb_reb, NULL, forge, sizeof(forge), &ffl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&node, forge, ffl));
    TEST_ASSERT_EQUAL_UINT32(1U, n_obs.reboots);
    TEST_ASSERT_FALSE(node.session.crc_negotiated);

    size_t ack_len = odx_mock_pipe_pop(&bus.pipe_a_to_b, drain, sizeof(drain));
    TEST_ASSERT_TRUE(ack_len >= ODX_HDR_SIZE + 4U);
    odx_hdr_t ack_h;
    const uint8_t *ack_p = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_validate(ODX_CHANNEL_PIPE, 512U, drain, (uint16_t)ack_len, &ack_h, &ack_p, NULL));
    TEST_ASSERT_EQUAL_UINT8(ODX_MSG_HEARTBEAT, ack_h.msg_type);
    TEST_ASSERT_TRUE((ack_h.flags & ODX_FLAG_HEARTBEAT_ACK) != 0U);
    TEST_ASSERT_EQUAL_INT32(ODX_CRC32C, odx_flags_get_crc_profile(ack_h.flags));
}

static void test_pre_neg_downgrade_and_hello_budget(void) {
    static odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    static uint8_t n_dtx[ODX_MAX_FRAME_SIZE], n_prx[2U * ODX_MAX_FRAME_SIZE], n_ptx[ODX_MAX_FRAME_SIZE];
    static odx_link_entry_t n_ent[4];
    odx_link_cfg_t nc;
    set_link_cfg(&nc, 1U, 0x55550001U, &bus.transport_a, &bus.ctx_a, n_dtx, sizeof(n_dtx), n_prx, sizeof(n_prx), n_ptx,
                 sizeof(n_ptx), n_ent, 4U, 0U, ODX_CRC32_K6, true);
    odx_link_t node;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&node, &nc));

    const odx_crc_profile_t weak[2] = {ODX_CRC8_FAST, ODX_CRC16_K4};
    uint8_t forge[64], pl[1] = {0xA0U};
    uint16_t ffl = 0U;
    for (size_t i = 0U; i < 2U; ++i) {
        odx_hdr_t h = {ODX_FRAME_MAGIC,
                       ODX_PROTO_VERSION,
                       ODX_MSG_CMD_EXEC,
                       2U,
                       odx_flags_with_crc_profile(0U, weak[i]),
                       0x66660001U,
                       (uint32_t)(i + 1U),
                       10U,
                       0xFF00U,
                       1U};
        TEST_ASSERT_EQUAL_INT32(ODX_OK,
                                odx_frame_encode(ODX_CHANNEL_PIPE, 4096U, &h, pl, forge, sizeof(forge), &ffl, NULL));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&node, forge, ffl));
    }
    TEST_ASSERT_TRUE((node.session.stats.frames_bad_crc == 2ULL) && !node.session.crc_negotiated);
    run_hello_boundary(80U, 5000U);
    run_hello_boundary(115U, 5000U);
}

static void test_dgram_rx_strict_hd6_and_static_frag_mtu(void) {
    odx_dgram_rx_t rx;
    odx_dgram_rx_cfg_t rc;
    memset(&rc, 0, sizeof(rc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_init(&rx, &rc));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_rx_configure_mtu(&rx, 0U, ODX_CRC8_FAST, true));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_dgram_rx_configure_mtu(&rx, 0U, ODX_CRC16_K4, true));

    static odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    static uint8_t a_dt[1472], b_dt[1472], big[720], pkt[1472], reasm[1024];
    fill_pattern(big, sizeof(big), 0xCAFE1234U);
    odx_link_cfg_t ac, bc;
    odx_link_cfg_init(&ac, 1U, 0x77770001U);
    ac.dgram_io = &bus.dgram_io_a;
    ac.dgram_io_ctx = &bus.ctx_a;
    ac.dgram_tx_buf = a_dt;
    ac.dgram_tx_buf_cap = sizeof(a_dt);
    ac.dgram_max_frame = 1472U;
    ac.crc_profile = ODX_CRC32C;
    ac.strict_hd6 = true;
    odx_link_cfg_init(&bc, 2U, 0x88880001U);
    bc.dgram_io = &bus.dgram_io_b;
    bc.dgram_io_ctx = &bus.ctx_b;
    bc.dgram_tx_buf = b_dt;
    bc.dgram_tx_buf_cap = sizeof(b_dt);
    bc.dgram_max_frame = 1472U;
    bc.crc_profile = ODX_CRC32C;
    bc.strict_hd6 = true;
    odx_link_t a, b;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&a, &ac));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&b, &bc));
    b.dgram_rx.cfg.reasm_buf = reasm;
    b.dgram_rx.cfg.reasm_buf_cap = sizeof(reasm);
    TEST_ASSERT_TRUE((a.dgram_tx.effective_max_frame == 659U) && (a.dgram_rx.effective_max_frame == 659U));
    TEST_ASSERT_TRUE((b.dgram_tx.effective_max_frame == 659U) && (b.dgram_rx.effective_max_frame == 659U) &&
                     (b.negotiated_dgram_mtu == 659U));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_push_record(&a.dgram_tx, 10U, 5U, big, sizeof(big)));
    uint16_t plen = 0U;
    uint32_t pkts = 0U;
    while (odx_mock_dgram_pop(&bus.dgram_a_to_b, pkt, &plen)) {
        TEST_ASSERT_TRUE(plen <= 659U);
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_dgram(&b, pkt, plen, 6U));
        pkts++;
    }
    TEST_ASSERT_TRUE((pkts >= 2U) && b.dgram_rx.frag_complete && (b.dgram_rx.stats.records_ok == 1ULL));
    TEST_ASSERT_EQUAL_MEMORY(big, reasm, sizeof(big));

    odx_hdr_t big_h = {ODX_FRAME_MAGIC,
                       ODX_PROTO_VERSION,
                       ODX_MSG_TELEMETRY_BATCH,
                       1U,
                       odx_flags_with_crc_profile(0U, ODX_CRC32C),
                       0x77770001U,
                       99U,
                       7U,
                       10U,
                       672U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_DGRAM, 1472U, &big_h, big, pkt, sizeof(pkt), &plen, NULL));
    TEST_ASSERT_TRUE((plen == 700U) && (odx_link_feed_dgram(&b, pkt, plen, 8U) == ODX_ERR_MTU_EXCEEDED));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_downgrade_guard_reboot_exception_and_asymmetric_hello);
    RUN_TEST(test_pre_neg_downgrade_and_hello_budget);
    RUN_TEST(test_dgram_rx_strict_hd6_and_static_frag_mtu);
    return UNITY_END();
}
