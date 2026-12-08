/* SPDX-License-Identifier: Apache-2.0 */
#include "test_custom_node_api.h"

#include <string.h>

#include "ordatrix/odx_crc.h"
#include "ordatrix/ordatrix.h"

ODX_STATIC_ASSERT(ODX_DEFAULT_FRAME_SIZE == 256U, "custom fixture must override ODX_DEFAULT_FRAME_SIZE to 256");
ODX_STATIC_ASSERT(ODX_LINK_NAME_MAX == 64U, "custom fixture must override ODX_LINK_NAME_MAX to 64");
ODX_STATIC_ASSERT(ODX_LINK_REMOTE_NAME_MAX == 128U, "custom fixture must preserve ODX_LINK_REMOTE_NAME_MAX 128");
ODX_STATIC_ASSERT(ODX_ENUM_NAME_MAX == 48U, "custom fixture must override ODX_ENUM_NAME_MAX to 48");
ODX_STATIC_ASSERT(ODX_ENUM_MAX_ITEMS == 16U, "custom fixture must override ODX_ENUM_MAX_ITEMS to 16");
ODX_STATIC_ASSERT(ODX_LINK_LOG_MAX_TEXT == 128U, "custom fixture must override ODX_LINK_LOG_MAX_TEXT to 128");
ODX_STATIC_ASSERT(ODX_DEFAULT_DGRAM_TTL_MS == 250U, "custom fixture must override ODX_DEFAULT_DGRAM_TTL_MS to 250");
ODX_STATIC_ASSERT(ODX_DEFAULT_REQ_TIMEOUT_MS == 750U, "custom fixture must override ODX_DEFAULT_REQ_TIMEOUT_MS to 750");

#if !defined(ODX_CRC32C_SMALL_TABLE) || (ODX_CRC32C_SMALL_TABLE == 0)
#error "custom fixture must enable ODX_CRC32C_SMALL_TABLE"
#endif

struct odx_test_custom_node {
    odx_link_t link;
    odx_pipe_io_t pipe_io;
    uint8_t pipe_rx[2048];
    uint8_t pipe_tx[2048];
    odx_link_entry_t entries[8];
    uint32_t param_val;
    uint32_t stream_val;
    char stream_name[ODX_LINK_NAME_MAX];
    uint32_t cmd_calls;
    int64_t cmd_last_arg;
    uint32_t now_ms;
    odx_test_pipe_tx_fn_t pipe_tx_fn;
    void *pipe_ctx;
};

static struct odx_test_custom_node g_custom_node;

static int32_t custom_pipe_send(void *io_ctx, const uint8_t *data, uint16_t len) {
    struct odx_test_custom_node *node = (struct odx_test_custom_node *)io_ctx;
    if ((node == NULL) || (node->pipe_tx_fn == NULL)) { return (int32_t)ODX_ERR_INVALID_ARG; }
    size_t sent = node->pipe_tx_fn(node->pipe_ctx, data, (size_t)len);
    return (int32_t)sent;
}

static uint32_t custom_pipe_tick_ms(void *io_ctx) {
    const struct odx_test_custom_node *node = (const struct odx_test_custom_node *)io_ctx;
    return (node != NULL) ? node->now_ms : 0U;
}

static odx_status_t custom_cmd_cb(void *ctx, int64_t arg) {
    struct odx_test_custom_node *node = (struct odx_test_custom_node *)ctx;
    if (node == NULL) { return ODX_ERR_INVALID_ARG; }
    node->cmd_calls++;
    node->cmd_last_arg = arg;
    return ODX_OK;
}

odx_test_custom_node_t *odx_test_custom_node_create(odx_test_pipe_tx_fn_t pipe_tx, void *pipe_ctx,
                                                    const char *param_name, uint32_t init_param_val,
                                                    const char *cmd_name, const char *stream_name) {
    memset(&g_custom_node, 0, sizeof(g_custom_node));
    g_custom_node.pipe_tx_fn = pipe_tx;
    g_custom_node.pipe_ctx = pipe_ctx;
    g_custom_node.param_val = init_param_val;
    g_custom_node.pipe_io.send_bytes = custom_pipe_send;
    g_custom_node.pipe_io.get_tick_ms = custom_pipe_tick_ms;

    static odx_link_cfg_t cfg;
    odx_link_cfg_init(&cfg, 2U, 0x22220002U);
    if ((cfg.dgram_ttl_ms != ODX_DEFAULT_DGRAM_TTL_MS) || (cfg.pipe_req_timeout_ms != ODX_DEFAULT_REQ_TIMEOUT_MS)) {
        return NULL;
    }
    cfg.pipe_io = &g_custom_node.pipe_io;
    cfg.pipe_io_ctx = &g_custom_node;
    cfg.pipe_rx_buf = g_custom_node.pipe_rx;
    cfg.pipe_rx_buf_cap = sizeof(g_custom_node.pipe_rx);
    cfg.pipe_tx_buf = g_custom_node.pipe_tx;
    cfg.pipe_tx_buf_cap = sizeof(g_custom_node.pipe_tx);
    cfg.entries = g_custom_node.entries;
    cfg.entries_cap = 8U;
    cfg.expected_node_id = 1U;
    cfg.pipe_max_frame = ODX_DEFAULT_FRAME_SIZE;

    if (odx_link_init(&g_custom_node.link, &cfg) != ODX_OK) { return NULL; }

    uint16_t pid = odx_link_name_id(param_name);
    if (pid == 0U) { return NULL; }
    if (odx_link_param_bind_u32(&g_custom_node.link, pid, param_name, &g_custom_node.param_val, 0U, 100000U,
                                (uint8_t)(ODX_LINK_READ | ODX_LINK_WRITE | ODX_LINK_SBO)) != ODX_OK) {
        return NULL;
    }

    uint16_t cid = odx_link_name_id(cmd_name);
    if (cid == 0U) { return NULL; }
    if (odx_link_cmd_bind(&g_custom_node.link, cid, cmd_name, custom_cmd_cb, &g_custom_node, ODX_LINK_SBO) != ODX_OK) {
        return NULL;
    }

    if ((stream_name != NULL) && (strlen(stream_name) < sizeof(g_custom_node.stream_name))) {
        static odx_stream_opts_t sopts;
        memset(&sopts, 0, sizeof(sopts));
        sopts.qos = ODX_QOS_RELIABLE;
        if (odx_link_stream_add(&g_custom_node.link, stream_name, ODX_VAL_U32, &g_custom_node.stream_val, &sopts) !=
            ODX_OK) {
            return NULL;
        }
        memcpy(g_custom_node.stream_name, stream_name, strlen(stream_name) + 1U);
    }

    return &g_custom_node;
}

void odx_test_custom_node_destroy(odx_test_custom_node_t *node) { (void)node; }

int32_t odx_test_custom_node_push_stream(odx_test_custom_node_t *node, uint32_t val, uint32_t tick_ms) {
    if ((node == NULL) || (node->stream_name[0] == '\0')) { return (int32_t)ODX_ERR_INVALID_ARG; }
    node->stream_val = val;
    odx_link_val_t sv;
    sv.type = ODX_VAL_U32;
    sv.v.u32 = val;
    return (int32_t)odx_link_stream_push_name(&node->link, node->stream_name, &sv, tick_ms, ODX_QOS_RELIABLE);
}

void odx_test_custom_node_feed_pipe(odx_test_custom_node_t *node, const uint8_t *data, size_t len) {
    if ((node != NULL) && (data != NULL) && (len > 0U)) { (void)odx_link_feed_bytes(&node->link, data, len); }
}

void odx_test_custom_node_poll(odx_test_custom_node_t *node, uint32_t now_ms) {
    if (node != NULL) {
        node->now_ms = now_ms;
        (void)odx_link_poll(&node->link, now_ms);
    }
}

uint32_t odx_test_custom_node_frame_size(void) { return ODX_DEFAULT_FRAME_SIZE; }
uint32_t odx_test_custom_node_name_max(void) { return ODX_LINK_NAME_MAX; }
uint32_t odx_test_custom_node_default_req_timeout_ms(void) { return ODX_DEFAULT_REQ_TIMEOUT_MS; }
uint32_t odx_test_custom_node_default_dgram_ttl_ms(void) { return ODX_DEFAULT_DGRAM_TTL_MS; }
uint32_t odx_test_custom_node_param_val(const odx_test_custom_node_t *node) {
    return (node != NULL) ? node->param_val : 0U;
}
uint32_t odx_test_custom_node_cmd_calls(const odx_test_custom_node_t *node) {
    return (node != NULL) ? node->cmd_calls : 0U;
}
int64_t odx_test_custom_node_cmd_last_arg(const odx_test_custom_node_t *node) {
    return (node != NULL) ? node->cmd_last_arg : 0;
}
uint32_t odx_test_custom_node_crc_val(const uint8_t *data, size_t len) {
    return odx_crc_compute(ODX_CRC32C, data, len);
}
