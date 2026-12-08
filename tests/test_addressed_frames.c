/* SPDX-License-Identifier: Apache-2.0 */
#include "mock_io.h"
#include "ordatrix/ordatrix.h"
#include "unity.h"

#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static void test_unaddressed_compat_and_profiles(void) {
    TEST_ASSERT_EQUAL_UINT8(0U, odx_hdr_addr_size(ODX_FLAG_NONE));
    TEST_ASSERT_EQUAL_UINT8(2U, odx_hdr_addr_size(ODX_FLAG_ADDRESSED));

    static const odx_crc_profile_t profs[4] = {ODX_CRC32C, ODX_CRC8_FAST, ODX_CRC16_K4, ODX_CRC32_K6};
    static const uint8_t payload[5] = {0x11U, 0x22U, 0x33U, 0x44U, 0x55U};

    for (size_t i = 0U; i < 4U; ++i) {
        odx_crc_profile_t prof = profs[i];
        uint8_t ovh = odx_frame_overhead(prof);
        odx_hdr_t uh = {ODX_FRAME_MAGIC,
                        ODX_PROTO_VERSION,
                        ODX_MSG_CMD_EXEC,
                        1U,
                        odx_flags_with_crc_profile(ODX_FLAG_NONE, prof),
                        0x1001U,
                        (uint32_t)(10U + i),
                        50U,
                        20U,
                        (uint16_t)sizeof(payload)};
        uint8_t ubuf[64], abuf[64], sbuf[64];
        uint16_t ulen = 0U, alen = 0U, slen = 0U;

        TEST_ASSERT_EQUAL_INT32(
            ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 256U, &uh, payload, ubuf, sizeof(ubuf), &ulen, NULL));
        TEST_ASSERT_EQUAL_UINT16((uint16_t)(ovh + sizeof(payload)), ulen);

        uint16_t zlen = 0U;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode_addressed(ODX_CHANNEL_PIPE, 256U, &uh, 0U, payload, sbuf,
                                                                   sizeof(sbuf), &zlen, NULL));
        TEST_ASSERT_EQUAL_UINT16(ulen, zlen);
        TEST_ASSERT_EQUAL_MEMORY(ubuf, sbuf, ulen);

        odx_hdr_t out_h;
        uint16_t out_dst = 99U;
        const uint8_t *out_pl = NULL;
        TEST_ASSERT_EQUAL_INT32(
            ODX_OK, odx_frame_validate_addressed(ODX_CHANNEL_PIPE, 256U, ubuf, ulen, &out_h, &out_dst, &out_pl, NULL));
        TEST_ASSERT_EQUAL_UINT16(0U, out_dst);
        TEST_ASSERT_EQUAL_UINT16(0U, (uint16_t)(out_h.flags & ODX_FLAG_ADDRESSED));
        TEST_ASSERT_EQUAL_MEMORY(payload, out_pl, sizeof(payload));

        /* Addressed frame keeps payload at byte 24 and places dst_node_id LE at 24 + payload_len */
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode_addressed(ODX_CHANNEL_PIPE, 256U, &uh, 0x1234U, payload, abuf,
                                                                   sizeof(abuf), &alen, NULL));
        TEST_ASSERT_EQUAL_UINT16((uint16_t)(ulen + ODX_ADDR_SIZE), alen);
        TEST_ASSERT_EQUAL_UINT8(0x34U, abuf[ODX_HDR_SIZE + sizeof(payload)]);
        TEST_ASSERT_EQUAL_UINT8(0x12U, abuf[ODX_HDR_SIZE + sizeof(payload) + 1U]);

        out_dst = 0U;
        out_pl = NULL;
        TEST_ASSERT_EQUAL_INT32(
            ODX_OK, odx_frame_validate_addressed(ODX_CHANNEL_PIPE, 256U, abuf, alen, &out_h, &out_dst, &out_pl, NULL));
        TEST_ASSERT_EQUAL_UINT16(0x1234U, out_dst);
        TEST_ASSERT_TRUE((out_h.flags & ODX_FLAG_ADDRESSED) != 0U);
        TEST_ASSERT_EQUAL_MEMORY(payload, out_pl, sizeof(payload));

        /* Seal path matches encode path byte-for-byte */
        memset(sbuf, 0, sizeof(sbuf));
        memcpy(sbuf + ODX_HDR_SIZE, payload, sizeof(payload));
        TEST_ASSERT_EQUAL_INT32(
            ODX_OK, odx_frame_seal_addressed(ODX_CHANNEL_PIPE, 256U, &uh, 0x1234U, sbuf, sizeof(sbuf), &slen, NULL));
        TEST_ASSERT_EQUAL_UINT16(alen, slen);
        TEST_ASSERT_EQUAL_MEMORY(abuf, sbuf, alen);
    }
}

static void test_zero_dst_node_id_rejected_and_mtu_ceilings(void) {
    static const uint8_t pl[4] = {1U, 2U, 3U, 4U};
    odx_hdr_t ah = {ODX_FRAME_MAGIC,
                    ODX_PROTO_VERSION,
                    ODX_MSG_CMD_EXEC,
                    1U,
                    odx_flags_with_crc_profile(ODX_FLAG_ADDRESSED, ODX_CRC32C),
                    0x1001U,
                    1U,
                    10U,
                    20U,
                    4U};
    uint8_t buf[ODX_MAX_FRAME_SIZE + 8U];
    uint16_t flen = 0U;

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_NODE_ID, odx_frame_encode_addressed(ODX_CHANNEL_PIPE, 256U, &ah, 0U, pl, buf,
                                                                            sizeof(buf), &flen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_NODE_ID,
                            odx_frame_seal_addressed(ODX_CHANNEL_PIPE, 256U, &ah, 0U, buf, sizeof(buf), &flen, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_NODE_ID,
                            odx_frame_seal(ODX_CHANNEL_PIPE, 256U, &ah, buf, sizeof(buf), &flen, NULL));

    /* Forge valid CRC wire frame with ODX_FLAG_ADDRESSED and dst_node_id = 0x0000 */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_hdr_encode(buf, &ah));
    memcpy(buf + ODX_HDR_SIZE, pl, 4U);
    buf[ODX_HDR_SIZE + 4U] = 0U;
    buf[ODX_HDR_SIZE + 5U] = 0U;
    uint32_t crc = odx_crc_compute(ODX_CRC32C, buf, ODX_HDR_SIZE + 6U);
    odx_le_write_u32(buf + ODX_HDR_SIZE + 6U, crc);
    uint16_t bad_wire_len = ODX_HDR_SIZE + 6U + 4U;

    odx_hdr_t out_h;
    uint16_t out_dst = 0U;
    const uint8_t *out_pl = NULL;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_NODE_ID, odx_frame_validate_addressed(ODX_CHANNEL_PIPE, 256U, buf, bad_wire_len,
                                                                              &out_h, &out_dst, &out_pl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_NODE_ID,
                            odx_frame_validate(ODX_CHANNEL_PIPE, 256U, buf, bad_wire_len, &out_h, &out_pl, NULL));

    /* MTU ceilings accounting for +2 B dst_node_id */
    static uint8_t max_pl[ODX_MAX_FRAME_SIZE];
    memset(max_pl, 0x5AU, sizeof(max_pl));
    struct {
        odx_crc_profile_t prof;
        bool strict;
        uint16_t frame_mtu;
        uint16_t max_ok_pl;
    } cases[4] = {
        {ODX_CRC8_FAST, false, 4096U, 4069U}, /* 24 + 4069 + 2 + 1 = 4096 */
        {ODX_CRC32_K6, true, 4096U, 4066U},   /* 24 + 4066 + 2 + 4 = 4096 */
        {ODX_CRC16_K4, false, 4095U, 4067U},  /* 24 + 4067 + 2 + 2 = 4095 */
        {ODX_CRC32C, true, 4096U, 629U},      /* 24 + 629  + 2 + 4 = 659  */
    };
    for (size_t i = 0U; i < 4U; ++i) {
        uint16_t f = odx_flags_with_crc_profile(ODX_FLAG_NONE, cases[i].prof);
        if (cases[i].strict) { f |= ODX_FLAG_STRICT_HD6; }
        odx_hdr_t mh = {ODX_FRAME_MAGIC,   ODX_PROTO_VERSION, ODX_MSG_BUF_SINGLE, 1U, f, 0x1001U, 2U, 0U, 1U,
                        cases[i].max_ok_pl};
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode_addressed(ODX_CHANNEL_PIPE, cases[i].frame_mtu, &mh, 2U,
                                                                   max_pl, buf, sizeof(buf), &flen, NULL));
        mh.payload_len = (uint16_t)(cases[i].max_ok_pl + 1U);
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED,
                                odx_frame_encode_addressed(ODX_CHANNEL_PIPE, cases[i].frame_mtu, &mh, 2U, max_pl, buf,
                                                           sizeof(buf), &flen, NULL));
    }
}

typedef struct {
    uint32_t err_cnt;
    uint32_t cmd_cnt;
    uint32_t rb_cnt;
} sess_obs_t;

static odx_status_t on_obs_cmd(void *ctx, uint16_t id, const uint8_t *pl, uint16_t len) {
    (void)id;
    (void)pl;
    (void)len;
    ((sess_obs_t *)ctx)->cmd_cnt++;
    return ODX_OK;
}
static void on_obs_rb(void *ctx, uint16_t n, uint32_t o, uint32_t nw) {
    (void)n;
    (void)o;
    (void)nw;
    ((sess_obs_t *)ctx)->rb_cnt++;
}
static void on_obs_err(void *ctx, odx_status_t err, const odx_hdr_t *h) {
    (void)err;
    (void)h;
    ((sess_obs_t *)ctx)->err_cnt++;
}

static void test_bip_buffer_wrap_splitting_dst_node_id(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    sess_obs_t obs;
    memset(&obs, 0, sizeof(obs));
    odx_app_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_cmd_exec = on_obs_cmd;
    cbs.on_peer_reboot = on_obs_rb;
    cbs.on_comm_error = on_obs_err;

    uint8_t rx_buf[512], tx_buf[256];
    odx_session_cfg_t scfg;
    memset(&scfg, 0, sizeof(scfg));
    scfg.io = &bus.pipe_io_b;
    scfg.io_ctx = &bus.ctx_b;
    scfg.callbacks = &cbs;
    scfg.app_ctx = &obs;
    scfg.rx_buf = rx_buf;
    scfg.rx_buf_cap = sizeof(rx_buf);
    scfg.tx_buf = tx_buf;
    scfg.tx_buf_cap = sizeof(tx_buf);
    scfg.node_id = 7U;
    scfg.boot_id = 0x7001U;
    scfg.max_frame_size = 256U;
    odx_session_t sess;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&sess, &scfg));

    /* Advance Bip-Buffer offset so trailing dst_node_id spans byte 511 -> byte 0 */
    static const uint8_t pl[6] = {0x45U, 1U, 2U, 3U, 4U, 5U}; /* Valid 6-byte CBOR bstr */
    odx_hdr_t ch = {ODX_FRAME_MAGIC,
                    ODX_PROTO_VERSION,
                    ODX_MSG_CMD_EXEC,
                    1U,
                    odx_flags_with_crc_profile(ODX_FLAG_NONE, ODX_CRC32C),
                    0x1001U,
                    1U,
                    10U,
                    20U,
                    (uint16_t)sizeof(pl)};
    uint8_t frame_other[64], frame_me[64];
    uint16_t fo_len = 0U, fm_len = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode_addressed(ODX_CHANNEL_PIPE, 256U, &ch, 8U, pl, frame_other,
                                                               sizeof(frame_other), &fo_len, NULL));
    ch.seq_or_req_id = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode_addressed(ODX_CHANNEL_PIPE, 256U, &ch, 7U, pl, frame_me,
                                                               sizeof(frame_me), &fm_len, NULL));
    TEST_ASSERT_EQUAL_UINT16(36U, fo_len);

    uint8_t junk[512];
    memset(junk, 0x99U, sizeof(junk));
    size_t pad = sizeof(rx_buf) - (ODX_HDR_SIZE + sizeof(pl) + 1U); /* splits dst_node_id across wrap */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&sess, junk, pad));
    sess.stats.resync_bytes = 0U;
    sess.stats.frames_bad_node = 0U;

    /* 1. Frame for node 8 wrapped across 511->0 is silently dropped with 0 errors and 0 has_peer */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&sess, frame_other, fo_len));
    TEST_ASSERT_EQUAL_UINT32(0U, obs.cmd_cnt);
    TEST_ASSERT_EQUAL_UINT32(0U, obs.err_cnt);
    TEST_ASSERT_EQUAL_UINT64(0U, sess.stats.frames_bad_node);
    TEST_ASSERT_FALSE(sess.has_peer);

    /* 2. Re-align to split dst_node_id again, send frame addressed to node 7 -> delivered +
     * auto-reply */
    sess.rx_off = 0U;
    sess.rx_count = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&sess, junk, pad));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_feed(&sess, frame_me, fm_len));
    TEST_ASSERT_EQUAL_UINT32(1U, obs.cmd_cnt);
    TEST_ASSERT_TRUE(sess.has_peer);
    TEST_ASSERT_EQUAL_UINT16(1U, sess.peer_node_id);

    uint8_t ack_wire[64];
    size_t ack_n = odx_mock_pipe_pop(&bus.pipe_b_to_a, ack_wire, sizeof(ack_wire));
    TEST_ASSERT_GREATER_THAN_UINT32(ODX_HDR_SIZE, (uint32_t)ack_n);
    odx_hdr_t ah;
    uint16_t ack_dst = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_validate_addressed(ODX_CHANNEL_PIPE, 256U, ack_wire, (uint16_t)ack_n, &ah,
                                                                 &ack_dst, NULL, NULL));
    TEST_ASSERT_EQUAL_UINT8(ODX_MSG_ACK, ah.msg_type);
    TEST_ASSERT_EQUAL_UINT16(1U, ack_dst);
    TEST_ASSERT_EQUAL_UINT16(0U, sess.dst_node_id);
}

#define MD_NODES 4U /* [0]=Master(1), [1]=Slave2, [2]=Slave3, [3]=Slave4 */

typedef struct {
    odx_link_t *links[MD_NODES];
    uint8_t q_buf[8][512];
    uint16_t q_len[8];
    uint8_t q_src[8];
    size_t q_head;
    size_t q_tail;
    size_t q_cnt;
    uint32_t cmd_hits[MD_NODES];
} md_bus_t;

typedef struct {
    md_bus_t *bus;
    uint8_t idx;
} md_io_ctx_t;

static int32_t md_send_bytes(void *ctx, const uint8_t *data, uint16_t len) {
    md_io_ctx_t *mc = (md_io_ctx_t *)ctx;
    md_bus_t *b = mc->bus;
    if ((b->q_cnt >= 8U) || (len > sizeof(b->q_buf[0]))) { return (int32_t)ODX_ERR_TX_BUSY; }
    memcpy(b->q_buf[b->q_tail], data, len);
    b->q_len[b->q_tail] = len;
    b->q_src[b->q_tail] = mc->idx;
    b->q_tail = (b->q_tail + 1U) % 8U;
    b->q_cnt++;
    return (int32_t)len;
}

static void md_pump(md_bus_t *b, uint32_t *now_ms) {
    for (int iter = 0; iter < 16; ++iter) {
        if (b->q_cnt == 0U) {
            for (size_t n = 0U; n < MD_NODES; ++n) {
                (void)odx_link_poll(b->links[n], *now_ms);
            }
            if (b->q_cnt == 0U) { break; }
        }
        while (b->q_cnt > 0U) {
            uint8_t src = b->q_src[b->q_head];
            uint16_t len = b->q_len[b->q_head];
            uint8_t frame[512];
            memcpy(frame, b->q_buf[b->q_head], len);
            b->q_head = (b->q_head + 1U) % 8U;
            b->q_cnt--;
            for (size_t n = 0U; n < MD_NODES; ++n) {
                if ((uint8_t)n != src) {
                    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(b->links[n], frame, len));
                }
            }
        }
        *now_ms += 2U;
    }
}

static odx_status_t md_slave_cmd(void *ctx, int64_t arg) {
    (void)arg;
    md_io_ctx_t *mc = (md_io_ctx_t *)ctx;
    mc->bus->cmd_hits[mc->idx]++;
    return ODX_OK;
}

typedef struct {
    bool done;
    odx_status_t st;
} md_wait_t;

static void md_on_hello(void *ctx, odx_status_t st, const odx_link_hello_info_t *info) {
    (void)info;
    md_wait_t *w = (md_wait_t *)ctx;
    w->st = st;
    w->done = true;
}

static void md_on_cmd(void *ctx, const odx_cmd_result_t *res) {
    md_wait_t *w = (md_wait_t *)ctx;
    w->st = res->status;
    w->done = true;
}

typedef struct {
    uint8_t frame[128];
    uint16_t len;
} md_dgram_cap_t;

static int32_t md_dgram_capture_send(void *ctx, const uint8_t *frame, uint16_t len) {
    md_dgram_cap_t *c = (md_dgram_cap_t *)ctx;
    if (len > sizeof(c->frame)) { return (int32_t)ODX_ERR_MTU_EXCEEDED; }
    memcpy(c->frame, frame, len);
    c->len = len;
    return (int32_t)len;
}

static void md_count_err(void *ctx, odx_status_t err, const odx_hdr_t *hdr) {
    (void)err;
    (void)hdr;
    (*(uint32_t *)ctx)++;
}

static void test_dgram_foreign_crc_ignored_on_shared_bus(void) {
    uint32_t err_cnt[2] = {0U, 0U};
    odx_app_callbacks_t cb0, cb1;
    memset(&cb0, 0, sizeof(cb0));
    memset(&cb1, 0, sizeof(cb1));
    cb0.on_comm_error = md_count_err;
    cb1.on_comm_error = md_count_err;

    uint8_t tx_buf[128];
    odx_dgram_tx_t tx;
    md_dgram_cap_t cap;
    memset(&cap, 0, sizeof(cap));
    odx_dgram_io_t dummy_io = {md_dgram_capture_send, NULL, NULL};
    odx_dgram_tx_cfg_t tcfg = {&dummy_io, &cap, tx_buf, sizeof(tx_buf), 2U, 0x2002U, 0U, 0U, 128U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_init(&tx, &tcfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_tx_configure_mtu(&tx, 128U, ODX_CRC8_FAST, false));
    odx_dgram_tx_set_dst_node_id(&tx, 1U);

    odx_dgram_rx_t rx_target, rx_other;
    odx_dgram_rx_cfg_t rcfg = {NULL, &cb0, &err_cnt[0], ODX_NODE_ID_ANY, 0U, NULL, 0U, 128U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_init(&rx_target, &rcfg));
    odx_dgram_rx_set_local_node_id(&rx_target, 1U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_configure_mtu(&rx_target, 128U, ODX_CRC8_FAST, false));

    rcfg.callbacks = &cb1;
    rcfg.app_ctx = &err_cnt[1];
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_rx_init(&rx_other, &rcfg));
    odx_dgram_rx_set_local_node_id(&rx_other, 3U);

    static const uint8_t rec[2] = {0x12U, 0x34U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_push_record(&tx, 5U, 100U, rec, sizeof(rec)));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_flush(&tx));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx_target, cap.frame, cap.len, 100U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_feed(&rx_other, cap.frame, cap.len, 100U));
    TEST_ASSERT_EQUAL_UINT64(1U, rx_target.stats.records_ok);
    TEST_ASSERT_EQUAL_UINT64(0U, rx_other.stats.frames_bad_crc);
    TEST_ASSERT_EQUAL_UINT32(0U, err_cnt[0] + err_cnt[1]);
}

static void test_multidrop_shared_bus_and_broadcast(void) {
    static odx_link_t links[MD_NODES];
    static odx_link_entry_t entries[MD_NODES][4];
    static odx_link_rx_sample_t caches[MD_NODES][4];
    static uint8_t dtx[MD_NODES][512], prx[MD_NODES][1024], ptx[MD_NODES][512];
    static int32_t params[MD_NODES];
    md_bus_t bus;
    memset(&bus, 0, sizeof(bus));
    md_io_ctx_t io_ctx[MD_NODES];
    odx_pipe_io_t pio[MD_NODES];

    for (size_t i = 0U; i < MD_NODES; ++i) {
        bus.links[i] = &links[i];
        io_ctx[i].bus = &bus;
        io_ctx[i].idx = (uint8_t)i;
        pio[i].send_bytes = md_send_bytes;
        pio[i].get_tick_ms = NULL;
        pio[i].crc = NULL;

        odx_link_cfg_t cfg;
        odx_link_cfg_init(&cfg, (uint16_t)(i + 1U), (uint32_t)(0xB001U + i));
        cfg.pipe_io = &pio[i];
        cfg.pipe_io_ctx = &io_ctx[i];
        cfg.dgram_tx_buf = dtx[i];
        cfg.dgram_tx_buf_cap = sizeof(dtx[i]);
        cfg.pipe_rx_buf = prx[i];
        cfg.pipe_rx_buf_cap = sizeof(prx[i]);
        cfg.pipe_tx_buf = ptx[i];
        cfg.pipe_tx_buf_cap = sizeof(ptx[i]);
        cfg.entries = entries[i];
        cfg.entries_cap = 4U;
        cfg.rx_cache = caches[i];
        cfg.rx_cache_cap = 4U;
        cfg.crc_profile = (i == 1U) ? ODX_CRC8_FAST : ODX_CRC32C;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&links[i], &cfg));
        if (i > 0U) {
            params[i] = (int32_t)(i * 10);
            TEST_ASSERT_EQUAL_INT32(ODX_OK,
                                    odx_link_param_bind_i32(&links[i], 1U, "val", &params[i], -100, 1000, ODX_RW));
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&links[i], 2U, "ping", md_slave_cmd, &io_ctx[i], ODX_RW));
        }
    }
    uint32_t now_ms = 10U;
    md_wait_t w;
    odx_link_select_peer(&links[0], 2U);
    TEST_ASSERT_EQUAL_UINT16(2U, odx_link_get_dst_node_id(&links[0]));
    memset(&w, 0, sizeof(w));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&links[0], 500U, md_on_hello, &w));
    md_pump(&bus, &now_ms);
    TEST_ASSERT_TRUE(w.done && (w.st == ODX_OK));
    TEST_ASSERT_EQUAL_INT32(ODX_CRC32C, links[0].active_crc_profile);

    memset(&w, 0, sizeof(w));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_i32(&links[0], 1U, 77, false, 500U, md_on_cmd, &w));
    md_pump(&bus, &now_ms);
    TEST_ASSERT_TRUE(w.done && (w.st == ODX_OK));
    TEST_ASSERT_EQUAL_INT32(77, params[1]);
    TEST_ASSERT_EQUAL_INT32(20, params[2]);
    TEST_ASSERT_FALSE(links[2].session.has_peer || links[3].session.has_peer);
    TEST_ASSERT_EQUAL_UINT64(0U, links[2].session.stats.frames_bad_node + links[3].session.stats.frames_bad_node);

    odx_link_select_peer(&links[0], 3U);
    memset(&w, 0, sizeof(w));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&links[0], 500U, md_on_hello, &w));
    md_pump(&bus, &now_ms);
    TEST_ASSERT_TRUE(w.done && (w.st == ODX_OK));
    memset(&w, 0, sizeof(w));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_i32(&links[0], 1U, 99, false, 500U, md_on_cmd, &w));
    md_pump(&bus, &now_ms);
    TEST_ASSERT_TRUE(w.done && (w.st == ODX_OK));
    TEST_ASSERT_EQUAL_INT32(99, params[2]);
    TEST_ASSERT_EQUAL_UINT64(0U, links[1].session.stats.frames_bad_node + links[1].session.stats.frames_bad_crc +
                                     links[3].session.stats.frames_bad_node);

    uint64_t prev_s3_dgram = links[2].dgram_rx.stats.records_ok;
    links[0].dgram_tx.cfg.flush_interval_ms = 5000U;
    links[0].dgram_tx.cfg.ttl_ms = 5000U;
    static const uint8_t srec[2] = {0x55U, 0x66U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_dgram_push_record(&links[0].dgram_tx, 10U, now_ms, srec, 2U));
    TEST_ASSERT_EQUAL_UINT16(1U, links[0].dgram_tx.pending_rec_count);

    odx_link_select_peer(&links[0], ODX_NODE_ID_BROADCAST);
    TEST_ASSERT_EQUAL_UINT16(ODX_NODE_ID_BROADCAST, odx_link_get_dst_node_id(&links[0]));
    TEST_ASSERT_EQUAL_UINT16(ODX_NODE_ID_ANY, links[0].cfg.expected_node_id);
    TEST_ASSERT_FALSE(links[0].session.has_peer);
    md_pump(&bus, &now_ms);
    TEST_ASSERT_GREATER_THAN_UINT32(0U, (uint32_t)(links[2].dgram_rx.stats.records_ok - prev_s3_dgram));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_cmd_exec(&links[0].session, 2U, NULL, 0U, NULL));
    md_pump(&bus, &now_ms);
    TEST_ASSERT_EQUAL_UINT32(1U, bus.cmd_hits[1]);
    TEST_ASSERT_EQUAL_UINT32(1U, bus.cmd_hits[2]);
    TEST_ASSERT_EQUAL_UINT32(1U, bus.cmd_hits[3]);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_unaddressed_compat_and_profiles);
    RUN_TEST(test_zero_dst_node_id_rejected_and_mtu_ceilings);
    RUN_TEST(test_bip_buffer_wrap_splitting_dst_node_id);
    RUN_TEST(test_dgram_foreign_crc_ignored_on_shared_bus);
    RUN_TEST(test_multidrop_shared_bus_and_broadcast);
    return UNITY_END();
}
