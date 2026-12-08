/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"

#include <string.h>

#include "mock_io.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/ordatrix.h"
#include "test_custom_node_api.h"

ODX_STATIC_ASSERT(ODX_DEFAULT_FRAME_SIZE == 512U, "default host build must keep ODX_DEFAULT_FRAME_SIZE 512");
ODX_STATIC_ASSERT(ODX_LINK_NAME_MAX == 32U, "default host build must keep ODX_LINK_NAME_MAX 32");
ODX_STATIC_ASSERT(ODX_LINK_REMOTE_NAME_MAX == 128U, "default host build must provide ODX_LINK_REMOTE_NAME_MAX 128");
ODX_STATIC_ASSERT(ODX_DEFAULT_DGRAM_TTL_MS == 500U, "default host build must keep ODX_DEFAULT_DGRAM_TTL_MS 500");
ODX_STATIC_ASSERT(ODX_DEFAULT_REQ_TIMEOUT_MS == 1000U, "default host build must keep ODX_DEFAULT_REQ_TIMEOUT_MS 1000");

/* 62-byte UTF-8 Cyrillic parameter name (exceeds default ODX_LINK_NAME_MAX 32, fits node 64). */
static const char kUtf8ParamName[] =
    "\xD0\xB4\xD0\xB0\xD0\xB2\xD0\xBB_\xD0\xBC\xD0\xB0\xD0\xB3\xD0\xB8\xD1\x81\xD1\x82\xD1\x80\xD0\xB0\xD0\xBB\xD1"
    "\x8C_\xD0\xB3\xD0\xBB\xD0\xB0\xD0\xB2\xD0\xBD\xD0\xBE\xD0\xB3\xD0\xBE_\xD0\xBA\xD0\xBE\xD0\xBD\xD1\x82\xD1\x83"
    "\xD1\x80_01";

/* 62-byte UTF-8 Cyrillic command name (exceeds default ODX_LINK_NAME_MAX 32, fits node 64). */
static const char kUtf8CmdName[] =
    "\xD1\x81\xD0\xB1\xD1\x80\xD0\xBE\xD1\x81_\xD0\xBE\xD1\x88\xD0\xB8\xD0\xB1\xD0\xBE\xD0\xBA_\xD0\xB3\xD0\xBB\xD0"
    "\xB0\xD0\xB2\xD0\xBD\xD0\xBE\xD0\xB3\xD0\xBE_\xD0\xBF\xD1\x80\xD0\xB8\xD0\xB2\xD0\xBE\xD0\xB4\xD0\xB0_cmd001";

/* 62-byte UTF-8 Cyrillic stream name (exceeds default ODX_LINK_NAME_MAX 32, fits node 64). */
static const char kUtf8StreamName[] =
    "\xD1\x82\xD0\xBE\xD0\xBA_\xD1\x84\xD0\xB0\xD0\xB7\xD1\x8B_\xD0\xBC\xD0\xBE\xD1\x82\xD0\xBE\xD1\x80_\xD0\xB3\xD0"
    "\xBB\xD0\xB0\xD0\xB2\xD0\xBD\xD0\xBE\xD0\xB9_\xD1\x86\xD0\xB5\xD0\xBF\xD0\xB8_\xD0\xBA\xD0\xB0\xD0\xBD\xD0\xB0"
    "\xD0\xBB"
    "0";

typedef struct {
    bool done;
    odx_status_t st;
    uint16_t id;
    odx_link_val_t val;
} utf8_pget_wait_t;

typedef struct {
    bool done;
    odx_status_t st;
    odx_link_hello_info_t info;
} utf8_hello_wait_t;

typedef struct {
    bool done;
    odx_status_t st;
    uint16_t total;
    uint16_t next;
    odx_link_remote_item_t items[8];
    uint16_t count;
} utf8_browse_wait_t;

typedef struct {
    bool done;
    odx_cmd_result_t res;
} utf8_cmd_wait_t;

static odx_mock_bus_t g_bus;
static odx_link_t g_host;
static uint8_t g_host_rx[4096];
static uint8_t g_host_tx[4096];
static odx_link_entry_t g_host_entries[8];
static odx_link_rx_sample_t g_host_rxc[8];

static size_t custom_node_tx_to_host(void *ctx, const uint8_t *data, size_t len) {
    odx_mock_bus_t *bus = (odx_mock_bus_t *)ctx;
    return odx_mock_pipe_push_raw(&bus->pipe_b_to_a, data, len);
}

static void pump_host_and_custom(odx_test_custom_node_t *node) {
    uint8_t buf[4096];
    for (int step = 0; step < 32; ++step) {
        odx_test_custom_node_poll(node, g_bus.now_ms);
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_poll(&g_host, g_bus.now_ms));

        bool moved = false;
        size_t a2b = odx_mock_pipe_pop(&g_bus.pipe_a_to_b, buf, sizeof(buf));
        if (a2b > 0U) {
            odx_test_custom_node_feed_pipe(node, buf, a2b);
            moved = true;
        }
        size_t b2a = odx_mock_pipe_pop(&g_bus.pipe_b_to_a, buf, sizeof(buf));
        if (b2a > 0U) {
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&g_host, buf, b2a));
            moved = true;
        }
        if (!moved) { break; }
    }
}

static void on_hello_done(void *ctx, odx_status_t st, const odx_link_hello_info_t *info) {
    utf8_hello_wait_t *w = (utf8_hello_wait_t *)ctx;
    w->done = true;
    w->st = st;
    if (info != NULL) { w->info = *info; }
}

static void on_browse_item(void *ctx, const odx_link_remote_item_t *item) {
    utf8_browse_wait_t *w = (utf8_browse_wait_t *)ctx;
    if (w->count < 8U) { w->items[w->count++] = *item; }
}

static void on_browse_done(void *ctx, odx_status_t st, uint16_t total, uint16_t next) {
    utf8_browse_wait_t *w = (utf8_browse_wait_t *)ctx;
    w->done = true;
    w->st = st;
    w->total = total;
    w->next = next;
}

static void on_cmd_done(void *ctx, const odx_cmd_result_t *res) {
    utf8_cmd_wait_t *w = (utf8_cmd_wait_t *)ctx;
    w->done = true;
    w->res = *res;
}

static void on_param_get_done(void *ctx, odx_status_t st, uint16_t pid, const odx_link_val_t *val) {
    utf8_pget_wait_t *w = (utf8_pget_wait_t *)ctx;
    w->done = true;
    w->st = st;
    w->id = pid;
    if (val != NULL) { w->val = *val; }
}

void setUp(void) {
    odx_mock_bus_init(&g_bus, false);
    memset(&g_host, 0, sizeof(g_host));
}

void tearDown(void) {}

void test_default_and_custom_user_cfg_macros_isolated(void) {
    TEST_ASSERT_EQUAL_UINT32(62U, (uint32_t)strlen(kUtf8ParamName));
    TEST_ASSERT_EQUAL_UINT32(62U, (uint32_t)strlen(kUtf8CmdName));
    TEST_ASSERT_EQUAL_UINT32(62U, (uint32_t)strlen(kUtf8StreamName));

    TEST_ASSERT_EQUAL_UINT32(256U, odx_test_custom_node_frame_size());
    TEST_ASSERT_EQUAL_UINT32(64U, odx_test_custom_node_name_max());
    TEST_ASSERT_EQUAL_UINT32(250U, odx_test_custom_node_default_dgram_ttl_ms());
    TEST_ASSERT_EQUAL_UINT32(750U, odx_test_custom_node_default_req_timeout_ms());

    uint8_t sample[192];
    for (size_t i = 0U; i < sizeof(sample); ++i) {
        sample[i] = (uint8_t)(i * 37U + 11U);
    }
    TEST_ASSERT_EQUAL_HEX32(odx_crc_compute(ODX_CRC32C, sample, 0U), odx_test_custom_node_crc_val(sample, 0U));
    TEST_ASSERT_EQUAL_HEX32(odx_crc_compute(ODX_CRC32C, sample, 1U), odx_test_custom_node_crc_val(sample, 1U));
    TEST_ASSERT_EQUAL_HEX32(odx_crc_compute(ODX_CRC32C, sample, 7U), odx_test_custom_node_crc_val(sample, 7U));
    TEST_ASSERT_EQUAL_HEX32(odx_crc_compute(ODX_CRC32C, sample, 64U), odx_test_custom_node_crc_val(sample, 64U));
    TEST_ASSERT_EQUAL_HEX32(odx_crc_compute(ODX_CRC32C, sample, sizeof(sample)),
                            odx_test_custom_node_crc_val(sample, sizeof(sample)));
}

void test_default_host_browses_and_addresses_custom_62b_utf8_names(void) {
    odx_link_cfg_t hcfg;
    odx_link_cfg_init(&hcfg, 1U, 0x11110001U);
    TEST_ASSERT_EQUAL_UINT16(ODX_DEFAULT_DGRAM_TTL_MS, hcfg.dgram_ttl_ms);
    TEST_ASSERT_EQUAL_UINT32(ODX_DEFAULT_REQ_TIMEOUT_MS, hcfg.pipe_req_timeout_ms);

    hcfg.pipe_io = &g_bus.pipe_io_a;
    hcfg.pipe_io_ctx = &g_bus.ctx_a;
    hcfg.pipe_rx_buf = g_host_rx;
    hcfg.pipe_rx_buf_cap = sizeof(g_host_rx);
    hcfg.pipe_tx_buf = g_host_tx;
    hcfg.pipe_tx_buf_cap = sizeof(g_host_tx);
    hcfg.entries = g_host_entries;
    hcfg.entries_cap = 8U;
    hcfg.rx_cache = g_host_rxc;
    hcfg.rx_cache_cap = 8U;
    hcfg.expected_node_id = 2U;
    hcfg.pipe_max_frame = ODX_DEFAULT_FRAME_SIZE;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_host, &hcfg));

    /* Local host build keeps ODX_LINK_NAME_MAX == 32U and must still reject 62-byte local bind names. */
    uint32_t dummy = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_link_param_bind_u32(&g_host, 1U, kUtf8ParamName, &dummy, 0U, 10U,
                                                                         (uint8_t)ODX_LINK_READ));

    /* Remote lookup ID helper accepts up to ODX_LINK_REMOTE_NAME_MAX - 1 (127 bytes). */
    uint16_t expected_pid = odx_link_name_id(kUtf8ParamName);
    uint16_t expected_cid = odx_link_name_id(kUtf8CmdName);
    uint16_t expected_sid = odx_link_name_id(kUtf8StreamName);
    TEST_ASSERT_NOT_EQUAL(0U, expected_pid);
    TEST_ASSERT_NOT_EQUAL(0U, expected_cid);
    TEST_ASSERT_NOT_EQUAL(0U, expected_sid);

    uint32_t rx_stream_val = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_rx_add(&g_host, kUtf8StreamName, ODX_VAL_U32, &rx_stream_val, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG,
                            odx_link_stream_rx_add(&g_host, kUtf8StreamName, ODX_VAL_U32, &rx_stream_val, 0U));

    odx_test_custom_node_t *node =
        odx_test_custom_node_create(custom_node_tx_to_host, &g_bus, kUtf8ParamName, 42U, kUtf8CmdName, kUtf8StreamName);
    TEST_ASSERT_NOT_NULL(node);

    utf8_hello_wait_t hw;
    memset(&hw, 0, sizeof(hw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_hello_req_async(&g_host, 0U, on_hello_done, &hw));
    for (int i = 0; (i < 16) && !hw.done; ++i) {
        odx_mock_bus_advance_ms(&g_bus, 10U);
        pump_host_and_custom(node);
    }
    TEST_ASSERT_TRUE(hw.done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, hw.st);
    TEST_ASSERT_EQUAL_UINT16(3U, hw.info.catalog_count);
    TEST_ASSERT_EQUAL_UINT16(256U, hw.info.peer_pipe_max_frame);

    utf8_browse_wait_t bw;
    memset(&bw, 0, sizeof(bw));
    uint16_t cursor = 0U;
    for (int page = 0; page < 4; ++page) {
        bw.done = false;
        bw.st = ODX_ERR_TIMEOUT;
        TEST_ASSERT_EQUAL_INT32(ODX_OK,
                                odx_link_browse_async(&g_host, cursor, 0U, on_browse_item, on_browse_done, &bw));
        for (int i = 0; (i < 32) && !bw.done; ++i) {
            odx_mock_bus_advance_ms(&g_bus, 10U);
            pump_host_and_custom(node);
        }
        TEST_ASSERT_TRUE(bw.done);
        TEST_ASSERT_EQUAL_INT32(ODX_OK, bw.st);
        if (bw.next >= bw.total) { break; }
        cursor = bw.next;
    }
    TEST_ASSERT_EQUAL_UINT16(3U, bw.total);
    TEST_ASSERT_EQUAL_UINT16(3U, bw.count);
    TEST_ASSERT_EQUAL_UINT16(expected_pid, bw.items[0].id);
    TEST_ASSERT_EQUAL_STRING(kUtf8ParamName, bw.items[0].name);
    TEST_ASSERT_EQUAL_UINT16(expected_cid, bw.items[1].id);
    TEST_ASSERT_EQUAL_STRING(kUtf8CmdName, bw.items[1].name);
    TEST_ASSERT_EQUAL_UINT16(expected_sid, bw.items[2].id);
    TEST_ASSERT_EQUAL_STRING(kUtf8StreamName, bw.items[2].name);

    utf8_cmd_wait_t pw;
    memset(&pw, 0, sizeof(pw));
    odx_link_val_t set_v;
    set_v.type = ODX_VAL_U32;
    set_v.v.u32 = 1337U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_link_param_set_name_sbo(&g_host, kUtf8ParamName, &set_v, 1, 0U, on_cmd_done, &pw));
    for (int i = 0; (i < 32) && !pw.done; ++i) {
        odx_mock_bus_advance_ms(&g_bus, 10U);
        pump_host_and_custom(node);
    }
    TEST_ASSERT_TRUE(pw.done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, pw.res.status);
    TEST_ASSERT_EQUAL_UINT32(1337U, odx_test_custom_node_param_val(node));

    utf8_pget_wait_t pgw;
    memset(&pgw, 0, sizeof(pgw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_get_name(&g_host, kUtf8ParamName, 0U, on_param_get_done, &pgw));
    for (int i = 0; (i < 32) && !pgw.done; ++i) {
        odx_mock_bus_advance_ms(&g_bus, 10U);
        pump_host_and_custom(node);
    }
    TEST_ASSERT_TRUE(pgw.done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, pgw.st);
    TEST_ASSERT_EQUAL_UINT16(expected_pid, pgw.id);
    odx_link_val_t pg_conv;
    memset(&pg_conv, 0, sizeof(pg_conv));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_val_convert(&pgw.val, ODX_VAL_U32, &pg_conv));
    TEST_ASSERT_EQUAL_UINT32(1337U, pg_conv.v.u32);

    utf8_cmd_wait_t cw;
    memset(&cw, 0, sizeof(cw));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_send_name_sbo(&g_host, kUtf8CmdName, -42, 1, 0U, on_cmd_done, &cw));
    for (int i = 0; (i < 32) && !cw.done; ++i) {
        odx_mock_bus_advance_ms(&g_bus, 10U);
        pump_host_and_custom(node);
    }
    TEST_ASSERT_TRUE(cw.done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, cw.res.status);
    TEST_ASSERT_EQUAL_UINT32(1U, odx_test_custom_node_cmd_calls(node));
    TEST_ASSERT_EQUAL_INT64(-42, odx_test_custom_node_cmd_last_arg(node));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_test_custom_node_push_stream(node, 777U, 1234U));
    for (int i = 0; i < 16; ++i) {
        odx_mock_bus_advance_ms(&g_bus, 10U);
        pump_host_and_custom(node);
    }
    TEST_ASSERT_EQUAL_UINT32(777U, rx_stream_val);
    odx_link_val_t sval;
    memset(&sval, 0, sizeof(sval));
    uint32_t stick = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_last_name(&g_host, kUtf8StreamName, &sval, &stick));
    TEST_ASSERT_EQUAL_UINT32(ODX_VAL_U32, sval.type);
    TEST_ASSERT_EQUAL_UINT32(777U, sval.v.u32);
    TEST_ASSERT_EQUAL_UINT32(1234U, stick);

    odx_test_custom_node_destroy(node);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_default_and_custom_user_cfg_macros_isolated);
    RUN_TEST(test_default_host_browses_and_addresses_custom_62b_utf8_names);
    return UNITY_END();
}
