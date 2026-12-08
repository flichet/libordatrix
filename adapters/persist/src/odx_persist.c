/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_persist.h"

#include <string.h>

#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"

#define ODX_PERSIST_REC_HDR_SIZE 4U
#define ODX_PERSIST_CRC_SIZE 4U

typedef struct {
    uint32_t generation;
    uint64_t catalog_hash;
    uint16_t entry_count;
    uint16_t payload_len;
} odx_persist_hdr_t;

static uint8_t odx_persist_val_size(uint8_t val_type) {
    switch (val_type) {
    case (uint8_t)ODX_VAL_BOOL:
        return 1U;
    case (uint8_t)ODX_VAL_I32:
    case (uint8_t)ODX_VAL_U32:
    case (uint8_t)ODX_VAL_F32:
        return 4U;
    case (uint8_t)ODX_VAL_I64:
    case (uint8_t)ODX_VAL_U64:
    case (uint8_t)ODX_VAL_F64:
        return 8U;
    default:
        return 0U;
    }
}

static uint32_t odx_persist_crc32c(const odx_persist_t *p, const uint8_t *data, size_t len) {
    if (p->cfg.nv_io->crc != NULL) { return p->cfg.nv_io->crc(ODX_CRC32C, data, len); }
    return odx_crc32c(data, len);
}

static bool odx_persist_validate_records(const uint8_t *buf, uint16_t entry_count, uint16_t pay_len) {
    uint16_t off = 0U;
    for (uint16_t i = 0U; i < entry_count; ++i) {
        if ((uint16_t)(pay_len - off) < ODX_PERSIST_REC_HDR_SIZE) { return false; }
        uint16_t pid = odx_le_read_u16(buf + off);
        uint8_t vtype = buf[off + 2U];
        uint8_t vlen = buf[off + 3U];
        uint8_t exp = odx_persist_val_size(vtype);
        if ((exp == 0U) || (vlen != exp) || ((uint16_t)(pay_len - off - ODX_PERSIST_REC_HDR_SIZE) < vlen)) {
            return false;
        }
        uint16_t prev_off = 0U;
        for (uint16_t j = 0U; j < i; ++j) {
            if (odx_le_read_u16(buf + prev_off) == pid) { return false; }
            prev_off = (uint16_t)(prev_off + ODX_PERSIST_REC_HDR_SIZE + buf[prev_off + 3U]);
        }
        off = (uint16_t)(off + ODX_PERSIST_REC_HDR_SIZE + vlen);
    }
    return off == pay_len;
}

static bool odx_persist_validate_slot(const odx_persist_t *p, uint8_t slot, odx_persist_hdr_t *out_hdr) {
    uint8_t *buf = p->cfg.scratch_buf;
    if (p->cfg.nv_io->read(p->cfg.nv_ctx, slot, 0U, buf, ODX_PERSIST_HDR_SIZE) != ODX_OK) { return false; }
    if ((odx_le_read_u32(&buf[0]) != ODX_PERSIST_MAGIC) || (odx_le_read_u16(&buf[4]) != 1U)) { return false; }
    uint16_t cnt = odx_le_read_u16(&buf[6]);
    uint32_t gen = odx_le_read_u32(&buf[8]);
    uint64_t chash = odx_le_read_u64(&buf[12]);
    uint16_t plen = odx_le_read_u16(&buf[20]);
    size_t total = (size_t)ODX_PERSIST_HDR_SIZE + (size_t)plen + (size_t)ODX_PERSIST_CRC_SIZE;
    if ((gen == 0U) || (total > p->eff_slot_cap)) { return false; }
    if (p->cfg.nv_io->read(p->cfg.nv_ctx, slot, ODX_PERSIST_HDR_SIZE, buf + ODX_PERSIST_HDR_SIZE,
                           (size_t)plen + (size_t)ODX_PERSIST_CRC_SIZE) != ODX_OK) {
        return false;
    }
    uint32_t expected_crc = odx_persist_crc32c(p, buf, (size_t)ODX_PERSIST_HDR_SIZE + (size_t)plen);
    uint32_t stored_crc = odx_le_read_u32(buf + ODX_PERSIST_HDR_SIZE + plen);
    if ((expected_crc != stored_crc) || !odx_persist_validate_records(buf + ODX_PERSIST_HDR_SIZE, cnt, plen)) {
        return false;
    }
    out_hdr->generation = gen;
    out_hdr->catalog_hash = chash;
    out_hdr->entry_count = cnt;
    out_hdr->payload_len = plen;
    return true;
}

static bool odx_persist_decode_float(uint8_t val_type, const uint8_t *raw, odx_link_val_t *out_val) {
    if (val_type == (uint8_t)ODX_VAL_F32) {
        uint32_t bits = odx_le_read_u32(raw);
        memcpy(&out_val->v.f32, &bits, sizeof(out_val->v.f32));
        return odx_is_finite_f32(out_val->v.f32);
    }
    uint64_t bits = odx_le_read_u64(raw);
    memcpy(&out_val->v.f64, &bits, sizeof(out_val->v.f64));
    return odx_is_finite_f64(out_val->v.f64);
}

static bool odx_persist_decode_scalar(uint8_t val_type, const uint8_t *raw, odx_link_val_t *out_val) {
    memset(out_val, 0, sizeof(*out_val));
    out_val->type = val_type;
    switch (val_type) {
    case (uint8_t)ODX_VAL_BOOL:
        if (raw[0] > 1U) { return false; }
        out_val->v.b = (raw[0] == 1U);
        return true;
    case (uint8_t)ODX_VAL_I32:
        out_val->v.i32 = odx_le_read_i32(raw);
        return true;
    case (uint8_t)ODX_VAL_U32:
        out_val->v.u32 = odx_le_read_u32(raw);
        return true;
    case (uint8_t)ODX_VAL_I64:
        out_val->v.i64 = (int64_t)odx_le_read_u64(raw);
        return true;
    case (uint8_t)ODX_VAL_U64:
        out_val->v.u64 = odx_le_read_u64(raw);
        return true;
    default:
        return odx_persist_decode_float(val_type, raw, out_val);
    }
}

static bool odx_persist_decode_and_apply(odx_link_entry_t *e, const uint8_t *raw, odx_link_val_t *out_val) {
    if (!odx_persist_decode_scalar(e->val_type, raw, out_val)) { return false; }
    if (odx_link_entry_check_limits(e, out_val) != ODX_OK) { return false; }
    return odx_link_entry_write_val(e, out_val) == ODX_OK;
}

static odx_link_entry_t *odx_persist_find_param_mut(odx_link_t *link, uint16_t pid) {
    for (uint16_t i = 0U; i < link->entry_count; ++i) {
        odx_link_entry_t *e = &link->cfg.entries[i];
        if ((e->id == pid) && (e->kind == (uint8_t)ODX_LINK_KIND_PARAM)) { return e; }
    }
    return NULL;
}

static void odx_persist_encode_scalar(const odx_link_val_t *val, uint8_t *dst) {
    switch (val->type) {
    case (uint8_t)ODX_VAL_BOOL:
        dst[0] = val->v.b ? 1U : 0U;
        break;
    case (uint8_t)ODX_VAL_I32:
        odx_le_write_i32(dst, val->v.i32);
        break;
    case (uint8_t)ODX_VAL_U32:
        odx_le_write_u32(dst, val->v.u32);
        break;
    case (uint8_t)ODX_VAL_F32: {
        uint32_t bits = 0U;
        memcpy(&bits, &val->v.f32, sizeof(bits));
        odx_le_write_u32(dst, bits);
        break;
    }
    case (uint8_t)ODX_VAL_I64:
        odx_le_write_i64(dst, val->v.i64);
        break;
    case (uint8_t)ODX_VAL_U64:
        odx_le_write_u64(dst, val->v.u64);
        break;
    default: {
        uint64_t bits = 0ULL;
        memcpy(&bits, &val->v.f64, sizeof(bits));
        odx_le_write_u64(dst, bits);
        break;
    }
    }
}

static bool odx_persist_cfg_valid(const odx_persist_cfg_t *cfg) {
    return (cfg != NULL) && (cfg->nv_io != NULL) && (cfg->nv_io->read != NULL) && (cfg->nv_io->erase_write != NULL) &&
           (cfg->scratch_buf != NULL) && (cfg->scratch_cap >= ODX_PERSIST_MIN_SCRATCH);
}

odx_status_t odx_persist_init(odx_persist_t *persist, const odx_persist_cfg_t *cfg) {
    if ((persist == NULL) || !odx_persist_cfg_valid(cfg)) { return ODX_ERR_INVALID_ARG; }
    size_t eff_slot = (cfg->slot_cap == 0U) ? cfg->scratch_cap : cfg->slot_cap;
    if ((eff_slot < ODX_PERSIST_MIN_SCRATCH) || (eff_slot > cfg->scratch_cap)) { return ODX_ERR_INVALID_ARG; }
    if (eff_slot > ODX_PERSIST_MAX_SLOT_SIZE) { eff_slot = ODX_PERSIST_MAX_SLOT_SIZE; }
    memset(persist, 0, sizeof(*persist));
    persist->cfg = *cfg;
    persist->eff_slot_cap = eff_slot;
    persist->initialized = true;
    return ODX_OK;
}

static void odx_persist_pick_target_slot(const odx_persist_t *persist, uint8_t *out_slot, uint32_t *out_next_gen) {
    odx_persist_hdr_t h0, h1;
    bool v0 = odx_persist_validate_slot(persist, 0U, &h0);
    bool v1 = odx_persist_validate_slot(persist, 1U, &h1);
    uint8_t target_slot = 0U;
    uint32_t max_gen = 0U;
    if (v0 && v1) {
        bool h0_newer = ((int32_t)(h0.generation - h1.generation) >= 0);
        target_slot = h0_newer ? 1U : 0U;
        max_gen = h0_newer ? h0.generation : h1.generation;
    } else if (v0 || v1) {
        target_slot = v0 ? 1U : 0U;
        max_gen = v0 ? h0.generation : h1.generation;
    }
    uint32_t next_gen = max_gen + 1U;
    *out_slot = target_slot;
    *out_next_gen = (next_gen == 0U) ? 1U : next_gen;
}

static bool odx_persist_has_dup_param(const odx_link_t *link, uint16_t idx, uint16_t id) {
    for (uint16_t j = 0U; j < idx; ++j) {
        const odx_link_entry_t *prev = &link->cfg.entries[j];
        if ((prev->kind == (uint8_t)ODX_LINK_KIND_PARAM) && ((prev->flags & ODX_LINK_WRITE) != 0U) &&
            (prev->id == id)) {
            return true;
        }
    }
    return false;
}

static odx_status_t odx_persist_read_checked_param(const odx_link_entry_t *e, odx_link_val_t *out_val) {
    odx_status_t vst = odx_link_entry_read_val(e, out_val);
    if (vst != ODX_OK) { return vst; }
    odx_status_t lst = odx_link_entry_check_limits(e, out_val);
    if (lst != ODX_OK) { return (lst == ODX_ERR_REJECTED) ? ODX_ERR_OUT_OF_RANGE : lst; }
    return ODX_OK;
}

static odx_status_t odx_persist_encode_entry(const odx_persist_t *persist, const odx_link_t *link, uint16_t idx,
                                             uint8_t *buf, size_t *pay_off, uint16_t *ecnt) {
    const odx_link_entry_t *e = &link->cfg.entries[idx];
    if ((e->kind != (uint8_t)ODX_LINK_KIND_PARAM) || ((e->flags & ODX_LINK_WRITE) == 0U)) { return ODX_OK; }
    if (odx_persist_has_dup_param(link, idx, e->id)) { return ODX_ERR_INVALID_ARG; }
    uint8_t vsz = odx_persist_val_size(e->val_type);
    if (vsz == 0U) { return ODX_OK; }
    odx_link_val_t cur_val;
    odx_status_t vst = odx_persist_read_checked_param(e, &cur_val);
    if (vst != ODX_OK) { return vst; }
    size_t need = (size_t)ODX_PERSIST_REC_HDR_SIZE + (size_t)vsz;
    if ((((*pay_off - ODX_PERSIST_HDR_SIZE) + need) > 0xFFFFU) ||
        ((*pay_off + need + ODX_PERSIST_CRC_SIZE) > persist->eff_slot_cap)) {
        return ODX_ERR_TOO_LARGE;
    }
    odx_le_write_u16(buf + *pay_off, e->id);
    buf[*pay_off + 2U] = e->val_type;
    buf[*pay_off + 3U] = vsz;
    odx_persist_encode_scalar(&cur_val, buf + *pay_off + ODX_PERSIST_REC_HDR_SIZE);
    *pay_off += need;
    (*ecnt)++;
    return ODX_OK;
}

odx_status_t odx_persist_save(odx_persist_t *persist, const odx_link_t *link) {
    if ((persist == NULL) || !persist->initialized || (link == NULL)) { return ODX_ERR_INVALID_ARG; }
    uint8_t target_slot = 0U;
    uint32_t next_gen = 0U;
    odx_persist_pick_target_slot(persist, &target_slot, &next_gen);

    uint8_t *buf = persist->cfg.scratch_buf;
    size_t pay_off = ODX_PERSIST_HDR_SIZE;
    uint16_t ecnt = 0U;
    for (uint16_t i = 0U; i < link->entry_count; ++i) {
        odx_status_t est = odx_persist_encode_entry(persist, link, i, buf, &pay_off, &ecnt);
        if (est != ODX_OK) { return est; }
    }
    uint16_t pay_len = (uint16_t)(pay_off - ODX_PERSIST_HDR_SIZE);
    odx_le_write_u32(&buf[0], ODX_PERSIST_MAGIC);
    odx_le_write_u16(&buf[4], 1U);
    odx_le_write_u16(&buf[6], ecnt);
    odx_le_write_u32(&buf[8], next_gen);
    odx_le_write_u64(&buf[12], odx_link_catalog_hash(link));
    odx_le_write_u16(&buf[20], pay_len);
    odx_le_write_u16(&buf[22], 0U);
    uint32_t crc = odx_persist_crc32c(persist, buf, pay_off);
    odx_le_write_u32(buf + pay_off, crc);

    size_t total = pay_off + ODX_PERSIST_CRC_SIZE;
    odx_status_t st = persist->cfg.nv_io->erase_write(persist->cfg.nv_ctx, target_slot, buf, total);
    if (st != ODX_OK) { return st; }
    odx_persist_hdr_t chk;
    if (!odx_persist_validate_slot(persist, target_slot, &chk) || (chk.generation != next_gen)) {
        return ODX_ERR_BAD_CRC;
    }
    persist->last_generation = next_gen;
    persist->last_slot = target_slot;
    return ODX_OK;
}

static bool odx_persist_pick_load_slot(const odx_persist_t *persist, odx_persist_hdr_t *out_hdr, uint8_t *out_slot) {
    odx_persist_hdr_t h0, h1;
    bool v0 = odx_persist_validate_slot(persist, 0U, &h0);
    bool v1 = odx_persist_validate_slot(persist, 1U, &h1);
    if (!v0 && !v1) { return false; }
    uint8_t win = (v0 && v1) ? (((int32_t)(h0.generation - h1.generation) >= 0) ? (uint8_t)0U : (uint8_t)1U)
                             : (v0 ? (uint8_t)0U : (uint8_t)1U);
    *out_slot = win;
    return odx_persist_validate_slot(persist, win, out_hdr);
}

static void odx_persist_restore_entry(odx_link_t *link, const uint8_t *rec, uint16_t *restored, uint16_t *skipped) {
    uint16_t pid = odx_le_read_u16(rec);
    uint8_t vtype = rec[2U];
    odx_link_entry_t *e = odx_persist_find_param_mut(link, pid);
    odx_link_val_t applied_val;
    if ((e != NULL) && ((e->flags & ODX_LINK_WRITE) != 0U) && (e->val_type == vtype) &&
        odx_persist_decode_and_apply(e, rec + ODX_PERSIST_REC_HDR_SIZE, &applied_val)) {
        if ((link->cfg.callbacks != NULL) && (link->cfg.callbacks->on_param_changed != NULL)) {
            link->cfg.callbacks->on_param_changed(link->cfg.app_ctx, e->id, &applied_val);
        }
        (*restored)++;
    } else {
        (*skipped)++;
    }
}

odx_status_t odx_persist_load(odx_persist_t *persist, odx_link_t *link, odx_persist_report_t *out_report) {
    if ((persist == NULL) || !persist->initialized || (link == NULL)) { return ODX_ERR_INVALID_ARG; }
    odx_persist_hdr_t wh;
    uint8_t win = 0U;
    if (!odx_persist_pick_load_slot(persist, &wh, &win)) { return ODX_ERR_NOT_FOUND; }

    const uint8_t *pay = persist->cfg.scratch_buf + ODX_PERSIST_HDR_SIZE;
    uint16_t off = 0U;
    uint16_t restored = 0U;
    uint16_t skipped = 0U;
    for (uint16_t i = 0U; i < wh.entry_count; ++i) {
        odx_persist_restore_entry(link, pay + off, &restored, &skipped);
        off = (uint16_t)(off + ODX_PERSIST_REC_HDR_SIZE + pay[off + 3U]);
    }
    persist->last_generation = wh.generation;
    persist->last_slot = win;
    if (out_report != NULL) {
        out_report->active_slot = win;
        out_report->generation = wh.generation;
        out_report->catalog_hash = wh.catalog_hash;
        out_report->restored_count = restored;
        out_report->skipped_count = skipped;
    }
    return ODX_OK;
}

odx_status_t odx_persist_cmd_handler(void *user_ctx, int64_t arg) {
    odx_persist_cmd_binding_t *b = (odx_persist_cmd_binding_t *)user_ctx;
    if ((b == NULL) || (b->persist == NULL) || (b->link == NULL)) { return ODX_ERR_INVALID_ARG; }
    return (arg == 0) ? odx_persist_save(b->persist, b->link) : odx_persist_load(b->persist, b->link, NULL);
}

odx_status_t odx_persist_bind(odx_persist_cmd_binding_t *binding, odx_persist_t *persist, odx_link_t *link,
                              const char *name, odx_mode_flags_t flags) {
    if ((binding == NULL) || (persist == NULL) || !persist->initialized || (link == NULL) || (name == NULL)) {
        return ODX_ERR_INVALID_ARG;
    }
    binding->persist = persist;
    binding->link = link;
    return odx_cmd(link, name, odx_persist_cmd_handler, binding, flags);
}
