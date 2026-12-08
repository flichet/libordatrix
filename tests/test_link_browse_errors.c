/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"
#include <stdint.h>
#include <string.h>
#include "mock_io.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/ordatrix.h"

typedef struct {
    bool done;
    odx_status_t st;
    odx_link_val_t val;
} c2_pg_t;

typedef struct {
    bool done;
    odx_status_t st;
} c2_hl_t;

typedef struct {
    bool done;
    odx_status_t st;
    uint32_t items;
} c2_br_t;

static odx_mock_bus_t g_bus;

static odx_link_t g_node;

static odx_link_t g_host;

static uint8_t g_n_utx[ODX_DEFAULT_FRAME_SIZE];

static uint8_t g_n_trx[4096], g_n_ttx[4096];

static odx_link_entry_t g_n_ent[32];

static odx_link_rx_sample_t g_n_rx[16];

static uint8_t g_h_utx[ODX_DEFAULT_FRAME_SIZE];

static uint8_t g_h_trx[4096], g_h_ttx[4096];

static odx_link_entry_t g_h_ent[16];

static odx_link_rx_sample_t g_h_rx[16];

static void on_log2(void *c, odx_log_level_t l, uint32_t t, const char *s) {
    (void)c;
    (void)l;
    (void)t;
    (void)s;
}

static void on_pg(void *c, odx_status_t s, uint16_t id, const odx_link_val_t *v) {
    (void)id;
    ((c2_pg_t *)c)->done = true;
    ((c2_pg_t *)c)->st = s;
    if (v != NULL) { ((c2_pg_t *)c)->val = *v; }
}

static void on_hl(void *c, odx_status_t s, const odx_link_hello_info_t *i) {
    (void)i;
    ((c2_hl_t *)c)->done = true;
    ((c2_hl_t *)c)->st = s;
}

static void on_bi(void *c, const odx_link_remote_item_t *i) {
    (void)i;
    ((c2_br_t *)c)->items++;
}

static void on_bd(void *c, odx_status_t s, uint16_t t, uint16_t n) {
    (void)t;
    (void)n;
    ((c2_br_t *)c)->done = true;
    ((c2_br_t *)c)->st = s;
}

static void feed_host_resp(uint8_t msg, uint32_t rid, uint16_t sc, const uint8_t *pl, uint16_t len) {
    uint8_t f[ODX_DEFAULT_FRAME_SIZE];
    uint16_t fl = 0U;
    odx_hdr_t h = {ODX_FRAME_MAGIC, ODX_PROTO_VERSION, msg, 1U, ODX_FLAG_IS_RESPONSE, 0x11110001U, rid, 10U, sc, len};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &h, pl, f, sizeof(f), &fl, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_host, f, fl));
}

static const odx_link_callbacks_t k_cbs = {NULL, NULL, NULL, on_log2, NULL, NULL, NULL};

void setUp(void) {
    odx_mock_bus_init(&g_bus, false);
    odx_link_cfg_t nc = {&g_bus.dgram_io_a,
                         &g_bus.ctx_a,
                         &g_bus.pipe_io_a,
                         &g_bus.ctx_a,
                         g_n_utx,
                         sizeof(g_n_utx),
                         g_n_trx,
                         sizeof(g_n_trx),
                         g_n_ttx,
                         sizeof(g_n_ttx),
                         g_n_ent,
                         32U,
                         g_n_rx,
                         16U,
                         &k_cbs,
                         NULL,
                         1U,
                         0x11110001U,
                         2U,
                         51001U,
                         0U,
                         0U,
                         500U,
                         0U,
                         0U,
                         200U,
                         500U,
                         0U,
                         0U,
                         NULL,
                         NULL,
                         ODX_CRC32C,
                         false,
                         0U};
    odx_link_cfg_t hc = {&g_bus.dgram_io_b,
                         &g_bus.ctx_b,
                         &g_bus.pipe_io_b,
                         &g_bus.ctx_b,
                         g_h_utx,
                         sizeof(g_h_utx),
                         g_h_trx,
                         sizeof(g_h_trx),
                         g_h_ttx,
                         sizeof(g_h_ttx),
                         g_h_ent,
                         16U,
                         g_h_rx,
                         16U,
                         &k_cbs,
                         NULL,
                         2U,
                         0x22220002U,
                         1U,
                         52002U,
                         0U,
                         0U,
                         500U,
                         0U,
                         0U,
                         200U,
                         500U,
                         0U,
                         0U,
                         NULL,
                         NULL,
                         ODX_CRC32C,
                         false,
                         0U};
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_node, &nc));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_host, &hc));
}

void tearDown(void) {}

void test_browse_schema_resp_malformed_and_item_errors(void) {
    uint8_t cbuf[256];
    odx_cbor_enc_t enc;
    c2_pg_t pg;
    c2_hl_t hl;
    c2_br_t br;

    /* param_get resp malformed cases */
    for (int tc = 0; tc < 7; ++tc) {
        memset(&pg, 0, sizeof(pg));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_async(&g_host, 1U, 500U, on_pg, &pg));
        uint16_t sc = (tc == 6) ? 99U : 1U;
        if (tc == 0) {
            odx_hdr_t fh = {ODX_FRAME_MAGIC,
                            ODX_PROTO_VERSION,
                            ODX_MSG_SCHEMA_RESP,
                            1U,
                            ODX_FLAG_IS_RESPONSE,
                            0x11110001U,
                            g_host.pending_schema_req_id,
                            0U,
                            sc,
                            0U};
            g_host.pipe_cbs.on_schema_resp(&g_host, &fh, NULL, 0U);
            g_host.session.pending_req.active = false;
            TEST_ASSERT_TRUE(pg.done);
            TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, pg.st);
            continue;
        }
        uint16_t len = 0U;
        if (tc == 1) {
            odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
            odx_cbor_enc_uint(&enc, 1U);
            len = (uint16_t)odx_cbor_enc_size(&enc);
        } else if (tc == 2) {
            odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
            odx_cbor_enc_map(&enc, 2U);
            odx_cbor_enc_cstr(&enc, "id");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "id");
            odx_cbor_enc_uint(&enc, 1U);
            len = (uint16_t)odx_cbor_enc_size(&enc);
        } else if (tc == 3) {
            odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
            odx_cbor_enc_map(&enc, 2U);
            odx_cbor_enc_cstr(&enc, "val");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "val");
            odx_cbor_enc_uint(&enc, 2U);
            len = (uint16_t)odx_cbor_enc_size(&enc);
        } else if (tc == 4) {
            odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
            odx_cbor_enc_map(&enc, 2U);
            odx_cbor_enc_cstr(&enc, "x");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "y");
            odx_cbor_enc_uint(&enc, 2U);
            len = (uint16_t)odx_cbor_enc_size(&enc);
        } else if (tc == 5) {
            odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
            odx_cbor_enc_map(&enc, 2U);
            odx_cbor_enc_cstr(&enc, "id");
            odx_cbor_enc_uint(&enc, 2U);
            odx_cbor_enc_cstr(&enc, "val");
            odx_cbor_enc_uint(&enc, 1U);
            len = (uint16_t)odx_cbor_enc_size(&enc);
        } else if (tc == 6) {
            odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
            odx_cbor_enc_map(&enc, 2U);
            odx_cbor_enc_cstr(&enc, "id");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "val");
            odx_cbor_enc_uint(&enc, 1U);
            len = (uint16_t)odx_cbor_enc_size(&enc);
        }
        feed_host_resp(ODX_MSG_SCHEMA_RESP, g_host.pending_schema_req_id + 1U, sc, cbuf, len);
        if ((tc == 4) || (tc == 6)) {
            odx_hdr_t fh = {ODX_FRAME_MAGIC,
                            ODX_PROTO_VERSION,
                            ODX_MSG_SCHEMA_RESP,
                            1U,
                            ODX_FLAG_IS_RESPONSE,
                            0x11110001U,
                            g_host.pending_schema_req_id,
                            0U,
                            sc,
                            len};
            g_host.pipe_cbs.on_schema_resp(&g_host, &fh, cbuf, len);
            g_host.session.pending_req.active = false;
        } else {
            feed_host_resp(ODX_MSG_SCHEMA_RESP, g_host.pending_schema_req_id, sc, cbuf, len);
        }
        TEST_ASSERT_TRUE(pg.done);
        TEST_ASSERT_NOT_EQUAL_INT32(ODX_OK, pg.st);
    }

    /* hello resp malformed cases + NACK without 8B */
    for (int tc = 0; tc < 7; ++tc) {
        memset(&hl, 0, sizeof(hl));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_hello_req_async(&g_host, 500U, on_hl, &hl));
        uint16_t sc = (tc == 6) ? 1U : ODX_LINK_SYS_HELLO;
        if (tc == 0) {
            odx_hdr_t fh = {ODX_FRAME_MAGIC,
                            ODX_PROTO_VERSION,
                            ODX_MSG_SCHEMA_RESP,
                            1U,
                            ODX_FLAG_IS_RESPONSE,
                            0x11110001U,
                            g_host.pending_schema_req_id,
                            0U,
                            sc,
                            0U};
            g_host.pipe_cbs.on_schema_resp(&g_host, &fh, NULL, 0U);
            g_host.session.pending_req.active = false;
            TEST_ASSERT_TRUE(hl.done);
            continue;
        }
        uint16_t len = 0U;
        odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
        if (tc == 1) {
            odx_cbor_enc_map(&enc, 2U);
            odx_cbor_enc_cstr(&enc, "node_id");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "node_id");
            odx_cbor_enc_uint(&enc, 1U);
            len = (uint16_t)odx_cbor_enc_size(&enc);
        } else if (tc == 2) {
            odx_cbor_enc_map(&enc, 2U);
            odx_cbor_enc_cstr(&enc, "dgram_ep");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "dgram_ep");
            odx_cbor_enc_uint(&enc, 1U);
            len = (uint16_t)odx_cbor_enc_size(&enc);
        } else if (tc == 3) {
            odx_cbor_enc_map(&enc, 2U);
            odx_cbor_enc_cstr(&enc, "count");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "count");
            odx_cbor_enc_uint(&enc, 1U);
            len = (uint16_t)odx_cbor_enc_size(&enc);
        } else if (tc == 4) {
            odx_cbor_enc_map(&enc, 4U);
            odx_cbor_enc_cstr(&enc, "extra");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "node_id");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "dgram_ep");
            odx_cbor_enc_uint(&enc, 2U);
            odx_cbor_enc_cstr(&enc, "count");
            odx_cbor_enc_uint(&enc, 3U);
            len = (uint16_t)odx_cbor_enc_size(&enc);
            cbuf[len++] = 0x00U;
        } else if (tc == 5) {
            odx_cbor_enc_map(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "node_id");
            odx_cbor_enc_uint(&enc, 1U);
            len = (uint16_t)odx_cbor_enc_size(&enc);
        } else if (tc == 6) {
            odx_cbor_enc_uint(&enc, 1U);
            len = (uint16_t)odx_cbor_enc_size(&enc);
        }
        if ((tc == 4) || (tc == 6)) {
            odx_hdr_t fh = {ODX_FRAME_MAGIC,
                            ODX_PROTO_VERSION,
                            ODX_MSG_SCHEMA_RESP,
                            1U,
                            ODX_FLAG_IS_RESPONSE,
                            0x11110001U,
                            g_host.pending_schema_req_id,
                            0U,
                            sc,
                            len};
            g_host.pipe_cbs.on_schema_resp(&g_host, &fh, cbuf, len);
            g_host.session.pending_req.active = false;
        } else {
            feed_host_resp(ODX_MSG_SCHEMA_RESP, g_host.pending_schema_req_id, sc, cbuf, len);
        }
        TEST_ASSERT_TRUE(hl.done);
        TEST_ASSERT_NOT_EQUAL_INT32(ODX_OK, hl.st);
    }

    /* browse resp malformed header, items array, negint min/max, long/NUL name */
    for (int tc = 0; tc < 9; ++tc) {
        memset(&br, 0, sizeof(br));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&g_host, 0U, 500U, on_bi, on_bd, &br));
        if (tc == 0) {
            odx_hdr_t fh = {ODX_FRAME_MAGIC,
                            ODX_PROTO_VERSION,
                            ODX_MSG_SCHEMA_RESP,
                            1U,
                            ODX_FLAG_IS_RESPONSE,
                            0x11110001U,
                            g_host.pending_schema_req_id,
                            0U,
                            ODX_LINK_SYS_BROWSE_MASK,
                            0U};
            g_host.pipe_cbs.on_schema_resp(&g_host, &fh, NULL, 0U);
            g_host.session.pending_req.active = false;
            TEST_ASSERT_TRUE(br.done);
            continue;
        }
        uint16_t len = 0U;
        odx_cbor_enc_init(&enc, cbuf, sizeof(cbuf));
        if (tc == 1) {
            odx_cbor_enc_uint(&enc, 1U);
            len = (uint16_t)odx_cbor_enc_size(&enc);
        } else if (tc == 2) {
            odx_cbor_enc_map(&enc, 2U);
            odx_cbor_enc_cstr(&enc, "total");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "total");
            odx_cbor_enc_uint(&enc, 1U);
            len = (uint16_t)odx_cbor_enc_size(&enc);
        } else if (tc == 3) {
            odx_cbor_enc_map(&enc, 2U);
            odx_cbor_enc_cstr(&enc, "next");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "next");
            odx_cbor_enc_uint(&enc, 1U);
            len = (uint16_t)odx_cbor_enc_size(&enc);
        } else if (tc == 4) {
            odx_cbor_enc_map(&enc, 2U);
            odx_cbor_enc_cstr(&enc, "items");
            odx_cbor_enc_array(&enc, 0U);
            odx_cbor_enc_cstr(&enc, "items");
            odx_cbor_enc_array(&enc, 0U);
            len = (uint16_t)odx_cbor_enc_size(&enc);
        } else if (tc == 5) {
            odx_cbor_enc_map(&enc, 3U);
            odx_cbor_enc_cstr(&enc, "total");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "next");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "items");
            odx_cbor_enc_uint(&enc, 9U);
            len = (uint16_t)odx_cbor_enc_size(&enc);
        } else if (tc == 6) {
            odx_cbor_enc_map(&enc, 3U);
            odx_cbor_enc_cstr(&enc, "total");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "next");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "items");
            odx_cbor_enc_array(&enc, 1U);
            odx_cbor_enc_map(&enc, 2U);
            odx_cbor_enc_cstr(&enc, "name");
            odx_cbor_enc_cstr(&enc, "this_item_name_exceeds_31_bytes_now");
            odx_cbor_enc_cstr(&enc, "id");
            odx_cbor_enc_uint(&enc, 1U);
            len = (uint16_t)odx_cbor_enc_size(&enc);
        } else if (tc == 7) {
            odx_cbor_enc_map(&enc, 3U);
            odx_cbor_enc_cstr(&enc, "total");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "next");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "items");
            odx_cbor_enc_array(&enc, 1U);
            odx_cbor_enc_map(&enc, 6U);
            odx_cbor_enc_cstr(&enc, "id");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "kind");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "type");
            odx_cbor_enc_uint(&enc, 2U);
            odx_cbor_enc_cstr(&enc, "flags");
            odx_cbor_enc_uint(&enc, 3U);
            odx_cbor_enc_cstr(&enc, "min");
            odx_cbor_enc_int(&enc, -5);
            odx_cbor_enc_cstr(&enc, "extra");
            odx_cbor_enc_uint(&enc, 1U);
            len = (uint16_t)odx_cbor_enc_size(&enc);
            cbuf[len++] = 0x00U;
        } else if (tc == 8) {
            const char nul_nm[4] = {'a', '\0', 'b', 'c'};
            odx_cbor_enc_map(&enc, 3U);
            odx_cbor_enc_cstr(&enc, "total");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "next");
            odx_cbor_enc_uint(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "items");
            odx_cbor_enc_array(&enc, 1U);
            odx_cbor_enc_map(&enc, 1U);
            odx_cbor_enc_cstr(&enc, "name");
            odx_cbor_enc_text(&enc, nul_nm, 4U);
            len = (uint16_t)odx_cbor_enc_size(&enc);
        }
        if (tc == 7) {
            odx_hdr_t fh = {ODX_FRAME_MAGIC,
                            ODX_PROTO_VERSION,
                            ODX_MSG_SCHEMA_RESP,
                            1U,
                            ODX_FLAG_IS_RESPONSE,
                            0x11110001U,
                            g_host.pending_schema_req_id,
                            0U,
                            ODX_LINK_SYS_BROWSE_MASK,
                            len};
            g_host.pipe_cbs.on_schema_resp(&g_host, &fh, cbuf, len);
            g_host.session.pending_req.active = false;
        } else {
            feed_host_resp(ODX_MSG_SCHEMA_RESP, g_host.pending_schema_req_id, ODX_LINK_SYS_BROWSE_MASK, cbuf, len);
        }
        TEST_ASSERT_TRUE(br.done);
        TEST_ASSERT_NOT_EQUAL_INT32(ODX_OK, br.st);
    }

    /* Missing fields in browse item & valid negint min + bad NACK without 8B */
    memset(&br, 0, sizeof(br));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_browse_async(&g_host, 0U, 500U, on_bi, on_bd, &br));
    feed_host_resp(ODX_MSG_NACK, g_host.pending_schema_req_id, ODX_LINK_SYS_BROWSE_MASK, NULL, 0U);
    TEST_ASSERT_TRUE(br.done);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_REJECTED, br.st);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_browse_schema_resp_malformed_and_item_errors);
    return UNITY_END();
}
