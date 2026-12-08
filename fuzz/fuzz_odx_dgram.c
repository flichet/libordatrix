/* SPDX-License-Identifier: Apache-2.0 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "ordatrix/ordatrix.h"

typedef struct {
    uint64_t recs;
    uint64_t sum;
    uint32_t reboots;
    uint32_t errs;
} fuzz_dgram_sink_t;

static void fuzz_on_telemetry(void *app_ctx, const odx_hdr_t *hdr, const uint8_t *rec, uint16_t rec_sz) {
    fuzz_dgram_sink_t *s = (fuzz_dgram_sink_t *)app_ctx;
    s->recs++;
    s->sum += hdr->tick_ms + rec_sz;
    if ((rec != NULL) && (rec_sz >= 4U)) {
        float f = 0.0F;
        (void)odx_f32_le_read(rec, &f);
    }
}

static void fuzz_on_reboot(void *app_ctx, uint16_t nid, uint32_t ob, uint32_t nb) {
    (void)nid;
    (void)ob;
    (void)nb;
    ((fuzz_dgram_sink_t *)app_ctx)->reboots++;
}

static void fuzz_on_err(void *app_ctx, odx_status_t err, const odx_hdr_t *hdr) {
    (void)err;
    (void)hdr;
    ((fuzz_dgram_sink_t *)app_ctx)->errs++;
}

static void fuzz_feed_synthesized(odx_dgram_rx_t *rx, const uint8_t *data, size_t size) {
    if (size < 4U) { return; }
    uint8_t frame[ODX_MAX_FRAME_SIZE];
    size_t pay_len = size - 2U;
    if (pay_len > ODX_MAX_PAYLOAD) { pay_len = ODX_MAX_PAYLOAD; }

    odx_crc_profile_t tx_prof = (odx_crc_profile_t)((data[1] >> 4U) & 0x03U);
    uint16_t base_flags = ((data[0] & 1U) != 0U) ? ODX_FLAG_FRAGMENTED : ODX_FLAG_NONE;
    if ((data[1] & 0x40U) != 0U) { base_flags |= ODX_FLAG_STRICT_HD6; }
    uint16_t enc_max = ((data[1] & 0x80U) != 0U) ? ODX_MAX_FRAME_SIZE : 0U;

    odx_hdr_t hdr;
    hdr.magic = ODX_FRAME_MAGIC;
    hdr.proto_ver = ODX_PROTO_VERSION;
    hdr.msg_type = ((data[0] & 1U) != 0U) ? ODX_MSG_TELEMETRY_FRAG : ODX_MSG_TELEMETRY_BATCH;
    hdr.node_id = (uint16_t)(((data[1] & 0x0FU) == 0U) ? 1U : (data[1] & 0x0FU));
    hdr.flags = odx_flags_with_crc_profile(base_flags, tx_prof);
    hdr.boot_id = (uint32_t)(data[0] >> 2U) + 1U;
    hdr.seq_or_req_id = (uint32_t)data[1];
    hdr.tick_ms = ((uint32_t)data[0] << 8U) | data[1];
    hdr.schema_or_cmd = 1U;
    hdr.payload_len = (uint16_t)pay_len;

    uint16_t out_len = 0U;
    if (odx_frame_encode(ODX_CHANNEL_DGRAM, enc_max, &hdr, data + 2U, frame, (uint16_t)sizeof(frame), &out_len, NULL) ==
        ODX_OK) {
        (void)odx_dgram_feed(rx, frame, out_len, hdr.tick_ms + (data[0] & 0x1FU));
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if ((data == NULL) || (size == 0U)) { return 0; }

    fuzz_dgram_sink_t sink;
    memset(&sink, 0, sizeof(sink));
    odx_app_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_telemetry = fuzz_on_telemetry;
    cbs.on_peer_reboot = fuzz_on_reboot;
    cbs.on_comm_error = fuzz_on_err;

    uint8_t reasm[4096];
    static const uint16_t k_frame_caps[4] = {0U, 64U, 256U, ODX_MAX_FRAME_SIZE};
    odx_dgram_rx_t rx;
    odx_dgram_rx_cfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.callbacks = &cbs;
    cfg.app_ctx = &sink;
    cfg.expected_node_id = ((data[0] & 0x02U) != 0U) ? 1U : ODX_NODE_ID_ANY;
    cfg.watchdog_timeout_ms = 200U;
    cfg.reasm_buf = reasm;
    cfg.reasm_buf_cap = (uint16_t)sizeof(reasm);
    cfg.max_frame_size = k_frame_caps[(data[0] >> 2U) & 0x03U];

    if (odx_dgram_rx_init(&rx, &cfg) != ODX_OK) { return 0; }
    odx_crc_profile_t rx_prof = (odx_crc_profile_t)((data[0] >> 4U) & 0x03U);
    bool rx_strict = ((data[0] & 0x40U) != 0U);
    (void)odx_dgram_rx_configure_mtu(&rx, cfg.max_frame_size, rx_prof, rx_strict);

    uint8_t mode = (uint8_t)(data[0] % 3U);
    uint32_t now_ms = 100U;
    if (mode == 0U) {
        uint16_t dlen = (size > (ODX_MAX_FRAME_SIZE + 16U)) ? (uint16_t)(ODX_MAX_FRAME_SIZE + 16U) : (uint16_t)size;
        (void)odx_dgram_feed(&rx, data, dlen, now_ms);
    } else if (mode == 1U) {
        size_t off = 1U;
        while ((off + 2U) <= size) {
            uint16_t pkt_len = (uint16_t)(((uint16_t)data[off] << 8U) | data[off + 1U]);
            off += 2U;
            if (pkt_len > (size - off)) { pkt_len = (uint16_t)(size - off); }
            if (pkt_len > (ODX_MAX_FRAME_SIZE + 8U)) { pkt_len = (uint16_t)(ODX_MAX_FRAME_SIZE + 8U); }
            (void)odx_dgram_feed(&rx, data + off, pkt_len, now_ms);
            now_ms += 15U;
            off += pkt_len;
        }
    } else {
        fuzz_feed_synthesized(&rx, data + 1U, size - 1U);
    }

    (void)odx_dgram_rx_poll(&rx, now_ms + 300U);
    (void)odx_dgram_rx_stats(&rx);
    return 0;
}
