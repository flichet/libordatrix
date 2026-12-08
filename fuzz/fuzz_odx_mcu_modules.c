/* SPDX-License-Identifier: Apache-2.0 */
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "ordatrix/ordatrix.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"

#if !defined(ODX_HAS_MODULE_GUARDS) || defined(ODX_TEST_HAS_SCOPE)
#define ODX_MOD_SCOPE 1
#include "ordatrix/odx_scope.h"
#else
#define ODX_MOD_SCOPE 0
#endif

#if !defined(ODX_HAS_MODULE_GUARDS) || defined(ODX_TEST_HAS_PERSIST)
#define ODX_MOD_PERSIST 1
#include "ordatrix/odx_persist.h"
#else
#define ODX_MOD_PERSIST 0
#endif

#if !defined(ODX_HAS_MODULE_GUARDS) || defined(ODX_TEST_HAS_OTA)
#define ODX_MOD_OTA 1
#include "ordatrix/odx_ota.h"
#else
#define ODX_MOD_OTA 0
#endif

#if ODX_MOD_SCOPE || ODX_MOD_OTA
static int32_t fuzz_link_pipe_tx(void *ctx, const uint8_t *d, uint16_t len) {
    (void)ctx;
    (void)d;
    return (int32_t)len;
}

static uint32_t fuzz_link_tick(void *ctx) {
    (void)ctx;
    return 100U;
}
#endif

#if ODX_MOD_SCOPE
static void fuzz_scope(const uint8_t *data, size_t size) {
    uint8_t ring_buf[32U * ODX_SCOPE_MAX_STRIDE];
    odx_scope_t sc;
    odx_scope_cfg_t cfg = {ring_buf, sizeof(ring_buf), 16U};
    if (odx_scope_init(&sc, &cfg) != ODX_OK) { return; }
    float f = 0.0F;
    int32_t i32 = 0;
    bool b = false;
    (void)odx_scope_add_channel(&sc, 1U, ODX_VAL_F32, &f);
    (void)odx_scope_add_channel(&sc, 2U, ODX_VAL_I32, &i32);
    (void)odx_scope_add_channel(&sc, 3U, ODX_VAL_BOOL, &b);

    odx_scope_trig_cfg_t trig;
    memset(&trig, 0, sizeof(trig));
    uint8_t m = data[0] % 5U;
    trig.mode = (m < 4U) ? (odx_scope_trig_mode_t)m : ODX_SCOPE_TRIG_MANUAL;
    trig.channel_idx = (uint8_t)(data[1] % 3U);
    double ta = 0.0, tb = 5.0;
    if (size >= 18U) {
        memcpy(&ta, data + 2U, sizeof(ta));
        memcpy(&tb, data + 10U, sizeof(tb));
    } else if (size >= 10U) {
        memcpy(&ta, data + 2U, sizeof(ta));
        tb = isfinite(ta) ? (ta + 10.0) : ta;
    }
    trig.thresh_a = ta;
    trig.thresh_b = tb;
    trig.decimation = (uint32_t)((data[0] >> 2U) & 3U) + 1U;
    trig.pre_trigger_samples = (uint32_t)(data[1] & 15U);

    if (odx_scope_arm(&sc, &trig) != ODX_OK) { return; }
    for (size_t pos = 0U; pos + 4U <= size; pos += 4U) {
        memcpy(&f, data + pos, 4U);
        i32 = (int32_t)(pos + data[pos]);
        b = (data[pos] & 1U) != 0U;
        (void)odx_scope_tick(&sc, (uint32_t)pos);
        if ((data[pos] == 0xAAU) && (sc.state != ODX_SCOPE_STATE_CAPTURED)) { (void)odx_scope_force_trigger(&sc); }
    }
    if (sc.state == ODX_SCOPE_STATE_CAPTURED) {
        uint8_t out[96];
        uint32_t tot = odx_scope_export_size(&sc);
        for (uint32_t off = 0U; off < tot; off += 19U) {
            (void)odx_scope_read_chunk(&sc, off, out, 19U);
        }
        uint8_t prx[1024], ptx[1024];
        odx_link_entry_t lents[2];
        odx_pipe_io_t pio = {fuzz_link_pipe_tx, fuzz_link_tick, NULL};
        odx_link_cfg_t lcfg;
        odx_link_cfg_init(&lcfg, 1U, 0x2001U);
        lcfg.pipe_io = &pio;
        lcfg.pipe_rx_buf = prx;
        lcfg.pipe_rx_buf_cap = sizeof(prx);
        lcfg.pipe_tx_buf = ptx;
        lcfg.pipe_tx_buf_cap = sizeof(ptx);
        lcfg.entries = lents;
        lcfg.entries_cap = 2U;
        odx_link_t lnk;
        if (odx_link_init(&lnk, &lcfg) == ODX_OK) { (void)odx_scope_send_via_link(&sc, &lnk, 50U, NULL, NULL); }
    }
}
#endif

#if ODX_MOD_PERSIST
typedef struct {
    uint8_t slots[2][256];
} fuzz_nv_t;

static odx_status_t fuzz_nv_read(void *ctx, uint8_t slot, uint32_t offset, uint8_t *dst, size_t len) {
    const fuzz_nv_t *nv = (const fuzz_nv_t *)ctx;
    if ((slot > 1U) || ((size_t)offset + len > sizeof(nv->slots[0]))) { return ODX_ERR_INVALID_ARG; }
    memcpy(dst, nv->slots[slot] + offset, len);
    return ODX_OK;
}

static odx_status_t fuzz_nv_ew(void *ctx, uint8_t slot, const uint8_t *src, size_t len) {
    fuzz_nv_t *nv = (fuzz_nv_t *)ctx;
    if ((slot > 1U) || (len > sizeof(nv->slots[0]))) { return ODX_ERR_INVALID_ARG; }
    memcpy(nv->slots[slot], src, len);
    return ODX_OK;
}

static void fuzz_repair_persist_slot(uint8_t *slot, size_t cap, uint32_t gen) {
    odx_le_write_u32(&slot[0], ODX_PERSIST_MAGIC);
    odx_le_write_u16(&slot[4], 1U);
    if (gen > 0U) { odx_le_write_u32(&slot[8], gen); }
    uint16_t max_plen = (uint16_t)(cap - ODX_PERSIST_HDR_SIZE - 4U);
    uint16_t plen = (uint16_t)(odx_le_read_u16(&slot[20]) % (max_plen + 1U));
    odx_le_write_u16(&slot[20], plen);
    uint32_t crc = odx_crc32c(slot, (size_t)ODX_PERSIST_HDR_SIZE + (size_t)plen);
    odx_le_write_u32(&slot[ODX_PERSIST_HDR_SIZE + plen], crc);
}

static void fuzz_persist(const uint8_t *data, size_t size) {
    fuzz_nv_t nv;
    memset(&nv, 0, sizeof(nv));
    size_t half = size / 2U;
    size_t c0 = (half > sizeof(nv.slots[0])) ? sizeof(nv.slots[0]) : half;
    size_t c1 = ((size - half) > sizeof(nv.slots[1])) ? sizeof(nv.slots[1]) : (size - half);
    memcpy(nv.slots[0], data, c0);
    memcpy(nv.slots[1], data + half, c1);

    if (size > 32U) {
        if ((data[0] & 1U) != 0U) {
            fuzz_repair_persist_slot(nv.slots[0], sizeof(nv.slots[0]), (data[1] & 0x0FU) + 1U);
        }
        if ((data[0] & 2U) != 0U) {
            fuzz_repair_persist_slot(nv.slots[1], sizeof(nv.slots[1]), (data[2] & 0x0FU) + 1U);
        }
    }

    bool bp = false;
    int32_t ip = 2;
    uint32_t up = 3U;
    int64_t i64p = 4;
    uint64_t u64p = 5ULL;
    float fp = 1.0F;
    double dp = 1.5;
    odx_link_entry_t entries[8];
    memset(entries, 0, sizeof(entries));
    const uint8_t types[8] = {ODX_VAL_BOOL, ODX_VAL_I32, ODX_VAL_U32, ODX_VAL_I64,
                              ODX_VAL_U64,  ODX_VAL_F32, ODX_VAL_F64, ODX_VAL_F32};
    void *ptrs[8] = {&bp, &ip, &up, &i64p, &u64p, &fp, &dp, NULL};
    for (uint16_t k = 0U; k < 8U; ++k) {
        entries[k].id = (uint16_t)(k + 1U);
        entries[k].kind = ODX_LINK_KIND_PARAM;
        entries[k].val_type = types[k];
        entries[k].flags = ODX_LINK_READ | ODX_LINK_WRITE;
        entries[k].bound_ptr = ((data[0] & 4U) != 0U && (k == 7U)) ? NULL : ptrs[k];
        entries[k].storage.type = types[k];
    }
    entries[5].flags |= ODX_LINK_LIMITS;
    entries[5].min_val.v.f32 = -10.0F;
    entries[5].max_val.v.f32 = 10.0F;

    odx_link_t link;
    memset(&link, 0, sizeof(link));
    link.cfg.entries = entries;
    link.entry_count = 8U;

    uint8_t scratch[256];
    const odx_persist_nv_io_t nvio = {fuzz_nv_read, fuzz_nv_ew, NULL};
    odx_persist_t p;
    odx_persist_cfg_t pcfg = {&nvio, &nv, scratch, sizeof(scratch), 256U};
    if (odx_persist_init(&p, &pcfg) == ODX_OK) {
        odx_persist_report_t rep;
        (void)odx_persist_load(&p, &link, &rep);
        (void)odx_persist_save(&p, &link);
    }
}
#endif

#if ODX_MOD_OTA
typedef struct {
    uint8_t flash[512];
    uint32_t hash_acc;
    uint8_t digest[32];
    bool sig_ok;
} fuzz_ota_ctx_t;

static void fuzz_hash_begin(void *ctx) {
    fuzz_ota_ctx_t *o = (fuzz_ota_ctx_t *)ctx;
    o->hash_acc = 0x811C9DC5U;
}

static void fuzz_hash_update(void *ctx, const uint8_t *d, size_t len) {
    fuzz_ota_ctx_t *o = (fuzz_ota_ctx_t *)ctx;
    for (size_t i = 0U; i < len; ++i) {
        o->hash_acc = (o->hash_acc ^ d[i]) * 16777619U;
    }
}

static void fuzz_hash_finish(void *ctx, uint8_t out_sha256[32]) {
    fuzz_ota_ctx_t *o = (fuzz_ota_ctx_t *)ctx;
    for (size_t i = 0U; i < 32U; ++i) {
        out_sha256[i] = (uint8_t)((o->hash_acc >> ((i & 3U) * 8U)) ^ (uint32_t)i);
        o->digest[i] = out_sha256[i];
    }
}

static odx_status_t fuzz_erase(void *ctx, uint32_t sz) {
    fuzz_ota_ctx_t *o = (fuzz_ota_ctx_t *)ctx;
    if (sz > sizeof(o->flash)) { return ODX_ERR_TOO_LARGE; }
    memset(o->flash, 0xFF, sz);
    return ODX_OK;
}

static odx_status_t fuzz_write(void *ctx, uint32_t off, const uint8_t *d, size_t l) {
    fuzz_ota_ctx_t *o = (fuzz_ota_ctx_t *)ctx;
    if (((size_t)off + l) > sizeof(o->flash)) { return ODX_ERR_TOO_LARGE; }
    memcpy(o->flash + off, d, l);
    return ODX_OK;
}

static void fuzz_abort(void *ctx) {
    fuzz_ota_ctx_t *o = (fuzz_ota_ctx_t *)ctx;
    memset(o->flash, 0xFF, sizeof(o->flash));
}

static bool fuzz_verify(void *ctx, uint32_t image_size, uint32_t image_crc32c, const uint8_t *sha256_or_null) {
    (void)image_crc32c;
    (void)sha256_or_null;
    const fuzz_ota_ctx_t *o = (const fuzz_ota_ctx_t *)ctx;
    return o->sig_ok && (image_size > 0U);
}

static void fuzz_ota(const uint8_t *data, size_t size) {
    fuzz_ota_ctx_t octx;
    memset(&octx, 0, sizeof(octx));
    octx.sig_ok = (data[0] & 2U) != 0U;

    const odx_ota_flash_io_t fio = {fuzz_erase, fuzz_write, fuzz_abort};
    odx_ota_cfg_t ocfg;
    memset(&ocfg, 0, sizeof(ocfg));
    ocfg.flash_io = &fio;
    ocfg.flash_ctx = &octx;
    ocfg.max_image_size = sizeof(octx.flash);
    ocfg.require_sbo_commit = (data[0] & 4U) != 0U;
    if ((data[0] & 8U) != 0U) {
        ocfg.verify_image = fuzz_verify;
        ocfg.hash_begin = fuzz_hash_begin;
        ocfg.hash_update = fuzz_hash_update;
        ocfg.hash_finish = fuzz_hash_finish;
        ocfg.crypto_ctx = &octx;
    }

    odx_ota_t ota;
    if (odx_ota_init(&ota, &ocfg) != ODX_OK) { return; }

    uint16_t step = (uint16_t)((data[0] & 31U) + 1U);
    uint32_t off = 0U;
    while (off < size) {
        uint16_t chunk = ((size - off) < step) ? (uint16_t)(size - off) : step;
        if (odx_ota_on_chunk(&ota, 1U, off, data + off, chunk) != ODX_OK) { break; }
        off += chunk;
    }
    uint32_t wcrc = ((data[0] & 16U) != 0U) ? odx_crc32c(data, off) : 0U;
    (void)odx_ota_on_commit(&ota, 1U, off, wcrc);
    (void)odx_ota_commit_cmd_handler(&ota, 0);
    odx_ota_on_abort(&ota, 1U, ODX_ERR_INCOMPLETE);
    (void)odx_ota_reset(&ota);

    /* Also exercise BUF_SINGLE Link ingress path into bound OTA receiver */
    uint8_t prx[1024], ptx[1024], wire[512];
    odx_link_entry_t lents[4];
    odx_pipe_io_t pio = {fuzz_link_pipe_tx, fuzz_link_tick, NULL};
    odx_link_cfg_t lcfg;
    odx_link_cfg_init(&lcfg, 1U, 0x3001U);
    lcfg.pipe_io = &pio;
    lcfg.pipe_rx_buf = prx;
    lcfg.pipe_rx_buf_cap = sizeof(prx);
    lcfg.pipe_tx_buf = ptx;
    lcfg.pipe_tx_buf_cap = sizeof(ptx);
    lcfg.entries = lents;
    lcfg.entries_cap = 4U;
    odx_link_t lnk;
    if ((odx_link_init(&lnk, &lcfg) == ODX_OK) && (odx_ota_bind_link(&ota, &lnk, 70U, "ota") == ODX_OK)) {
        uint16_t flen = (size > 384U) ? 384U : (uint16_t)size;
        odx_hdr_t h = {ODX_FRAME_MAGIC, ODX_PROTO_VERSION, ODX_MSG_BUF_SINGLE, 2U, 0U, 1U, 1U, 10U, 70U, flen};
        uint16_t wlen = 0U;
        if (odx_frame_encode(ODX_CHANNEL_PIPE, ODX_MAX_FRAME_SIZE, &h, data, wire, (uint16_t)sizeof(wire), &wlen,
                             NULL) == ODX_OK) {
            (void)odx_link_feed_bytes(&lnk, wire, wlen);
            (void)odx_link_poll(&lnk, 200U);
        }
    }
}
#endif

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if ((data == NULL) || (size < 4U)) { return 0; }
#if ODX_MOD_SCOPE
    fuzz_scope(data, size);
#endif
#if ODX_MOD_PERSIST
    fuzz_persist(data, size);
#endif
#if ODX_MOD_OTA
    fuzz_ota(data, size);
#endif
    return 0;
}
