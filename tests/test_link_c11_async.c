/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "mock_io.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/ordatrix.h"

void setUp(void) {}

void tearDown(void) {}

static uint32_t g_now;

static int32_t g_dgram_rc;

static int32_t g_pipe_rc;

static uint32_t custom_tick(void *c) {
    (void)c;
    return g_now;
}

static int32_t custom_dgram(void *c, const uint8_t *f, uint16_t l) {
    (void)c;
    (void)f;
    return (g_dgram_rc < 0) ? g_dgram_rc : (int32_t)l;
}

static int32_t custom_pipe(void *c, const uint8_t *d, uint16_t l) {
    (void)c;
    (void)d;
    return (g_pipe_rc < 0) ? g_pipe_rc : (int32_t)l;
}

static odx_status_t ok_cmd(void *c, int64_t a) {
    (void)c;
    (void)a;
    return ODX_OK;
}

static void make_hdr(odx_hdr_t *h, uint8_t mt, uint32_t req, uint16_t sc, uint16_t len) {
    memset(h, 0, sizeof(*h));
    h->magic = ODX_FRAME_MAGIC;
    h->proto_ver = ODX_PROTO_VERSION;
    h->msg_type = mt;
    h->flags = (mt == ODX_MSG_TELEMETRY_BATCH) ? 0U : ODX_FLAG_IS_RESPONSE;
    h->node_id = 2U;
    h->boot_id = 0x10U;
    h->seq_or_req_id = req;
    h->schema_or_cmd = sc;
    h->payload_len = len;
}

static uint16_t wrap_browse(uint8_t *out, uint16_t cap, const uint8_t *item, size_t item_len) {
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, out, cap);
    (void)odx_cbor_enc_map(&enc, 3U);
    (void)odx_cbor_enc_cstr(&enc, "total");
    (void)odx_cbor_enc_uint(&enc, 1U);
    (void)odx_cbor_enc_cstr(&enc, "next");
    (void)odx_cbor_enc_uint(&enc, 1U);
    (void)odx_cbor_enc_cstr(&enc, "items");
    (void)odx_cbor_enc_array(&enc, 1U);
    size_t sz = odx_cbor_enc_size(&enc);
    if (sz + item_len <= cap) { memcpy(out + sz, item, item_len); }
    return (uint16_t)(sz + item_len);
}

static void dispatch_browse_item(odx_link_t *l, const uint8_t *item, size_t item_len) {
    uint8_t resp[160];
    uint16_t rlen = wrap_browse(resp, sizeof(resp), item, item_len);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(l, 0U, 100U, NULL, NULL, NULL));
    l->session.pending_req.active = false;
    odx_hdr_t h;
    make_hdr(&h, ODX_MSG_SCHEMA_RESP, l->pending_schema_req_id, ODX_LINK_SYS_BROWSE_MASK, rlen);
    l->pipe_cbs.on_schema_resp(l, &h, resp, rlen);
}

static void test_async_ops_cbor_callbacks_and_browse_failures(void) {
    static uint8_t urx_utx[ODX_DEFAULT_FRAME_SIZE];
    static uint8_t trx[4096], ttx[4096];
    static odx_link_entry_t ent[16];
    static odx_link_rx_sample_t rxc[4];
    g_now = 100U;
    g_dgram_rc = 0;
    g_pipe_rc = 0;
    odx_dgram_io_t uio = {custom_dgram, custom_tick, NULL};
    odx_pipe_io_t tio = {custom_pipe, custom_tick, NULL};
    odx_link_callbacks_t empty_cbs;
    memset(&empty_cbs, 0, sizeof(empty_cbs));
    odx_link_t l_null;
    odx_link_cfg_t c0 = {&uio, NULL,        &tio,  NULL,        urx_utx, sizeof(urx_utx),
                         trx,  sizeof(trx), ttx,   sizeof(ttx), ent,     16U,
                         rxc,  4U,          NULL,  NULL,        1U,      0x1111U,
                         2U,   0U,          0U,    0U,          500U,    0U,
                         0U,   200U,        500U,  0U,          0U,      NULL,
                         NULL, ODX_CRC32C,  false, 0U};
    int32_t p1 = 5;
    uint8_t cb[64];
    odx_cbor_enc_t enc;
    uint8_t lrec[5] = {0U, 2U, 'h', 'i', 0U};
    odx_hdr_t uh;
    make_hdr(&uh, ODX_MSG_TELEMETRY_BATCH, 1U, ODX_LINK_SCHEMA_LOG, 4U);
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "val");
    odx_cbor_enc_int(&enc, 77);
    uint16_t pw_len = (uint16_t)odx_cbor_enc_size(&enc);
    uint8_t hcb[20];
    odx_cbor_enc_init(&enc, hcb, sizeof(hcb));
    odx_cbor_enc_map(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "dgram_ep");
    odx_cbor_enc_uint(&enc, 5555U);
    uint16_t hw_len = (uint16_t)odx_cbor_enc_size(&enc);
    for (int m = 0; m < 2; ++m) {
        c0.callbacks = (m == 0) ? NULL : &empty_cbs;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&l_null, &c0));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_reg_i32(&l_null, 1U, "p1", &p1, ODX_ACCESS_RW));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&l_null, 20U, "c20", ok_cmd, NULL, 0U));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, l_null.pipe_cbs.on_cmd_exec(&l_null, ODX_LINK_SYS_HELLO, hcb, hw_len));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, l_null.pipe_cbs.on_cmd_exec(&l_null, ODX_LINK_SYS_PARAM_WRITE, cb, pw_len));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, l_null.pipe_cbs.on_cmd_prepare(&l_null, ODX_LINK_SYS_PARAM_WRITE, cb, pw_len));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, l_null.pipe_cbs.on_cmd_commit(&l_null, ODX_LINK_SYS_PARAM_WRITE));
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_SBO_NOT_ARMED,
                                l_null.pipe_cbs.on_cmd_commit(&l_null, ODX_LINK_SYS_PARAM_WRITE));
        l_null.pipe_cbs.on_peer_reboot(&l_null, 2U, 1U, 2U);
        l_null.pipe_cbs.on_comm_error(&l_null, ODX_ERR_IO, NULL);
        l_null.dgram_cbs.on_telemetry(&l_null, &uh, lrec, 4U);
    }
    /* Malformed CBOR in on_cmd_exec / on_cmd_prepare */
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_cstr(&enc, "x");
    odx_cbor_enc_cstr(&enc, "val");
    odx_cbor_enc_int(&enc, 1);
    TEST_ASSERT_NOT_EQUAL_INT32(
        ODX_OK, l_null.pipe_cbs.on_cmd_exec(&l_null, ODX_LINK_SYS_PARAM_WRITE, cb, (uint16_t)odx_cbor_enc_size(&enc)));
    cb[0] = 0xA2U; /* reconstruct valid PW + trailing byte */
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "val");
    odx_cbor_enc_int(&enc, 2);
    size_t s1 = odx_cbor_enc_size(&enc);
    cb[s1] = 0x00U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_SYNTAX,
                            l_null.pipe_cbs.on_cmd_exec(&l_null, ODX_LINK_SYS_PARAM_WRITE, cb, (uint16_t)(s1 + 1U)));
    /* cmd_arg malformed cases */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, l_null.pipe_cbs.on_cmd_exec(&l_null, 20U, NULL, 2U));
    uint8_t non_map[1] = {0x00U};
    TEST_ASSERT_NOT_EQUAL_INT32(ODX_OK, l_null.pipe_cbs.on_cmd_exec(&l_null, 20U, non_map, 1U));
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 1U);
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_uint(&enc, 2U);
    TEST_ASSERT_NOT_EQUAL_INT32(ODX_OK,
                                l_null.pipe_cbs.on_cmd_exec(&l_null, 20U, cb, (uint16_t)odx_cbor_enc_size(&enc)));
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "arg");
    odx_cbor_enc_cstr(&enc, "str");
    TEST_ASSERT_NOT_EQUAL_INT32(ODX_OK,
                                l_null.pipe_cbs.on_cmd_prepare(&l_null, 20U, cb, (uint16_t)odx_cbor_enc_size(&enc)));
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "arg");
    odx_cbor_enc_int(&enc, 9);
    s1 = odx_cbor_enc_size(&enc);
    cb[s1] = 0x00U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_SYNTAX, l_null.pipe_cbs.on_cmd_exec(&l_null, 20U, cb, (uint16_t)(s1 + 1U)));
    /* hello_cmd malformed */
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "dgram_ep");
    odx_cbor_enc_cstr(&enc, "x");
    TEST_ASSERT_NOT_EQUAL_INT32(
        ODX_OK, l_null.pipe_cbs.on_cmd_exec(&l_null, ODX_LINK_SYS_HELLO, cb, (uint16_t)odx_cbor_enc_size(&enc)));
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "dgram_ep");
    odx_cbor_enc_uint(&enc, 1234U);
    s1 = odx_cbor_enc_size(&enc);
    cb[s1] = 0x00U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_CBOR_SYNTAX,
                            l_null.pipe_cbs.on_cmd_exec(&l_null, ODX_LINK_SYS_HELLO, cb, (uint16_t)(s1 + 1U)));
    /* cmd_id range boundaries & commit error paths */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_SUPPORTED, l_null.pipe_cbs.on_cmd_exec(&l_null, 0U, NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_SUPPORTED, l_null.pipe_cbs.on_cmd_exec(&l_null, 0x9000U, NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_SUPPORTED, l_null.pipe_cbs.on_cmd_exec(&l_null, 99U, NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_SUPPORTED, l_null.pipe_cbs.on_cmd_prepare(&l_null, 0U, NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_SUPPORTED, l_null.pipe_cbs.on_cmd_prepare(&l_null, 0x9000U, NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_SUPPORTED, l_null.pipe_cbs.on_cmd_prepare(&l_null, 99U, NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SBO_NOT_ARMED, l_null.pipe_cbs.on_cmd_commit(&l_null, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SBO_NOT_ARMED, l_null.pipe_cbs.on_cmd_commit(&l_null, 0x9000U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SBO_NOT_ARMED, l_null.pipe_cbs.on_cmd_commit(&l_null, 20U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, l_null.pipe_cbs.on_cmd_prepare(&l_null, 20U, NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SBO_NOT_ARMED, l_null.pipe_cbs.on_cmd_commit(&l_null, 21U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, l_null.pipe_cbs.on_cmd_prepare(&l_null, 20U, NULL, 0U));
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "val");
    odx_cbor_enc_int(&enc, 88);
    pw_len = (uint16_t)odx_cbor_enc_size(&enc);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, l_null.pipe_cbs.on_cmd_prepare(&l_null, ODX_LINK_SYS_PARAM_WRITE, cb, pw_len));
    l_null.entry_count = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SCHEMA_UNKNOWN, l_null.pipe_cbs.on_cmd_commit(&l_null, ODX_LINK_SYS_PARAM_WRITE));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_SBO_NOT_ARMED, l_null.pipe_cbs.on_cmd_commit(&l_null, 20U));
    l_null.staged_cmd_valid = true;
    l_null.staged_cmd_id = 20U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_NOT_SUPPORTED, l_null.pipe_cbs.on_cmd_commit(&l_null, 20U));
    /* on_comm_error branch variants */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_hello_req_async(&l_null, 100U, NULL, NULL));
    l_null.pipe_cbs.on_comm_error(&l_null, ODX_ERR_TIMEOUT, &uh);
    l_null.pipe_cbs.on_comm_error(&l_null, ODX_ERR_TIMEOUT, NULL); /* pending_req.active == true */
    odx_link_cancel_pending_schema(&l_null, ODX_ERR_TIMEOUT);
    l_null.session.pending_req.active = false;
    /* Browse item failure variants */
    uint8_t bad_nonmap[1] = {0x00U};
    dispatch_browse_item(&l_null, bad_nonmap, 1U);
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 1U);
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_uint(&enc, 2U);
    dispatch_browse_item(&l_null, cb, odx_cbor_enc_size(&enc));
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "name");
    odx_cbor_enc_uint(&enc, 1U);
    dispatch_browse_item(&l_null, cb, odx_cbor_enc_size(&enc));
    uint8_t trunc_min[6] = {0xA1U, 0x63U, 'm', 'i', 'n', 0xFAU};
    dispatch_browse_item(&l_null, trunc_min, sizeof(trunc_min));
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 1U);
    dispatch_browse_item(&l_null, cb, odx_cbor_enc_size(&enc));
    /* Empty string "name" with valid item */
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 5U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "kind");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "type");
    odx_cbor_enc_uint(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "flags");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "name");
    odx_cbor_enc_cstr(&enc, "");
    dispatch_browse_item(&l_null, cb, odx_cbor_enc_size(&enc));
}

static void test_async_client_schema_resp_and_nack(void) {
    static uint8_t utx[ODX_DEFAULT_FRAME_SIZE], trx[4096], ttx[4096];
    static odx_link_entry_t ent[8];
    g_now = 10U;
    g_dgram_rc = 0;
    g_pipe_rc = 0;
    odx_dgram_io_t uio = {custom_dgram, NULL, NULL};
    odx_pipe_io_t tio = {custom_pipe, NULL, NULL};
    odx_link_t l;
    odx_link_cfg_t c = {&uio, NULL, &tio, NULL, utx, sizeof(utx), trx,  sizeof(trx), ttx,   sizeof(ttx), ent,  8U,
                        NULL, 0U,   NULL, NULL, 1U,  0x2222U,     2U,   0U,          0U,    0U,          500U, 0U,
                        0U,   200U, 500U, 0U,   0U,  NULL,        NULL, ODX_CRC32C,  false, 0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&l, &c));
    /* NULL args */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_get_async(NULL, 1U, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_hello_req_async(NULL, 0U, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_browse_async(NULL, 0U, 0U, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_cmd_send(NULL, 1U, 0, false, 0U, NULL, NULL));
    /* cmd_send arg == 0 with use_sbo false & true, plus cancel with NULL cbs */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_send(&l, 20U, 0, false, 100U, NULL, NULL));
    odx_session_cancel_txn(&l.session);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_send(&l, 20U, 0, true, 100U, NULL, NULL));
    odx_session_cancel_txn(&l.session);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&l, 1U, 0U, NULL, NULL));
    odx_link_cancel_pending_schema(&l, ODX_ERR_TIMEOUT);
    l.session.pending_req.active = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_hello_req_async(&l, 0U, NULL, NULL));
    odx_link_cancel_pending_schema(&l, ODX_ERR_TIMEOUT);
    l.session.pending_req.active = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&l, 0U, 0U, NULL, NULL, NULL));
    odx_link_cancel_pending_schema(&l, ODX_ERR_TIMEOUT);
    l.session.pending_req.active = false;
    /* pipe.pending_req already active with ODX_MSG_SCHEMA_REQ -> ODX_ERR_TX_BUSY */
    l.session.pending_req.active = false;
    uint32_t rq = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_session_send_schema_req(&l.session, 1U, &rq));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TX_BUSY, odx_link_param_get_async(&l, 1U, 50U, NULL, NULL));
    l.session.pending_req.active = false;
    /* Direct schema_resp with NULL cbs & malformed CBOR */
    uint8_t cb[96];
    odx_cbor_enc_t enc;
    odx_hdr_t h;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&l, 1U, 50U, NULL, NULL));
    l.session.pending_req.active = false;
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 1U);
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_uint(&enc, 2U);
    make_hdr(&h, ODX_MSG_SCHEMA_RESP, l.pending_schema_req_id, 1U, (uint16_t)odx_cbor_enc_size(&enc));
    l.pipe_cbs.on_schema_resp(&l, &h, cb, h.payload_len);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&l, 1U, 50U, NULL, NULL));
    l.session.pending_req.active = false;
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "val");
    odx_cbor_enc_cstr(&enc, "bad");
    make_hdr(&h, ODX_MSG_SCHEMA_RESP, l.pending_schema_req_id, 1U, (uint16_t)odx_cbor_enc_size(&enc));
    l.pipe_cbs.on_schema_resp(&l, &h, cb, h.payload_len);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&l, 1U, 50U, NULL, NULL));
    l.session.pending_req.active = false;
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "val");
    odx_cbor_enc_uint(&enc, 5U);
    size_t s = odx_cbor_enc_size(&enc);
    cb[s] = 0x00U;
    make_hdr(&h, ODX_MSG_SCHEMA_RESP, l.pending_schema_req_id, 1U, (uint16_t)(s + 1U));
    l.pipe_cbs.on_schema_resp(&l, &h, cb, h.payload_len);
    /* HELLO non-text & bad value */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_hello_req_async(&l, 50U, NULL, NULL));
    l.session.pending_req.active = false;
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 1U);
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_uint(&enc, 2U);
    make_hdr(&h, ODX_MSG_SCHEMA_RESP, l.pending_schema_req_id, ODX_LINK_SYS_HELLO, (uint16_t)odx_cbor_enc_size(&enc));
    l.pipe_cbs.on_schema_resp(&l, &h, cb, h.payload_len);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_hello_req_async(&l, 50U, NULL, NULL));
    l.session.pending_req.active = false;
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "node_id");
    odx_cbor_enc_cstr(&enc, "bad");
    make_hdr(&h, ODX_MSG_SCHEMA_RESP, l.pending_schema_req_id, ODX_LINK_SYS_HELLO, (uint16_t)odx_cbor_enc_size(&enc));
    l.pipe_cbs.on_schema_resp(&l, &h, cb, h.payload_len);
    /* BROWSE variants: non-text key, extra skip + empty items, bad value, missing key, mismatched
     * cmd */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&l, 0U, 50U, NULL, NULL, NULL));
    l.session.pending_req.active = false;
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 1U);
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_uint(&enc, 2U);
    make_hdr(&h, ODX_MSG_SCHEMA_RESP, l.pending_schema_req_id, ODX_LINK_SYS_BROWSE_MASK,
             (uint16_t)odx_cbor_enc_size(&enc));
    l.pipe_cbs.on_schema_resp(&l, &h, cb, h.payload_len);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&l, 0U, 50U, NULL, NULL, NULL));
    l.session.pending_req.active = false;
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 4U);
    odx_cbor_enc_cstr(&enc, "extra");
    odx_cbor_enc_uint(&enc, 9U);
    odx_cbor_enc_cstr(&enc, "total");
    odx_cbor_enc_uint(&enc, 0U);
    odx_cbor_enc_cstr(&enc, "next");
    odx_cbor_enc_uint(&enc, 0U);
    odx_cbor_enc_cstr(&enc, "items");
    odx_cbor_enc_array(&enc, 0U);
    make_hdr(&h, ODX_MSG_SCHEMA_RESP, l.pending_schema_req_id, ODX_LINK_SYS_BROWSE_MASK,
             (uint16_t)odx_cbor_enc_size(&enc));
    l.pipe_cbs.on_schema_resp(&l, &h, cb, h.payload_len);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&l, 0U, 50U, NULL, NULL, NULL));
    l.session.pending_req.active = false;
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "total");
    odx_cbor_enc_cstr(&enc, "x");
    make_hdr(&h, ODX_MSG_SCHEMA_RESP, l.pending_schema_req_id, ODX_LINK_SYS_BROWSE_MASK,
             (uint16_t)odx_cbor_enc_size(&enc));
    l.pipe_cbs.on_schema_resp(&l, &h, cb, h.payload_len);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&l, 0U, 50U, NULL, NULL, NULL));
    l.session.pending_req.active = false;
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "total");
    odx_cbor_enc_uint(&enc, 0U);
    make_hdr(&h, ODX_MSG_SCHEMA_RESP, l.pending_schema_req_id, ODX_LINK_SYS_BROWSE_MASK,
             (uint16_t)odx_cbor_enc_size(&enc));
    l.pipe_cbs.on_schema_resp(&l, &h, cb, h.payload_len);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&l, 0U, 50U, NULL, NULL, NULL));
    l.session.pending_req.active = false;
    make_hdr(&h, ODX_MSG_SCHEMA_RESP, l.pending_schema_req_id, 0x1234U, 0U);
    l.pipe_cbs.on_schema_resp(&l, &h, cb, 0U);
    /* Empty CBOR value [] for PARAM_GET (ODX_VAL_NONE -> default ODX_ERR_CBOR_TYPE) */
    uint8_t empty_arr[1] = {0x80U};
    odx_cbor_enc_init(&enc, cb, sizeof(cb));
    odx_cbor_enc_map(&enc, 2U);
    odx_cbor_enc_cstr(&enc, "id");
    odx_cbor_enc_uint(&enc, 1U);
    odx_cbor_enc_cstr(&enc, "val");
    {
        size_t p = odx_cbor_enc_size(&enc);
        cb[p] = empty_arr[0];
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&l, 1U, 50U, NULL, NULL));
        l.session.pending_req.active = false;
        make_hdr(&h, ODX_MSG_SCHEMA_RESP, l.pending_schema_req_id, 1U, (uint16_t)(p + 1U));
        l.pipe_cbs.on_schema_resp(&l, &h, cb, h.payload_len);
    }
    /* NACK len != 8 and raw_st == 0 */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&l, 1U, 50U, NULL, NULL));
    l.session.pending_req.active = false;
    make_hdr(&h, ODX_MSG_NACK, l.pending_schema_req_id, 1U, 2U);
    l.pipe_cbs.on_response(&l, &h, cb, 2U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&l, 1U, 50U, NULL, NULL));
    l.session.pending_req.active = false;
    uint8_t nack8[8];
    memset(nack8, 0, sizeof(nack8));
    make_hdr(&h, ODX_MSG_NACK, l.pending_schema_req_id, 1U, 8U);
    l.pipe_cbs.on_response(&l, &h, nack8, 8U);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_async_ops_cbor_callbacks_and_browse_failures);
    RUN_TEST(test_async_client_schema_resp_and_nack);
    return UNITY_END();
}
