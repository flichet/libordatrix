/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_scope.h"

#include <string.h>

#include "ordatrix/odx_endian.h"
#include "ordatrix/odx_link_opts.h"

static uint8_t odx_scope_val_size(odx_val_type_t type) {
    switch (type) {
    case ODX_VAL_BOOL:
        return 1U;
    case ODX_VAL_I32:
    case ODX_VAL_U32:
    case ODX_VAL_F32:
        return 4U;
    case ODX_VAL_I64:
    case ODX_VAL_U64:
    case ODX_VAL_F64:
        return 8U;
    default:
        return 0U;
    }
}

static bool odx_scope_eval_sample_f64(const odx_scope_channel_t *ch, double *out_val) {
    *out_val = 0.0;
    if (ch->type == ODX_VAL_BOOL) {
        uint8_t b = 0U;
        memcpy(&b, ch->var_ptr, 1U);
        *out_val = (b != 0U) ? 1.0 : 0.0;
        return true;
    }
    if (ch->type == ODX_VAL_I32) {
        int32_t v = 0;
        memcpy(&v, ch->var_ptr, 4U);
        *out_val = (double)v;
        return true;
    }
    if (ch->type == ODX_VAL_U32) {
        uint32_t v = 0U;
        memcpy(&v, ch->var_ptr, 4U);
        *out_val = (double)v;
        return true;
    }
    if (ch->type == ODX_VAL_I64) {
        int64_t v = 0;
        memcpy(&v, ch->var_ptr, 8U);
        *out_val = (double)v;
        return true;
    }
    if (ch->type == ODX_VAL_U64) {
        uint64_t v = 0ULL;
        memcpy(&v, ch->var_ptr, 8U);
        *out_val = (double)v;
        return true;
    }
    if (ch->type == ODX_VAL_F32) {
        float v = 0.0F;
        memcpy(&v, ch->var_ptr, 4U);
        *out_val = (double)v;
        return odx_is_finite_f64(*out_val);
    }
    double v = 0.0;
    memcpy(&v, ch->var_ptr, 8U);
    *out_val = v;
    return odx_is_finite_f64(*out_val);
}

static void odx_scope_write_ch_le(const odx_scope_channel_t *ch, uint8_t *dst) {
    if (ch->byte_size == 1U) {
        uint8_t b = 0U;
        memcpy(&b, ch->var_ptr, 1U);
        dst[0] = (b != 0U) ? 1U : 0U;
    } else if (ch->byte_size == 4U) {
        uint32_t u = 0U;
        memcpy(&u, ch->var_ptr, 4U);
        odx_le_write_u32(dst, u);
    } else {
        uint64_t u = 0ULL;
        memcpy(&u, ch->var_ptr, 8U);
        odx_le_write_u64(dst, u);
    }
}

odx_status_t odx_scope_init(odx_scope_t *scope, const odx_scope_cfg_t *cfg) {
    if ((scope == NULL) || (cfg == NULL) || (cfg->sample_buf == NULL) || (cfg->sample_depth < 2U) ||
        ((size_t)cfg->sample_depth > (cfg->sample_buf_cap / (size_t)ODX_SCOPE_TS_SIZE)) ||
        (cfg->sample_depth > ((ODX_MAX_BLOB_SIZE - ODX_SCOPE_HDR_SIZE) / ODX_SCOPE_TS_SIZE))) {
        return ODX_ERR_INVALID_ARG;
    }
    memset(scope, 0, sizeof(*scope));
    scope->cfg = *cfg;
    scope->row_stride = ODX_SCOPE_TS_SIZE;
    scope->state = ODX_SCOPE_STATE_IDLE;
    scope->initialized = true;
    return ODX_OK;
}

static void odx_scope_reset_capture_state(odx_scope_t *scope) {
    scope->write_idx = 0U;
    scope->valid_rows = 0U;
    scope->post_remaining = 0U;
    scope->pre_trig_index = 0U;
    scope->decim_counter = 0U;
    scope->prev_trig_val = 0.0;
    scope->has_prev = false;
}

static odx_status_t odx_scope_check_channel_room(const odx_scope_t *scope, uint16_t channel_id, uint32_t next_stride) {
    for (uint8_t i = 0U; i < scope->channel_count; ++i) {
        if (scope->channels[i].channel_id == channel_id) { return ODX_ERR_INVALID_ARG; }
    }
    if ((size_t)scope->cfg.sample_depth > (scope->cfg.sample_buf_cap / (size_t)next_stride)) {
        return ODX_ERR_BUFFER_TOO_SMALL;
    }
    uint32_t meta = ODX_SCOPE_HDR_SIZE + (((uint32_t)scope->channel_count + 1U) * ODX_SCOPE_CH_DESC_SIZE);
    if (scope->cfg.sample_depth > ((ODX_MAX_BLOB_SIZE - meta) / next_stride)) { return ODX_ERR_TOO_LARGE; }
    return ODX_OK;
}

odx_status_t odx_scope_add_channel(odx_scope_t *scope, uint16_t channel_id, odx_val_type_t type, const void *var_ptr) {
    if ((scope == NULL) || !scope->initialized || (var_ptr == NULL) ||
        ((scope->state != ODX_SCOPE_STATE_IDLE) && (scope->state != ODX_SCOPE_STATE_CAPTURED))) {
        return ODX_ERR_INVALID_ARG;
    }
    if (scope->channel_count >= ODX_SCOPE_MAX_CHANNELS) { return ODX_ERR_BUFFER_TOO_SMALL; }
    uint8_t sz = odx_scope_val_size(type);
    if (sz == 0U) { return ODX_ERR_INVALID_ARG; }
    uint32_t next_stride = scope->row_stride + (uint32_t)sz;
    odx_status_t rst = odx_scope_check_channel_room(scope, channel_id, next_stride);
    if (rst != ODX_OK) { return rst; }
    if (scope->state == ODX_SCOPE_STATE_CAPTURED) {
        scope->state = ODX_SCOPE_STATE_IDLE;
        odx_scope_reset_capture_state(scope);
    }
    odx_scope_channel_t *ch = &scope->channels[scope->channel_count];
    ch->var_ptr = var_ptr;
    ch->type = type;
    ch->channel_id = channel_id;
    ch->byte_size = sz;
    ch->row_offset = (uint8_t)scope->row_stride;
    scope->row_stride = next_stride;
    scope->channel_count++;
    return ODX_OK;
}

static bool odx_scope_trig_valid(const odx_scope_t *scope, const odx_scope_trig_cfg_t *trig) {
    if (trig->mode == ODX_SCOPE_TRIG_MANUAL) { return true; }
    if ((trig->mode > ODX_SCOPE_TRIG_WINDOW_OUT) || (trig->channel_idx >= scope->channel_count) ||
        !odx_is_finite_f64(trig->thresh_a)) {
        return false;
    }
    if ((trig->mode == ODX_SCOPE_TRIG_WINDOW_OUT) &&
        (!odx_is_finite_f64(trig->thresh_b) || (trig->thresh_a > trig->thresh_b))) {
        return false;
    }
    return true;
}

odx_status_t odx_scope_arm(odx_scope_t *scope, const odx_scope_trig_cfg_t *trig) {
    if ((scope == NULL) || !scope->initialized || (trig == NULL) || (scope->channel_count == 0U) ||
        (trig->decimation == 0U) || (trig->pre_trigger_samples >= scope->cfg.sample_depth) ||
        !odx_scope_trig_valid(scope, trig)) {
        return ODX_ERR_INVALID_ARG;
    }
    scope->trig = *trig;
    odx_scope_reset_capture_state(scope);
    scope->state = (trig->pre_trigger_samples == 0U) ? ODX_SCOPE_STATE_ARMED_READY : ODX_SCOPE_STATE_ARMED_FILL_PRE;
    return ODX_OK;
}

odx_status_t odx_scope_force_trigger(odx_scope_t *scope) {
    if ((scope == NULL) || !scope->initialized) { return ODX_ERR_INVALID_ARG; }
    if ((scope->state != ODX_SCOPE_STATE_ARMED_FILL_PRE) && (scope->state != ODX_SCOPE_STATE_ARMED_READY)) {
        return ODX_ERR_BLOB_STATE;
    }
    uint32_t pre =
        (scope->valid_rows < scope->trig.pre_trigger_samples) ? scope->valid_rows : scope->trig.pre_trigger_samples;
    scope->pre_trig_index = pre;
    scope->post_remaining = scope->cfg.sample_depth - pre;
    scope->state = (scope->post_remaining == 0U) ? ODX_SCOPE_STATE_CAPTURED : ODX_SCOPE_STATE_POST_TRIGGER;
    return ODX_OK;
}

static bool odx_scope_check_trigger(const odx_scope_t *scope, double curr, bool curr_ok) {
    if (!curr_ok) { return false; }
    switch (scope->trig.mode) {
    case ODX_SCOPE_TRIG_RISING:
        return scope->has_prev && (scope->prev_trig_val < scope->trig.thresh_a) && (curr >= scope->trig.thresh_a);
    case ODX_SCOPE_TRIG_FALLING:
        return scope->has_prev && (scope->prev_trig_val > scope->trig.thresh_a) && (curr <= scope->trig.thresh_a);
    default:
        return (curr < scope->trig.thresh_a) || (curr > scope->trig.thresh_b);
    }
}

static void odx_scope_record_row(odx_scope_t *scope, uint32_t timestamp) {
    uint8_t *row = scope->cfg.sample_buf + ((size_t)scope->write_idx * (size_t)scope->row_stride);
    odx_le_write_u32(row, timestamp);
    for (uint8_t c = 0U; c < scope->channel_count; ++c) {
        const odx_scope_channel_t *ch = &scope->channels[c];
        odx_scope_write_ch_le(ch, row + ch->row_offset);
    }
    scope->write_idx = (scope->write_idx + 1U) % scope->cfg.sample_depth;
    if (scope->valid_rows < scope->cfg.sample_depth) { scope->valid_rows++; }
}

static void odx_scope_step_armed(odx_scope_t *scope) {
    double curr = 0.0;
    bool curr_ok = false;
    if ((scope->trig.mode != ODX_SCOPE_TRIG_MANUAL) && (scope->trig.channel_idx < scope->channel_count)) {
        curr_ok = odx_scope_eval_sample_f64(&scope->channels[scope->trig.channel_idx], &curr);
    }
    if (scope->state == ODX_SCOPE_STATE_ARMED_FILL_PRE) {
        if (curr_ok) {
            scope->prev_trig_val = curr;
            scope->has_prev = true;
        }
        if (scope->valid_rows >= scope->trig.pre_trigger_samples) { scope->state = ODX_SCOPE_STATE_ARMED_READY; }
        return;
    }
    if (odx_scope_check_trigger(scope, curr, curr_ok)) {
        scope->pre_trig_index = scope->trig.pre_trigger_samples;
        scope->post_remaining = scope->cfg.sample_depth - 1U - scope->trig.pre_trigger_samples;
        scope->state = (scope->post_remaining == 0U) ? ODX_SCOPE_STATE_CAPTURED : ODX_SCOPE_STATE_POST_TRIGGER;
    }
    if (curr_ok) {
        scope->prev_trig_val = curr;
        scope->has_prev = true;
    }
}

odx_status_t odx_scope_tick(odx_scope_t *scope, uint32_t timestamp) {
    if ((scope == NULL) || !scope->initialized) { return ODX_ERR_INVALID_ARG; }
    if ((scope->state == ODX_SCOPE_STATE_IDLE) || (scope->state == ODX_SCOPE_STATE_CAPTURED)) { return ODX_OK; }
    uint32_t dec_now = scope->decim_counter;
    scope->decim_counter++;
    if (scope->decim_counter >= scope->trig.decimation) { scope->decim_counter = 0U; }
    if (dec_now != 0U) { return ODX_OK; }

    odx_scope_record_row(scope, timestamp);
    if (scope->state == ODX_SCOPE_STATE_POST_TRIGGER) {
        if (scope->post_remaining > 0U) { scope->post_remaining--; }
        if (scope->post_remaining == 0U) { scope->state = ODX_SCOPE_STATE_CAPTURED; }
        return ODX_OK;
    }
    odx_scope_step_armed(scope);
    return ODX_OK;
}

uint32_t odx_scope_export_size(const odx_scope_t *scope) {
    if ((scope == NULL) || !scope->initialized || (scope->state != ODX_SCOPE_STATE_CAPTURED)) { return 0U; }
    uint32_t meta = ODX_SCOPE_HDR_SIZE + ((uint32_t)scope->channel_count * ODX_SCOPE_CH_DESC_SIZE);
    return meta + (scope->valid_rows * scope->row_stride);
}

static uint32_t odx_scope_copy_hdr_chunk(const odx_scope_t *scope, uint32_t offset, uint32_t want, uint8_t *dst) {
    uint8_t hdr[ODX_SCOPE_HDR_SIZE];
    odx_le_write_u32(&hdr[0], ODX_SCOPE_MAGIC);
    odx_le_write_u16(&hdr[4], 1U);
    odx_le_write_u16(&hdr[6], scope->channel_count);
    odx_le_write_u32(&hdr[8], scope->valid_rows);
    odx_le_write_u32(&hdr[12], scope->pre_trig_index);
    odx_le_write_u32(&hdr[16], scope->trig.decimation);
    odx_le_write_u32(&hdr[20], scope->row_stride);
    uint32_t take = ODX_SCOPE_HDR_SIZE - offset;
    if (take > want) { take = want; }
    memcpy(dst, hdr + offset, take);
    return take;
}

static void odx_scope_copy_desc_chunk(const odx_scope_t *scope, uint32_t offset, uint32_t want, uint32_t desc_end,
                                      uint8_t *dst, uint32_t *copied) {
    while ((*copied < want) && ((offset + *copied) < desc_end)) {
        uint32_t pos = (offset + *copied) - ODX_SCOPE_HDR_SIZE;
        uint32_t ch_idx = pos / ODX_SCOPE_CH_DESC_SIZE;
        uint32_t in_d = pos % ODX_SCOPE_CH_DESC_SIZE;
        uint8_t desc[ODX_SCOPE_CH_DESC_SIZE];
        const odx_scope_channel_t *ch = &scope->channels[ch_idx];
        odx_le_write_u16(&desc[0], ch->channel_id);
        desc[2] = (uint8_t)ch->type;
        desc[3] = ch->row_offset;
        uint32_t take = ODX_SCOPE_CH_DESC_SIZE - in_d;
        if (take > (want - *copied)) { take = want - *copied; }
        memcpy(dst + *copied, desc + in_d, take);
        *copied += take;
    }
}

static uint32_t odx_scope_copy_rows_chunk(const odx_scope_t *scope, uint32_t offset, uint32_t want, uint32_t desc_end,
                                          uint32_t copied, uint8_t *dst) {
    uint32_t oldest_row = (scope->write_idx + scope->cfg.sample_depth - scope->valid_rows) % scope->cfg.sample_depth;
    while (copied < want) {
        uint32_t rel = (offset + copied) - desc_end;
        uint32_t row_num = rel / scope->row_stride;
        uint32_t in_row = rel % scope->row_stride;
        uint32_t phys = (oldest_row + row_num) % scope->cfg.sample_depth;
        uint32_t take = scope->row_stride - in_row;
        if (take > (want - copied)) { take = want - copied; }
        const uint8_t *src_p = scope->cfg.sample_buf + ((size_t)phys * (size_t)scope->row_stride) + in_row;
        memcpy(dst + copied, src_p, take);
        copied += take;
    }
    return copied;
}

int32_t odx_scope_read_chunk(void *user_ctx, uint32_t offset, uint8_t *dst, uint16_t len) {
    const odx_scope_t *scope = (const odx_scope_t *)user_ctx;
    if ((scope == NULL) || !scope->initialized || (scope->state != ODX_SCOPE_STATE_CAPTURED) || (dst == NULL)) {
        return (int32_t)ODX_ERR_INVALID_ARG;
    }
    uint32_t desc_end = ODX_SCOPE_HDR_SIZE + ((uint32_t)scope->channel_count * ODX_SCOPE_CH_DESC_SIZE);
    uint32_t total = desc_end + (scope->valid_rows * scope->row_stride);
    if ((len == 0U) || (offset >= total)) { return 0; }
    uint32_t want = ((uint32_t)len > (total - offset)) ? (total - offset) : (uint32_t)len;
    uint32_t copied = (offset < ODX_SCOPE_HDR_SIZE) ? odx_scope_copy_hdr_chunk(scope, offset, want, dst) : 0U;
    odx_scope_copy_desc_chunk(scope, offset, want, desc_end, dst, &copied);
    copied = odx_scope_copy_rows_chunk(scope, offset, want, desc_end, copied, dst);
    return (int32_t)copied;
}

odx_status_t odx_scope_send_via_link(odx_scope_t *scope, odx_link_t *link, uint16_t target_id,
                                     odx_cmd_done_fn_t on_done, void *user_ctx) {
    if ((scope == NULL) || (link == NULL) || (scope->state != ODX_SCOPE_STATE_CAPTURED)) { return ODX_ERR_INVALID_ARG; }
    uint32_t total = odx_scope_export_size(scope);
    return odx_send_buf_reader(link, target_id, total, odx_scope_read_chunk, scope, ODX_QOS_BULK, on_done, user_ctx);
}

odx_status_t odx_scope_send(odx_scope_t *scope, odx_link_t *link, const char *name, odx_cmd_done_fn_t on_done,
                            void *user_ctx) {
    if ((scope == NULL) || (link == NULL) || (name == NULL) || (scope->state != ODX_SCOPE_STATE_CAPTURED)) {
        return ODX_ERR_INVALID_ARG;
    }
    return odx_send_reader(link, name, odx_scope_export_size(scope), odx_scope_read_chunk, scope, on_done, user_ctx);
}
