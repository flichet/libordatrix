/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include <string.h>
#include "ordatrix/odx_blob.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_link.h"
#include "ordatrix/odx_session.h"
#include "ordatrix/odx_xfer.h"
#include "../src/odx_link_internal.h"

void setUp(void) {}

void tearDown(void) {}

typedef struct {
    odx_link_t *peer_a;
    odx_link_t *peer_b;
    uint32_t now_ms;
    int32_t pipe_rc_a;
    int32_t pipe_rc_b;
    uint32_t hello_cb;
    uint32_t browse_done;
    uint32_t xfer_done;
    odx_status_t xfer_st;
    uint32_t ready_cb;
    uint32_t commit_cb;
    uint32_t abort_cb;
} deep_ctx_t;

static int32_t dp_send_a(void *c, const uint8_t *d, uint16_t l) {
    deep_ctx_t *x = (deep_ctx_t *)c;
    if (x->pipe_rc_a < 0) { return x->pipe_rc_a; }
    if (x->peer_b != NULL) { (void)odx_link_feed_bytes(x->peer_b, d, l); }
    return (int32_t)l;
}

static uint32_t dp_tick(void *c) { return ((deep_ctx_t *)c)->now_ms; }

static void hx_send_hello_resp(odx_link_t *lnk, const uint8_t *cbor, uint16_t clen) {
    uint8_t fr[160];
    odx_hdr_t h = {0};
    uint16_t fl = 0U;
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = ODX_PROTO_VERSION;
    h.msg_type = ODX_MSG_SCHEMA_RESP;
    h.flags = ODX_FLAG_IS_RESPONSE;
    h.node_id = 2U;
    h.boot_id = 20U;
    h.schema_or_cmd = 0xFF00U;
    h.seq_or_req_id = lnk->pending_schema_req_id;
    h.payload_len = clen;
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_frame_encode(ODX_CHANNEL_UNIFIED, sizeof(fr), &h, cbor, fr, sizeof(fr), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(lnk, fr, fl));
}

static int32_t hx_dgram_ok(void *c, const uint8_t *d, uint16_t l) {
    (void)c;
    (void)d;
    return (int32_t)l;
}

static int32_t hx_pipe_fail(void *c, const uint8_t *d, uint16_t l) {
    (void)c;
    (void)d;
    (void)l;
    return (int32_t)ODX_ERR_IO;
}

typedef struct {
    odx_link_t *lnk;
    odx_link_cfg_t *cfg;
    bool reinit_on_send;
    int32_t send_rc;
    uint32_t done_cnt;
} hx_re_t;

static int32_t hx_re_send(void *c, const uint8_t *d, uint16_t l) {
    (void)d;
    hx_re_t *r = (hx_re_t *)c;
    if (r->reinit_on_send) {
        r->reinit_on_send = false;
        (void)odx_link_init(r->lnk, r->cfg);
        return (int32_t)ODX_ERR_IO;
    }
    return (r->send_rc < 0) ? r->send_rc : (int32_t)l;
}

static uint32_t hx_re_tick(void *c) {
    (void)c;
    return 50U;
}

static void hx_done_reinit(void *c, const odx_cmd_result_t *res) {
    (void)res;
    hx_re_t *r = (hx_re_t *)c;
    r->done_cnt++;
    (void)odx_link_init(r->lnk, r->cfg);
}

static int32_t hx_re_reader(void *c, uint32_t off, uint8_t *dst, uint16_t l) {
    (void)c;
    (void)off;
    memset(dst, 0x22, l);
    return (int32_t)l;
}

void test_link_hello_caps_negotiation_and_bad_frames(void) {
    odx_link_t lnk;
    odx_link_cfg_t cfg;
    odx_link_entry_t ents[2];
    uint8_t prx[256], ptx[128], dtx[128], cbor[96];
    deep_ctx_t ctx = {0};
    const odx_pipe_io_t pio = {dp_send_a, dp_tick, NULL};
    const odx_dgram_io_t dio = {NULL, NULL, NULL};

    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.pipe_io = &pio;
    cfg.pipe_io_ctx = &ctx;
    cfg.pipe_max_frame = 128U;
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.dgram_io = &dio;
    cfg.dgram_io_ctx = &ctx;
    cfg.dgram_max_frame = 1024U;
    cfg.dgram_tx_buf = dtx;
    cfg.dgram_tx_buf_cap = sizeof(dtx);
    cfg.entries = ents;
    cfg.entries_cap = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    TEST_ASSERT_TRUE(lnk.negotiated_pipe_mtu <= 128U);

    /* Drive HELLO SCHEMA_RESP decoding error permutations + CRC32_K6 + small peer MTU negotiation
     */
    odx_cbor_enc_t enc;
    static const char *const k_dup_keys[] = {"node_id",  "dgram_ep", "count",      "dgram_mtu",
                                             "pipe_mtu", "crc",      "strict_hd6", "hash"};
    for (size_t i = 0U; i < sizeof(k_dup_keys) / sizeof(k_dup_keys[0]); ++i) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&lnk, 1000U, NULL, NULL));
        odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
        (void)odx_cbor_enc_map(&enc, 2U);
        (void)odx_cbor_enc_cstr(&enc, k_dup_keys[i]);
        (void)odx_cbor_enc_uint(&enc, 1U);
        (void)odx_cbor_enc_cstr(&enc, k_dup_keys[i]);
        (void)odx_cbor_enc_uint(&enc, 1U);
        hx_send_hello_resp(&lnk, cbor, (uint16_t)odx_cbor_enc_size(&enc));
    }
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&lnk, 1000U, NULL, NULL));
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 4U);
    (void)odx_cbor_enc_cstr(&enc, "node_id");
    (void)odx_cbor_enc_uint(&enc, 2U);
    (void)odx_cbor_enc_cstr(&enc, "dgram_ep");
    (void)odx_cbor_enc_uint(&enc, 10U);
    (void)odx_cbor_enc_cstr(&enc, "count");
    (void)odx_cbor_enc_uint(&enc, (uint64_t)ODX_LINK_MAX_USER_ID + 1ULL);
    (void)odx_cbor_enc_cstr(&enc, "unknown");
    (void)odx_cbor_enc_cstr(&enc, "skip");
    hx_send_hello_resp(&lnk, cbor, (uint16_t)odx_cbor_enc_size(&enc));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&lnk, 1000U, NULL, NULL));
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 1U);
    (void)odx_cbor_enc_cstr(&enc, "crc");
    (void)odx_cbor_enc_uint(&enc, 9U);
    hx_send_hello_resp(&lnk, cbor, (uint16_t)odx_cbor_enc_size(&enc));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&lnk, 1000U, NULL, NULL));
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 1U);
    (void)odx_cbor_enc_cstr(&enc, "node_id");
    (void)odx_cbor_enc_uint(&enc, 2U);
    hx_send_hello_resp(&lnk, cbor, (uint16_t)odx_cbor_enc_size(&enc));

    /* Invalid peer_pipe_mtu < 64, then valid small MTU 64 + CRC32_K6 + strict_hd6 */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&lnk, 1000U, NULL, NULL));
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 7U);
    (void)odx_cbor_enc_cstr(&enc, "node_id");
    (void)odx_cbor_enc_uint(&enc, 2U);
    (void)odx_cbor_enc_cstr(&enc, "dgram_ep");
    (void)odx_cbor_enc_uint(&enc, 10U);
    (void)odx_cbor_enc_cstr(&enc, "count");
    (void)odx_cbor_enc_uint(&enc, 0U);
    (void)odx_cbor_enc_cstr(&enc, "dgram_mtu");
    (void)odx_cbor_enc_uint(&enc, 64U);
    (void)odx_cbor_enc_cstr(&enc, "pipe_mtu");
    (void)odx_cbor_enc_uint(&enc, 64U);
    (void)odx_cbor_enc_cstr(&enc, "crc");
    (void)odx_cbor_enc_uint(&enc, (uint64_t)ODX_CRC32_K6);
    (void)odx_cbor_enc_cstr(&enc, "strict_hd6");
    (void)odx_cbor_enc_uint(&enc, 1U);
    hx_send_hello_resp(&lnk, cbor, (uint16_t)odx_cbor_enc_size(&enc));
}

void test_hello_hd6_unified_clamp_and_tx_failure(void) {
    odx_link_t lnk;
    odx_link_cfg_t cfg;
    odx_link_entry_t ents[2];
    static uint8_t prx[2048], ptx[1024], dtx[1024], cbor[96];
    deep_ctx_t ctx = {0};
    const odx_pipe_io_t pio = {dp_send_a, dp_tick, NULL};
    const odx_pipe_io_t bad_pio = {hx_pipe_fail, dp_tick, NULL};
    const odx_dgram_io_t dio = {hx_dgram_ok, dp_tick, NULL};

    /* Separate pipe+dgram with strict_hd6 + pipe_max_frame=1024 -> clamps both d_mtu and p_mtu to
     * hd_cap (659) */
    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.pipe_io = &pio;
    cfg.pipe_io_ctx = &ctx;
    cfg.pipe_max_frame = 1024U;
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.dgram_io = &dio;
    cfg.dgram_io_ctx = &ctx;
    cfg.dgram_max_frame = 1024U;
    cfg.dgram_tx_buf = dtx;
    cfg.dgram_tx_buf_cap = sizeof(dtx);
    cfg.strict_hd6 = true;
    cfg.entries = ents;
    cfg.entries_cap = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&lnk, 1000U, NULL, NULL));
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 6U);
    (void)odx_cbor_enc_cstr(&enc, "node_id");
    (void)odx_cbor_enc_uint(&enc, 2U);
    (void)odx_cbor_enc_cstr(&enc, "dgram_ep");
    (void)odx_cbor_enc_uint(&enc, 10U);
    (void)odx_cbor_enc_cstr(&enc, "count");
    (void)odx_cbor_enc_uint(&enc, 0U);
    (void)odx_cbor_enc_cstr(&enc, "dgram_mtu");
    (void)odx_cbor_enc_uint(&enc, 1000U);
    (void)odx_cbor_enc_cstr(&enc, "pipe_mtu");
    (void)odx_cbor_enc_uint(&enc, 1000U);
    (void)odx_cbor_enc_cstr(&enc, "strict_hd6");
    (void)odx_cbor_enc_uint(&enc, 1U);
    hx_send_hello_resp(&lnk, cbor, (uint16_t)odx_cbor_enc_size(&enc));
    TEST_ASSERT_TRUE(lnk.negotiated_pipe_mtu <= 659U);

    /* Unified mode: pipe_max_frame=128, dgram_max_frame=256 -> local_caps clamps d_mtu to p_mtu
     * (128) */
    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.pipe_io = &pio;
    cfg.pipe_io_ctx = &ctx;
    cfg.pipe_max_frame = 128U;
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = 128U;
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = 256U;
    cfg.dgram_max_frame = 256U;
    cfg.dgram_tx_buf = dtx;
    cfg.dgram_tx_buf_cap = 256U;
    cfg.entries = ents;
    cfg.entries_cap = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&lnk, 1000U, NULL, NULL));
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 6U);
    (void)odx_cbor_enc_cstr(&enc, "node_id");
    (void)odx_cbor_enc_uint(&enc, 2U);
    (void)odx_cbor_enc_cstr(&enc, "dgram_ep");
    (void)odx_cbor_enc_uint(&enc, 10U);
    (void)odx_cbor_enc_cstr(&enc, "count");
    (void)odx_cbor_enc_uint(&enc, 0U);
    (void)odx_cbor_enc_cstr(&enc, "dgram_mtu");
    (void)odx_cbor_enc_uint(&enc, 256U);
    (void)odx_cbor_enc_cstr(&enc, "pipe_mtu");
    (void)odx_cbor_enc_uint(&enc, 96U);
    (void)odx_cbor_enc_cstr(&enc, "crc");
    (void)odx_cbor_enc_uint(&enc, (uint64_t)ODX_CRC16_K4);
    hx_send_hello_resp(&lnk, cbor, (uint16_t)odx_cbor_enc_size(&enc));

    /* Failing send_bytes during odx_link_connect_async and odx_link_send_hello_ep */
    cfg.pipe_io = &bad_pio;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_link_connect_async(&lnk, 1000U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_link_send_hello_ep(&lnk, 200U, 1000U, NULL, NULL));
}

static void test_hello_invalid_crc_and_xfer_reinit_callbacks(void) {
    static uint8_t rx[1024], tx[1024], dtx[256], cbor[64];
    odx_link_entry_t ents[4];
    odx_link_t lnk;
    odx_link_cfg_t cfg;
    hx_re_t rx_ctx = {&lnk, &cfg, false, 0, 0};
    odx_pipe_io_t pio = {hx_re_send, hx_re_tick, NULL};
    odx_link_cfg_init(&cfg, 1U, 10U);
    cfg.pipe_io = &pio;
    cfg.pipe_io_ctx = &rx_ctx;
    cfg.pipe_rx_buf = rx;
    cfg.pipe_rx_buf_cap = sizeof(rx);
    cfg.pipe_tx_buf = tx;
    cfg.pipe_tx_buf_cap = sizeof(tx);
    cfg.dgram_tx_buf = dtx;
    cfg.dgram_tx_buf_cap = sizeof(dtx);
    cfg.pipe_max_frame = 256U;
    cfg.dgram_max_frame = 256U;
    cfg.entries = ents;
    cfg.entries_cap = 4U;
    cfg.local_dgram_ep = 77U;
    cfg.crc_profile = ODX_CRC32C;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));

    /* Hello local_dgram_ep != 0, NULL args, invalid crc > ODX_CRC32_K6, and CRC16_K4+strict_hd6
     * failure */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_hello_req_async(NULL, 100U, NULL, NULL));
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 2U);
    (void)odx_cbor_enc_cstr(&enc, "dgram_ep");
    (void)odx_cbor_enc_uint(&enc, 55U);
    (void)odx_cbor_enc_cstr(&enc, "crc");
    (void)odx_cbor_enc_uint(&enc, 9U);
    TEST_ASSERT_NOT_EQUAL_INT32(ODX_OK, odx_link_handle_hello_cmd(&lnk, cbor, (uint16_t)odx_cbor_enc_size(&enc)));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_handle_hello_cmd(&lnk, NULL, 0U));
    static const uint8_t empty_map[1] = {0xA0U};
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_MISSING, odx_link_handle_hello_cmd(&lnk, empty_map, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&lnk, 100U, NULL, NULL));
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 4U);
    (void)odx_cbor_enc_cstr(&enc, "node_id");
    (void)odx_cbor_enc_uint(&enc, 2U);
    (void)odx_cbor_enc_cstr(&enc, "dgram_ep");
    (void)odx_cbor_enc_uint(&enc, 10U);
    (void)odx_cbor_enc_cstr(&enc, "count");
    (void)odx_cbor_enc_uint(&enc, 0U);
    (void)odx_cbor_enc_cstr(&enc, "crc");
    (void)odx_cbor_enc_uint(&enc, 9U);
    hx_send_hello_resp(&lnk, cbor, (uint16_t)odx_cbor_enc_size(&enc));
    TEST_ASSERT_NOT_EQUAL_INT32(ODX_OK, odx_link_apply_negotiation(&lnk, 128U, 10U, ODX_CRC32C, false, false));
    (void)odx_link_apply_negotiation(&lnk, 128U, 128U, ODX_CRC16_K4, true, true);

    /* Re-entrant init inside send_bytes on send_buf, send_buf_reader, chunk poll, finish poll, and
     * timeout */
    uint8_t p4[4] = {1U, 2U, 3U, 4U};
    rx_ctx.reinit_on_send = true;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_send_buf(&lnk, 1U, p4, 4U, ODX_QOS_BULK, hx_done_reinit, &rx_ctx));
    rx_ctx.reinit_on_send = true;
    TEST_ASSERT_EQUAL_INT32(
        ODX_ERR_IO, odx_send_buf_reader(&lnk, 1U, 600U, hx_re_reader, NULL, ODX_QOS_BULK, hx_done_reinit, &rx_ctx));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&lnk, 1U, p4, 4U, ODX_QOS_BULK, hx_done_reinit, &rx_ctx));
    (void)odx_link_poll(&lnk, 2000U); /* expires single & re-inits */
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_send_buf_reader(&lnk, 1U, 600U, hx_re_reader, NULL, ODX_QOS_BULK, hx_done_reinit, &rx_ctx));
    (void)odx_link_poll(&lnk, 4000U); /* expires tx_xfer & re-inits */
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_send_buf_reader(&lnk, 1U, 600U, hx_re_reader, NULL, ODX_QOS_BULK, hx_done_reinit, &rx_ctx));
    lnk.tx_xfer.wait_start_ack = false;
    rx_ctx.reinit_on_send = true;
    (void)odx_link_poll(&lnk, 4050U); /* chunk send re-inits */
    TEST_ASSERT_TRUE(rx_ctx.done_cnt >= 2U);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_link_hello_caps_negotiation_and_bad_frames);
    RUN_TEST(test_hello_hd6_unified_clamp_and_tx_failure);
    RUN_TEST(test_hello_invalid_crc_and_xfer_reinit_callbacks);
    return UNITY_END();
}
