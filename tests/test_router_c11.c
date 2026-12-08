/* SPDX-License-Identifier: Apache-2.0 */
#include "unity.h"

#include <string.h>

#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_router.h"

typedef struct {
    uint8_t frames[16][512];
    size_t lens[16];
    uint32_t count;
    odx_status_t force_err;
} rt_port_cap_t;

typedef struct {
    uint32_t now_ms;
    uint32_t local_count;
    uint8_t last_ingress;
    uint16_t last_dst;
    uint16_t last_src;
} rt_app_cap_t;

static odx_status_t rt_port_send(void *ctx, const uint8_t *frame, size_t len) {
    rt_port_cap_t *c = (rt_port_cap_t *)ctx;
    if (c->force_err != ODX_OK) { return c->force_err; }
    if ((c->count < 16U) && (len <= sizeof(c->frames[0]))) {
        memcpy(c->frames[c->count], frame, len);
        c->lens[c->count] = len;
        c->count++;
    }
    return ODX_OK;
}

static void rt_local_rx(void *ctx, uint8_t ingress_port, const odx_hdr_t *hdr, uint16_t dst_node_id,
                        const uint8_t *frame, size_t frame_len) {
    (void)frame;
    (void)frame_len;
    rt_app_cap_t *a = (rt_app_cap_t *)ctx;
    a->local_count++;
    a->last_ingress = ingress_port;
    a->last_dst = dst_node_id;
    a->last_src = (hdr != NULL) ? hdr->node_id : 0U;
}

static uint32_t rt_now(void *ctx) { return ((const rt_app_cap_t *)ctx)->now_ms; }

static uint16_t make_pipe_frame(uint16_t src, uint16_t dst, uint32_t seq, uint8_t *out, uint16_t cap) {
    const uint8_t payload[2] = {0x61U, 0x00U};
    odx_hdr_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = ODX_FRAME_MAGIC;
    hdr.proto_ver = ODX_PROTO_VERSION;
    hdr.msg_type = ODX_MSG_HEARTBEAT;
    hdr.node_id = src;
    hdr.flags = odx_flags_with_crc_profile(ODX_FLAG_NONE, ODX_CRC32C);
    hdr.boot_id = 0x101U;
    hdr.seq_or_req_id = seq;
    hdr.tick_ms = 50U;
    hdr.schema_or_cmd = 0U;
    hdr.payload_len = (uint16_t)sizeof(payload);
    uint16_t wlen = 0U;
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_encode_addressed(ODX_CHANNEL_PIPE, 256U, &hdr, dst, payload, out, cap, &wlen, NULL));
    return wlen;
}

void setUp(void) {}
void tearDown(void) {}

static void test_router_guards_and_static_routes(void) {
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_init(NULL, NULL));

    uint8_t rx0[512], rx1[512];
    rt_port_cap_t cap0, cap1;
    memset(&cap0, 0, sizeof(cap0));
    memset(&cap1, 0, sizeof(cap1));
    odx_router_port_cfg_t pcfgs[2] = {{ODX_CHANNEL_PIPE, 256U, rx0, sizeof(rx0), rt_port_send, &cap0, NULL},
                                      {ODX_CHANNEL_PIPE, 256U, rx1, sizeof(rx1), rt_port_send, &cap1, NULL}};
    odx_router_port_t ports[2];
    odx_router_route_t routes[2];
    odx_router_t rtr;
    odx_router_cfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.port_cfgs = pcfgs;
    cfg.ports = ports;
    cfg.port_count = 2U;
    cfg.routes = routes;
    cfg.route_cap = 2U;
    cfg.local_node_id = 99U;

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_add_static_route(&rtr, 1U, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_init(&rtr, &cfg));

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_add_static_route(&rtr, ODX_NODE_ID_ANY, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_add_static_route(&rtr, ODX_NODE_ID_BROADCAST, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_router_add_static_route(&rtr, 10U, 2U));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_add_static_route(&rtr, 10U, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_add_static_route(&rtr, 20U, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TOO_LARGE, odx_router_add_static_route(&rtr, 30U, 0U));

    uint8_t out_p = 99U;
    bool is_static = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_lookup(&rtr, 10U, &out_p, &is_static));
    TEST_ASSERT_EQUAL_UINT8(0U, out_p);
    TEST_ASSERT_TRUE(is_static);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_router_lookup(&rtr, 30U, &out_p, &is_static));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_remove_route(&rtr, 20U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_router_remove_route(&rtr, 20U));
}

static void test_router_learning_local_broadcast_and_dedup(void) {
    uint8_t rx0[1024], rx1[1024], rx2[1024];
    rt_port_cap_t caps[3];
    memset(caps, 0, sizeof(caps));
    rt_app_cap_t app;
    memset(&app, 0, sizeof(app));
    app.now_ms = 100U;

    odx_router_port_cfg_t pcfgs[3] = {{ODX_CHANNEL_PIPE, 256U, rx0, sizeof(rx0), rt_port_send, &caps[0], NULL},
                                      {ODX_CHANNEL_PIPE, 256U, rx1, sizeof(rx1), rt_port_send, &caps[1], NULL},
                                      {ODX_CHANNEL_PIPE, 256U, rx2, sizeof(rx2), rt_port_send, &caps[2], NULL}};
    odx_router_port_t ports[3];
    odx_router_route_t routes[4];
    odx_router_t rtr;
    odx_router_cfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.port_cfgs = pcfgs;
    cfg.ports = ports;
    cfg.port_count = 3U;
    cfg.routes = routes;
    cfg.route_cap = 4U;
    cfg.local_node_id = 50U;
    cfg.on_local_frame = rt_local_rx;
    cfg.local_ctx = &app;
    cfg.now_ms = rt_now;
    cfg.time_ctx = &app;
    cfg.flood_unknown = false;
    cfg.has_default_uplink = true;
    cfg.default_uplink_port = 2U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_init(&rtr, &cfg));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_add_static_route(&rtr, 2U, 1U));

    /* Unicast from node 1 on port 0 to node 2 (learned route 1->port0, forwarded to port 1) */
    uint8_t wire[128];
    uint16_t wl = make_pipe_frame(1U, 2U, 10U, wire, (uint16_t)sizeof(wire));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, wire, wl));
    TEST_ASSERT_EQUAL_UINT32(1U, caps[1].count);
    TEST_ASSERT_EQUAL_UINT32(0U, caps[0].count);
    /* Duplicate feed of same frame breaks loop via dedup */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, wire, wl));
    TEST_ASSERT_EQUAL_UINT32(1U, caps[1].count);

    /* Unaddressed frame from node 3 on port 1 delivers locally and forwards to default uplink port
     * 2 */
    app.now_ms = 200U;
    wl = make_pipe_frame(3U, 0U, 11U, wire, (uint16_t)sizeof(wire));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 1U, wire, wl));
    TEST_ASSERT_EQUAL_UINT32(1U, caps[2].count);
    TEST_ASSERT_EQUAL_UINT32(1U, app.local_count);

    /* Frame addressed directly to local_node_id=50 terminates locally without forwarding */
    wl = make_pipe_frame(1U, 50U, 12U, wire, (uint16_t)sizeof(wire));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, wire, wl));
    TEST_ASSERT_EQUAL_UINT32(2U, app.local_count);
    TEST_ASSERT_EQUAL_UINT16(50U, app.last_dst);

    /* Broadcast frame fans out to all non-ingress ports and local */
    wl = make_pipe_frame(1U, ODX_NODE_ID_BROADCAST, 13U, wire, (uint16_t)sizeof(wire));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, wire, wl));
    TEST_ASSERT_EQUAL_UINT32(2U, caps[1].count);
    TEST_ASSERT_EQUAL_UINT32(2U, caps[2].count);
    TEST_ASSERT_EQUAL_UINT32(3U, app.local_count);

    /* Unknown unicast dropped when flood_unknown is false */
    wl = make_pipe_frame(1U, 777U, 14U, wire, (uint16_t)sizeof(wire));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, wire, wl));

    /* Clear dynamic routes leaves static route to node 2 intact */
    odx_router_clear_dynamic_routes(&rtr);
    uint8_t port_out = 99U;
    bool is_stat = false;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_OUT_OF_RANGE, odx_router_lookup(&rtr, 1U, &port_out, &is_stat));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_lookup(&rtr, 2U, &port_out, &is_stat));
    TEST_ASSERT_TRUE(is_stat);

    /* Partial stall poll drops stalled bytes safely */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_feed_bytes(&rtr, 0U, wire, 8U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_poll(&rtr, 1000U));

    odx_router_stats_t st;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_router_get_stats(&rtr, &st));
    TEST_ASSERT_EQUAL_UINT32(1U, st.frames_dropped_loop);
    TEST_ASSERT_EQUAL_UINT32(1U, st.frames_dropped_unknown);
    TEST_ASSERT_EQUAL_UINT32(1U, st.frames_broadcast);
    TEST_ASSERT_EQUAL_UINT32(3U, st.frames_local);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_router_guards_and_static_routes);
    RUN_TEST(test_router_learning_local_broadcast_and_dedup);
    return UNITY_END();
}
