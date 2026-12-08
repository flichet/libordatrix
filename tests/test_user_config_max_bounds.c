/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"

#include <string.h>

#include "ordatrix/ordatrix.h"

ODX_STATIC_ASSERT(ODX_DEFAULT_FRAME_SIZE == 64U, "extreme fixture must use 64B frame size");
ODX_STATIC_ASSERT(ODX_LINK_NAME_MAX == 256U, "extreme fixture must use 256B local name limit");
ODX_STATIC_ASSERT(ODX_LINK_REMOTE_NAME_MAX == 256U, "extreme fixture must use 256B remote name limit");
ODX_STATIC_ASSERT(ODX_ENUM_NAME_MAX == 128U, "extreme fixture must use 128B enum name limit");
ODX_STATIC_ASSERT(ODX_ENUM_MAX_ITEMS == 64U, "extreme fixture must use 64 enum items");
ODX_STATIC_ASSERT(ODX_LINK_MAX_PENDING_SINGLE == 32U, "extreme fixture must allow 32 pending single transfers");
ODX_STATIC_ASSERT(ODX_LINK_MAX_PENDING_EVENTS == 32U, "extreme fixture must allow 32 pending events");
ODX_STATIC_ASSERT(ODX_LINK_EVENT_MAX_RETRIES == 32U, "extreme fixture must allow 32 event retries");

static odx_link_t g_link;
static odx_link_cfg_t g_cfg;
static odx_link_entry_t g_entries[8];
static char g_name250[256];
static uint8_t g_dgram_tx[64];
static uint8_t g_pipe_rx[256];
static uint8_t g_pipe_tx[256];
static uint8_t g_buf_rx[32];

static int32_t dummy_send_dgram(void *ctx, const uint8_t *frame, uint16_t len) {
    (void)ctx;
    (void)frame;
    return (int32_t)len;
}

static int32_t dummy_send_bytes(void *ctx, const uint8_t *data, uint16_t len) {
    (void)ctx;
    (void)data;
    return (int32_t)len;
}

static odx_status_t dummy_cmd(void *ctx, int64_t arg) {
    (void)ctx;
    (void)arg;
    return ODX_OK;
}

static const odx_dgram_io_t k_dio = {dummy_send_dgram, NULL, NULL};
static const odx_pipe_io_t k_pio = {dummy_send_bytes, NULL, NULL};

void setUp(void) {}
void tearDown(void) {}

void test_extreme_bounds_256b_names_and_64b_frame_compile_and_bind(void) {
    odx_link_cfg_init(&g_cfg, 10U, 0xA5A50001U);
    g_cfg.dgram_io = &k_dio;
    g_cfg.pipe_io = &k_pio;
    g_cfg.dgram_tx_buf = g_dgram_tx;
    g_cfg.dgram_tx_buf_cap = sizeof(g_dgram_tx);
    g_cfg.pipe_rx_buf = g_pipe_rx;
    g_cfg.pipe_rx_buf_cap = sizeof(g_pipe_rx);
    g_cfg.pipe_tx_buf = g_pipe_tx;
    g_cfg.pipe_tx_buf_cap = sizeof(g_pipe_tx);
    g_cfg.entries = g_entries;
    g_cfg.entries_cap = 8U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&g_link, &g_cfg));

    memset(g_name250, 'x', 250U);
    g_name250[250] = '\0';

    uint32_t pval = 12U;
    uint32_t rxv = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK,
                            odx_link_param_bind_u32(&g_link, 1U, g_name250, &pval, 0U, 100U, (uint8_t)ODX_ACCESS_RW));
    g_name250[0] = 'c';
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&g_link, 2U, g_name250, dummy_cmd, NULL, 0U));
    g_name250[0] = 'b';
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_buf_bind(&g_link, 3U, g_name250, g_buf_rx, sizeof(g_buf_rx), ODX_ACCESS_RW, NULL, NULL));
    g_name250[0] = 's';
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_rx_add(&g_link, g_name250, ODX_VAL_U32, &rxv, 0U));
    TEST_ASSERT_EQUAL_UINT16(4U, g_link.entry_count);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_extreme_bounds_256b_names_and_64b_frame_compile_and_bind);
    return UNITY_END();
}
