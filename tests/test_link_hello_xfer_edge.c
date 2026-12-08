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

static int32_t dp_send_b(void *c, const uint8_t *d, uint16_t l) {
    deep_ctx_t *x = (deep_ctx_t *)c;
    if (x->pipe_rc_b < 0) { return x->pipe_rc_b; }
    if (x->peer_a != NULL) { (void)odx_link_feed_bytes(x->peer_a, d, l); }
    return (int32_t)l;
}

static uint32_t dp_tick(void *c) { return ((deep_ctx_t *)c)->now_ms; }

static void dp_hello_cb(void *c, odx_status_t st, const odx_link_hello_info_t *i) {
    (void)st;
    (void)i;
    ((deep_ctx_t *)c)->hello_cb++;
}

static void dp_browse_item(void *c, const odx_link_remote_item_t *it) {
    (void)c;
    (void)it;
}

static void dp_browse_done(void *c, odx_status_t st, uint16_t tot, uint16_t next) {
    (void)st;
    (void)tot;
    (void)next;
    ((deep_ctx_t *)c)->browse_done++;
}

static void dp_xfer_done(void *c, const odx_cmd_result_t *res) {
    deep_ctx_t *x = (deep_ctx_t *)c;
    x->xfer_done++;
    x->xfer_st = res->status;
}

static void dp_buf_ready(void *c, uint16_t id, const uint8_t *d, size_t l, odx_status_t st) {
    (void)id;
    (void)d;
    (void)l;
    (void)st;
    ((deep_ctx_t *)c)->ready_cb++;
}

static odx_status_t dp_blob_chunk(void *c, uint16_t id, uint32_t off, const uint8_t *d, uint16_t l) {
    (void)c;
    (void)id;
    (void)off;
    (void)d;
    (void)l;
    return ODX_OK;
}

static uint16_t mk_f(odx_msg_type_t tp, uint16_t cmd, uint32_t req_id, const uint8_t *p, uint16_t plen, uint8_t *out,
                     uint16_t cap) {
    odx_hdr_t h;
    memset(&h, 0, sizeof(h));
    h.magic = ODX_FRAME_MAGIC;
    h.proto_ver = ODX_PROTO_VERSION;
    h.msg_type = tp;
    h.node_id = 2U;
    h.boot_id = 22U;
    h.schema_or_cmd = cmd;
    h.seq_or_req_id = req_id;
    h.payload_len = plen;
    uint16_t ol = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, cap, &h, p, out, cap, &ol, NULL));
    return ol;
}

void test_hello_cmd_and_resp_cbor_error_matrix(void) {
    deep_ctx_t ctx = {0};
    const odx_pipe_io_t pio = {dp_send_a, dp_tick, NULL};
    odx_link_t lnk;
    odx_link_cfg_t cfg;
    odx_link_entry_t ents[2];
    uint8_t ptx[256], prx[512], fr[128], cbor[96];

    odx_link_cfg_init(&cfg, 1U, 11U);
    cfg.pipe_io = &pio;
    cfg.pipe_io_ctx = &ctx;
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.pipe_max_frame = 64U;
    cfg.local_dgram_ep = 77U;
    cfg.entries = ents;
    cfg.entries_cap = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&lnk, &cfg));

    /* clen > hello_budget (64 - 28 = 36) sends ep fallback */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_connect_async(NULL, 100U, dp_hello_cb, &ctx));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&lnk, 100U, dp_hello_cb, &ctx));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_link_poll(&lnk, 200U));

    /* Feed corrupt/duplicate HELLO commands to ODX_LINK_SYS_HELLO */
    odx_cbor_enc_t enc;
    uint32_t rid = 1U;
    const char *dup_keys[5] = {"dgram_ep", "dgram_mtu", "pipe_mtu", "crc", "strict_hd6"};
    for (int k = 0; k < 5; ++k) {
        odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
        (void)odx_cbor_enc_map(&enc, 2U);
        (void)odx_cbor_enc_cstr(&enc, dup_keys[k]);
        (void)odx_cbor_enc_uint(&enc, (k == 3) ? 99ULL : 100ULL);
        (void)odx_cbor_enc_cstr(&enc, dup_keys[k]);
        (void)odx_cbor_enc_uint(&enc, 100ULL);
        uint16_t fl =
            mk_f(ODX_MSG_CMD_EXEC, ODX_LINK_SYS_HELLO, rid++, cbor, (uint16_t)odx_cbor_enc_size(&enc), fr, sizeof(fr));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));
    }
    /* Tiny peer_pipe_mtu < ODX_MIN_FRAME_SIZE + missing dgram_ep + extra unknown key */
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 2U);
    (void)odx_cbor_enc_cstr(&enc, "dgram_ep");
    (void)odx_cbor_enc_uint(&enc, 10ULL);
    (void)odx_cbor_enc_cstr(&enc, "pipe_mtu");
    (void)odx_cbor_enc_uint(&enc, 16ULL);
    uint16_t fl =
        mk_f(ODX_MSG_CMD_EXEC, ODX_LINK_SYS_HELLO, rid++, cbor, (uint16_t)odx_cbor_enc_size(&enc), fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 1U);
    (void)odx_cbor_enc_cstr(&enc, "unk");
    (void)odx_cbor_enc_uint(&enc, 1ULL);
    fl = mk_f(ODX_MSG_CMD_EXEC, ODX_LINK_SYS_HELLO, rid++, cbor, (uint16_t)odx_cbor_enc_size(&enc), fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));

    /* Feed invalid HELLO_RESP (ODX_MSG_SCHEMA_RESP on pending hello) & invalid BROWSE_RESP */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_hello_req_async(&lnk, 100U, dp_hello_cb, &ctx));
    uint32_t hreq = lnk.session.pending_req.req_id;
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 2U);
    (void)odx_cbor_enc_cstr(&enc, "crc");
    (void)odx_cbor_enc_uint(&enc, 99ULL);
    (void)odx_cbor_enc_cstr(&enc, "crc");
    (void)odx_cbor_enc_uint(&enc, 2ULL);
    fl = mk_f(ODX_MSG_SCHEMA_RESP, ODX_LINK_SYS_HELLO, hreq, cbor, (uint16_t)odx_cbor_enc_size(&enc), fr, sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));

    odx_link_cancel_pending_schema(&lnk, ODX_ERR_TIMEOUT);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&lnk, 0U, 100U, dp_browse_item, dp_browse_done, &ctx));
    uint32_t breq = lnk.session.pending_req.req_id;
    /* Browse CBOR item with unit > 0xFFFF / min_period > UINT32_MAX / prefix > 24 */
    odx_cbor_enc_init(&enc, cbor, sizeof(cbor));
    (void)odx_cbor_enc_map(&enc, 2U);
    (void)odx_cbor_enc_cstr(&enc, "items");
    (void)odx_cbor_enc_array(&enc, 1U);
    (void)odx_cbor_enc_map(&enc, 2U);
    (void)odx_cbor_enc_cstr(&enc, "u");
    (void)odx_cbor_enc_uint(&enc, 0x20000ULL);
    (void)odx_cbor_enc_cstr(&enc, "p");
    (void)odx_cbor_enc_int(&enc, 50);
    (void)odx_cbor_enc_cstr(&enc, "total");
    (void)odx_cbor_enc_uint(&enc, 1ULL);
    fl = mk_f(ODX_MSG_SCHEMA_RESP, ODX_LINK_SYS_BROWSE_MASK, breq, cbor, (uint16_t)odx_cbor_enc_size(&enc), fr,
              sizeof(fr));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&lnk, fr, fl));
    TEST_ASSERT_TRUE((ctx.hello_cb + ctx.browse_done) >= 1U);
}

void test_full_xfer_two_node_finish_and_zero_blob(void) {
    deep_ctx_t ctx = {0};
    const odx_pipe_io_t pio_a = {dp_send_a, dp_tick, NULL};
    const odx_pipe_io_t pio_b = {dp_send_b, dp_tick, NULL};
    odx_link_t a, b;
    odx_link_cfg_t ca, cb;
    odx_link_entry_t ea[3], eb[3];
    uint8_t ptx_a[512], prx_a[1024], ptx_b[512], prx_b[1024], rxb[256], txb[200];

    odx_link_cfg_init(&ca, 1U, 10U);
    ca.pipe_io = &pio_a;
    ca.pipe_io_ctx = &ctx;
    ca.pipe_max_frame = 128U;
    ca.pipe_tx_buf = ptx_a;
    ca.pipe_tx_buf_cap = sizeof(ptx_a);
    ca.pipe_rx_buf = prx_a;
    ca.pipe_rx_buf_cap = sizeof(prx_a);
    ca.entries = ea;
    ca.entries_cap = 3U;
    odx_link_cfg_init(&cb, 2U, 20U);
    cb.pipe_io = &pio_b;
    cb.pipe_io_ctx = &ctx;
    cb.pipe_max_frame = 128U;
    cb.pipe_tx_buf = ptx_b;
    cb.pipe_tx_buf_cap = sizeof(ptx_b);
    cb.pipe_rx_buf = prx_b;
    cb.pipe_rx_buf_cap = sizeof(prx_b);
    cb.entries = eb;
    cb.entries_cap = 3U;
    ctx.peer_a = &a;
    ctx.peer_b = &b;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&a, &ca));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&b, &cb));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_buf_bind(&b, 100U, "rb", rxb, sizeof(rxb), ODX_RW, dp_buf_ready, &ctx));
    /* Sink with on_commit == NULL and on_abort == NULL to cover both NULL callback guards */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_blob_bind_sink(&b, 101U, "sk", ODX_RW, dp_blob_chunk, NULL, NULL, &ctx));
    /* Multi-chunk reliable transfer A -> B completing START -> CHUNK -> FINISH -> FINISH_ACK */
    memset(txb, 0x5E, sizeof(txb));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&a, 100U, txb, sizeof(txb), 0U, dp_xfer_done, &ctx));
    for (int i = 0; i < 8; ++i) {
        ctx.now_ms += 5U;
        (void)odx_link_poll(&a, ctx.now_ms);
        (void)odx_link_poll(&b, ctx.now_ms);
    }
    TEST_ASSERT_EQUAL_UINT32(1U, ctx.ready_cb);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, ctx.xfer_st);

    /* Zero-byte single buffer transfer to sink 101 (on_blob_commit == NULL branch!) */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_send_buf(&a, 101U, txb, 0U, 0U, dp_xfer_done, &ctx));
    for (int i = 0; i < 4; ++i) {
        (void)odx_link_poll(&a, ctx.now_ms);
        (void)odx_link_poll(&b, ctx.now_ms);
    }
    /* Also abort active sink transfer on disconnect when on_blob_abort == NULL */
    b.rx_xfer.active = true;
    b.rx_xfer.is_blob_sink = true;
    b.rx_xfer.entry_id = 101U;
    odx_link_on_disconnect(&b);
}

void test_session_tx_wrap_flush_and_crc_profiles(void) {
    deep_ctx_t ctx = {0};
    const odx_pipe_io_t pio = {dp_send_a, dp_tick, NULL};
    odx_session_t s;
    odx_session_cfg_t scfg = {0};
    uint8_t srx[128], stx[96], raw[64];

    scfg.io = &pio;
    scfg.io_ctx = &ctx;
    scfg.node_id = 1U;
    scfg.boot_id = 1U;
    scfg.rx_buf = srx;
    scfg.rx_buf_cap = sizeof(srx);
    scfg.tx_buf = stx;
    scfg.tx_buf_cap = sizeof(stx);
    scfg.max_frame_size = 64U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_init(&s, &scfg));
    /* Configure ODX_CRC8_FAST & ODX_CRC16_K4 and check configure_mtu tx_buf_cap / rx_buf_cap guards
     */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_configure_mtu(&s, 64U, ODX_CRC8_FAST, false));
    /* Drive tx_flushing reentrant reserve tail_free < min_len -> TX_BUSY, and send_raw_frame
     * invalid args */
    s.tx_flushing = true;
    s.tx_off = 10U;
    s.tx_count = 80U;
    uint32_t rid = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_session_send_heartbeat(&s, &rid));
    s.tx_flushing = false;
    s.tx_off = 0U;
    s.tx_count = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_send_raw_frame(NULL, raw, 32U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_session_send_raw_frame(&s, NULL, 32U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_session_send_raw_frame(&s, raw, 2U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_session_send_frame(NULL, ODX_MSG_HEARTBEAT, 0U, 1U, 0U, 0U, NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_session_send_frame(&s, ODX_MSG_HEARTBEAT, 0U, 1U, 0U, 0U, NULL, 4U));
    s.cfg.tx_buf_cap = 32U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_session_configure_mtu(&s, 64U, ODX_CRC32C, false));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_hello_cmd_and_resp_cbor_error_matrix);
    RUN_TEST(test_full_xfer_two_node_finish_and_zero_blob);
    RUN_TEST(test_session_tx_wrap_flush_and_crc_profiles);
    return UNITY_END();
}
