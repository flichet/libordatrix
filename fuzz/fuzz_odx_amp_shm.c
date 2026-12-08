/* SPDX-License-Identifier: Apache-2.0 */
#include <stdalign.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "ordatrix/odx_amp_shm.h"
#include "ordatrix/ordatrix.h"

typedef struct {
    uint32_t cache_cleans;
    uint32_t cache_invs;
    uint32_t doorbells;
    uint32_t now_ms;
} fuzz_amp_obs_t;

static void fuzz_cache_clean(void *user_ctx, const void *addr, uint32_t len) {
    (void)addr;
    (void)len;
    ((fuzz_amp_obs_t *)user_ctx)->cache_cleans++;
}

static void fuzz_cache_inv(void *user_ctx, void *addr, uint32_t len) {
    (void)addr;
    (void)len;
    ((fuzz_amp_obs_t *)user_ctx)->cache_invs++;
}

static void fuzz_notify_peer(void *user_ctx) { ((fuzz_amp_obs_t *)user_ctx)->doorbells++; }

static uint32_t fuzz_tick_ms(void *user_ctx) { return ((const fuzz_amp_obs_t *)user_ctx)->now_ms; }

static void fuzz_corrupt_ring_hdr(odx_amp_shm_ring_hdr_t *r, const uint8_t *p, size_t len) {
    if (len < 1U) { return; }
    uint8_t field = p[0] % 8U;
    uint32_t val = (uint32_t)p[0];
    for (size_t i = 1U; (i < len) && (i < 5U); ++i) {
        val = (val << 8U) | (uint32_t)p[i];
    }
    if (field == 0U) {
        r->magic = val;
    } else if (field == 1U) {
        r->version = val;
    } else if (field == 2U) {
        r->capacity = val;
    } else if (field == 3U) {
        r->write_idx = val;
    } else if (field == 4U) {
        r->read_idx = val;
    } else if (field == 5U) {
        r->tx_drops = val;
    } else if (field == 6U) {
        r->notify_seq = val;
    } else {
        r->rx_seq = val;
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if ((data == NULL) || (size == 0U)) { return 0; }

    static alignas(64) uint8_t shm[2048];
    memset(shm, 0, sizeof(shm));

    fuzz_amp_obs_t obs;
    memset(&obs, 0, sizeof(obs));
    obs.now_ms = 100U;

    odx_amp_shm_ops_t ops;
    memset(&ops, 0, sizeof(ops));
    ops.cache_clean = fuzz_cache_clean;
    ops.cache_invalidate = fuzz_cache_inv;
    ops.notify_peer = fuzz_notify_peer;
    ops.get_tick_ms = fuzz_tick_ms;
    ops.user_ctx = &obs;
    const odx_amp_shm_ops_t *use_ops = ((data[0] & 0x01U) != 0U) ? &ops : NULL;

    odx_amp_shm_ep_t ep0, ep1;
    memset(&ep0, 0, sizeof(ep0));
    memset(&ep1, 0, sizeof(ep1));

    /* Adversarial attach against raw/unformatted fuzzer bytes */
    size_t copy_n = (size > sizeof(shm)) ? sizeof(shm) : size;
    memcpy(shm, data, copy_n);
    odx_amp_role_t role = ((data[0] & 0x02U) != 0U) ? ODX_AMP_ROLE_CORE1 : ODX_AMP_ROLE_CORE0;
    (void)odx_amp_shm_attach(&ep0, shm, (uint32_t)sizeof(shm), role, use_ops);
    (void)odx_amp_shm_attach(&ep0, shm + 1U, (uint32_t)(sizeof(shm) - 1U), role, use_ops);
    (void)odx_amp_shm_attach(&ep0, shm, 64U, role, use_ops);
    (void)odx_amp_shm_attach(&ep0, shm, (uint32_t)sizeof(shm), (odx_amp_role_t)9U, use_ops);
    if (ep0.tx_ring != NULL) {
        uint8_t sink[128];
        size_t got = 0U;
        (void)odx_amp_shm_read(&ep0, sink, sizeof(sink), &got);
        (void)odx_amp_shm_write(&ep0, data, (uint16_t)(size > 64U ? 64U : size));
    }
    odx_amp_shm_detach(&ep0);

    /* Valid format followed by fuzzer-driven header/index corruption + link step */
    if (odx_amp_shm_format_ex(shm, (uint32_t)sizeof(shm), use_ops) != ODX_OK) { return 0; }
    if ((odx_amp_shm_attach(&ep0, shm, (uint32_t)sizeof(shm), ODX_AMP_ROLE_CORE0, use_ops) != ODX_OK) ||
        (odx_amp_shm_attach(&ep1, shm, (uint32_t)sizeof(shm), ODX_AMP_ROLE_CORE1, use_ops) != ODX_OK)) {
        return 0;
    }

    static uint8_t l0_rx[512], l0_tx[512], l1_rx[512], l1_tx[512];
    static odx_link_entry_t l0_ent[4], l1_ent[4];
    odx_pipe_io_t pio0 = odx_amp_shm_make_pipe_io(&ep0);
    odx_pipe_io_t pio1 = *odx_amp_shm_pipe_io();
    (void)pio1;

    odx_link_cfg_t c0, c1;
    odx_link_cfg_init(&c0, 1U, 0xA001U);
    c0.pipe_io = &pio0;
    c0.pipe_io_ctx = &ep0;
    c0.pipe_rx_buf = l0_rx;
    c0.pipe_rx_buf_cap = sizeof(l0_rx);
    c0.pipe_tx_buf = l0_tx;
    c0.pipe_tx_buf_cap = sizeof(l0_tx);
    c0.pipe_max_frame = 256U;
    c0.entries = l0_ent;
    c0.entries_cap = 4U;

    odx_link_cfg_init(&c1, 2U, 0xA002U);
    c1.pipe_io = &pio0;
    c1.pipe_io_ctx = &ep1;
    c1.pipe_rx_buf = l1_rx;
    c1.pipe_rx_buf_cap = sizeof(l1_rx);
    c1.pipe_tx_buf = l1_tx;
    c1.pipe_tx_buf_cap = sizeof(l1_tx);
    c1.pipe_max_frame = 256U;
    c1.entries = l1_ent;
    c1.entries_cap = 4U;

    odx_link_t link0, link1;
    if ((odx_link_init(&link0, &c0) != ODX_OK) || (odx_link_init(&link1, &c1) != ODX_OK)) { return 0; }

    size_t off = 1U;
    uint8_t out_buf[256];
    while ((off + 2U) <= size) {
        uint8_t op = data[off++] % 5U;
        uint16_t chunk = (uint16_t)(data[off++] & 0x7FU);
        if (chunk > (size - off)) { chunk = (uint16_t)(size - off); }
        if (op == 0U) {
            (void)odx_amp_shm_write(&ep0, data + off, chunk);
        } else if (op == 1U) {
            size_t got = 0U;
            (void)odx_amp_shm_read(&ep1, out_buf, sizeof(out_buf), &got);
        } else if (op == 2U) {
            fuzz_corrupt_ring_hdr(ep0.tx_ring, data + off, chunk);
        } else if (op == 3U) {
            fuzz_corrupt_ring_hdr(ep1.rx_ring, data + off, chunk);
        } else {
            if ((ep0.tx_data != NULL) && (chunk > 0U)) {
                uint32_t wcopy = (chunk > ep0.capacity) ? ep0.capacity : (uint32_t)chunk;
                memcpy(ep0.tx_data, data + off, wcopy);
            }
            obs.now_ms += 10U;
            (void)odx_amp_shm_step(&ep1, &link1, obs.now_ms);
            (void)odx_amp_shm_step(&ep0, &link0, obs.now_ms);
        }
        off += chunk;
    }

    odx_amp_shm_detach(&ep0);
    odx_amp_shm_detach(&ep1);
    return 0;
}
