/* SPDX-License-Identifier: Apache-2.0 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_router.h"

static odx_status_t fuzz_port_send(void *ctx, const uint8_t *frame, size_t len) {
    (void)ctx;
    volatile uint8_t sink = 0U;
    if ((frame != NULL) && (len > 0U)) { sink = frame[0] ^ frame[len - 1U]; }
    (void)sink;
    return ODX_OK;
}

static void fuzz_local_rx(void *ctx, uint8_t ingress_port, const odx_hdr_t *hdr, uint16_t dst_node_id,
                          const uint8_t *frame, size_t frame_len) {
    (void)ctx;
    (void)ingress_port;
    (void)hdr;
    (void)dst_node_id;
    volatile uint8_t sink = 0U;
    if ((frame != NULL) && (frame_len > 0U)) { sink = frame[0] ^ frame[frame_len - 1U]; }
    (void)sink;
}

static uint32_t fuzz_now_ms(void *ctx) {
    uint32_t *t = (uint32_t *)ctx;
    *t += 5U;
    return *t;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if ((data == NULL) || (size == 0U)) { return 0; }

    uint8_t rx_bufs[3][512];
    odx_router_port_cfg_t pcfgs[3];
    memset(pcfgs, 0, sizeof(pcfgs));
    for (uint8_t p = 0U; p < 3U; ++p) {
        pcfgs[p].channel_mode = (p == 0U) ? ODX_CHANNEL_DGRAM : ODX_CHANNEL_PIPE;
        pcfgs[p].max_frame_size = (p == 2U) ? 128U : 512U;
        pcfgs[p].rx_buf = rx_bufs[p];
        pcfgs[p].rx_buf_cap = sizeof(rx_bufs[p]);
        pcfgs[p].send_bytes = fuzz_port_send;
        pcfgs[p].send_ctx = NULL;
    }

    odx_router_port_t ports[3];
    odx_router_route_t routes[6];
    uint32_t fake_clock = 1000U;

    odx_router_cfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.port_cfgs = pcfgs;
    cfg.ports = ports;
    cfg.port_count = 3U;
    cfg.routes = routes;
    cfg.route_cap = 6U;
    cfg.local_node_id = ((data[0] & 0x01U) != 0U) ? 1U : ODX_NODE_ID_ANY;
    cfg.on_local_frame = fuzz_local_rx;
    cfg.now_ms = fuzz_now_ms;
    cfg.time_ctx = &fake_clock;
    cfg.flood_unknown = (data[0] & 0x02U) != 0U;
    cfg.has_default_uplink = (data[0] & 0x04U) != 0U;
    cfg.default_uplink_port = 0U;
    cfg.dedup_window_ms = ((data[0] & 0x08U) != 0U) ? 20U : 0U;

    odx_router_t router;
    if (odx_router_init(&router, &cfg) != ODX_OK) { return 0; }
    (void)odx_router_add_static_route(&router, 42U, 2U);

    size_t off = 1U;
    while (off < size) {
        uint8_t hdr_byte = data[off++];
        uint8_t port_idx = (uint8_t)(hdr_byte % 3U);
        size_t chunk = (size_t)(hdr_byte & 0x3FU);
        if (chunk == 0U) { chunk = 1U; }
        if ((off + chunk) > size) { chunk = size - off; }
        if (chunk == 0U) { break; }
        (void)odx_router_feed_bytes(&router, port_idx, data + off, chunk);
        off += chunk;
    }

    if (size >= 32U) {
        odx_hdr_t h;
        memset(&h, 0, sizeof(h));
        h.magic = ODX_FRAME_MAGIC;
        h.proto_ver = ODX_PROTO_VERSION;
        h.msg_type = data[1];
        h.flags = (uint16_t)(odx_flags_with_crc_profile(0U, ODX_CRC32C) | ODX_FLAG_ADDRESSED);
        h.seq_or_req_id = (uint32_t)data[2];
        h.node_id = (uint16_t)(10U + (data[3] % 8U));
        h.boot_id = 1U;
        uint16_t pay_len = (uint16_t)((size - 4U > 256U) ? 256U : (size - 4U));
        h.payload_len = pay_len;
        uint8_t frame_buf[512];
        uint16_t flen = 0U;
        uint16_t dst = (uint16_t)((data[4] == 0U) ? 0xFFFFU : data[4]);
        if (odx_frame_encode_addressed(ODX_CHANNEL_PIPE, 512U, &h, dst, data + 4U, frame_buf, 512U, &flen, NULL) ==
            ODX_OK) {
            (void)odx_router_feed_bytes(&router, (uint8_t)(data[0] % 3U), frame_buf, flen);
        }
    }

    odx_router_stats_t st;
    (void)odx_router_get_stats(&router, &st);
    uint8_t lp = 0U;
    (void)odx_router_lookup(&router, 42U, &lp, NULL);
    odx_router_clear_dynamic_routes(&router);
    return 0;
}
