/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_ota.h"

#include <string.h>

#include "ordatrix/odx_crc.h"

static void odx_ota_fail_abort(odx_ota_t *ota, odx_ota_state_t next_state) {
    if (ota->flash_dirty) { ota->cfg.flash_io->abort(ota->cfg.flash_ctx); }
    ota->flash_dirty = false;
    ota->state = next_state;
}

static bool odx_ota_flash_cfg_valid(const odx_ota_cfg_t *cfg) {
    return (cfg != NULL) && (cfg->flash_io != NULL) && (cfg->flash_io->erase != NULL) &&
           (cfg->flash_io->write != NULL) && (cfg->flash_io->abort != NULL) && (cfg->max_image_size > 0U);
}

static bool odx_ota_hash_cfg_valid(const odx_ota_cfg_t *cfg) {
    bool any_hash = (cfg->hash_begin != NULL) || (cfg->hash_update != NULL) || (cfg->hash_finish != NULL);
    return !any_hash || ((cfg->hash_begin != NULL) && (cfg->hash_update != NULL) && (cfg->hash_finish != NULL) &&
                         (cfg->verify_image != NULL));
}

odx_status_t odx_ota_init(odx_ota_t *ota, const odx_ota_cfg_t *cfg) {
    if ((ota == NULL) || !odx_ota_flash_cfg_valid(cfg) || !odx_ota_hash_cfg_valid(cfg)) { return ODX_ERR_INVALID_ARG; }
    memset(ota, 0, sizeof(*ota));
    ota->cfg = *cfg;
    ota->state = ODX_OTA_STATE_IDLE;
    ota->img_crc_acc = odx_crc32c_init();
    ota->initialized = true;
    return ODX_OK;
}

odx_status_t odx_ota_reset(odx_ota_t *ota) {
    if ((ota == NULL) || !ota->initialized) { return ODX_ERR_INVALID_ARG; }
    odx_ota_fail_abort(ota, ODX_OTA_STATE_IDLE);
    ota->expected_size = 0U;
    ota->img_written = 0U;
    ota->image_size = 0U;
    ota->image_crc32c = 0U;
    ota->img_crc_acc = odx_crc32c_init();
    return ODX_OK;
}

static odx_status_t odx_ota_resolve_blob_erase(odx_ota_t *ota, uint32_t total, uint32_t *out_erase_sz) {
    if ((total == 0U) || (total > ota->cfg.max_image_size)) {
        ota->stats.size_rejections++;
        ota->state = ODX_OTA_STATE_REJECTED;
        return (total == 0U) ? ODX_ERR_INVALID_ARG : ODX_ERR_TOO_LARGE;
    }
    ota->expected_size = total;
    *out_erase_sz = total;
    return ODX_OK;
}

static odx_status_t odx_ota_resolve_erase_size(odx_ota_t *ota, uint16_t entry_id, uint16_t first_len,
                                               uint32_t *out_erase_sz) {
    if ((ota->bound_link != NULL) && ota->bound_link->rx_xfer.active && ota->bound_link->rx_xfer.is_blob_sink &&
        (ota->bound_link->rx_xfer.entry_id == entry_id)) {
        return odx_ota_resolve_blob_erase(ota, ota->bound_link->rx_xfer.total_len, out_erase_sz);
    }
    if ((uint32_t)first_len > ota->cfg.max_image_size) {
        ota->stats.size_rejections++;
        ota->state = ODX_OTA_STATE_REJECTED;
        return ODX_ERR_TOO_LARGE;
    }
    if ((ota->bound_link != NULL) && (entry_id == ota->bound_entry_id)) {
        ota->expected_size = (uint32_t)first_len;
        *out_erase_sz = (uint32_t)first_len;
    } else {
        *out_erase_sz = ota->cfg.max_image_size;
    }
    return ODX_OK;
}

static odx_status_t odx_ota_begin_stream(odx_ota_t *ota, uint16_t entry_id, uint16_t first_len) {
    odx_ota_fail_abort(ota, ODX_OTA_STATE_IDLE);
    ota->expected_size = 0U;
    ota->img_written = 0U;
    ota->image_size = 0U;
    ota->image_crc32c = 0U;
    ota->stats.bytes_written = 0U;
    ota->img_crc_acc = odx_crc32c_init();

    uint32_t erase_sz = 0U;
    odx_status_t rst = odx_ota_resolve_erase_size(ota, entry_id, first_len, &erase_sz);
    if (rst != ODX_OK) { return rst; }

    odx_status_t est = ota->cfg.flash_io->erase(ota->cfg.flash_ctx, erase_sz);
    if (est != ODX_OK) {
        ota->state = ODX_OTA_STATE_ABORTED;
        return est;
    }
    ota->flash_dirty = true;
    if (ota->cfg.hash_begin != NULL) { ota->cfg.hash_begin(ota->cfg.crypto_ctx); }
    ota->state = ODX_OTA_STATE_STREAMING;
    return ODX_OK;
}

static odx_status_t odx_ota_write_chunk_data(odx_ota_t *ota, uint32_t offset, const uint8_t *data, uint16_t len) {
    if (offset != ota->img_written) {
        odx_ota_fail_abort(ota, ODX_OTA_STATE_ABORTED);
        return ODX_ERR_BLOB_OFFSET;
    }
    uint32_t limit = (ota->expected_size > 0U) ? ota->expected_size : ota->cfg.max_image_size;
    if (((uint64_t)ota->img_written + (uint64_t)len) > (uint64_t)limit) {
        ota->stats.size_rejections++;
        odx_ota_fail_abort(ota, ODX_OTA_STATE_REJECTED);
        return ODX_ERR_TOO_LARGE;
    }
    ota->img_crc_acc = odx_crc32c_update(ota->img_crc_acc, data, len);
    if (ota->cfg.hash_update != NULL) { ota->cfg.hash_update(ota->cfg.crypto_ctx, data, len); }
    odx_status_t wst = ota->cfg.flash_io->write(ota->cfg.flash_ctx, ota->img_written, data, len);
    if (wst != ODX_OK) {
        odx_ota_fail_abort(ota, ODX_OTA_STATE_ABORTED);
        return wst;
    }
    ota->img_written += (uint32_t)len;
    ota->stats.bytes_written = ota->img_written;
    return ODX_OK;
}

odx_status_t odx_ota_on_chunk(void *user_ctx, uint16_t entry_id, uint32_t offset, const uint8_t *data, uint16_t len) {
    odx_ota_t *ota = (odx_ota_t *)user_ctx;
    if ((ota == NULL) || !ota->initialized || (len == 0U) || (data == NULL)) { return ODX_ERR_INVALID_ARG; }
    if ((ota->state == ODX_OTA_STATE_VERIFIED) || (ota->state == ODX_OTA_STATE_COMMITTED)) {
        return ODX_ERR_BLOB_STATE;
    }
    if (offset == 0U) {
        odx_status_t bst = odx_ota_begin_stream(ota, entry_id, len);
        if (bst != ODX_OK) { return bst; }
    }
    if (ota->state != ODX_OTA_STATE_STREAMING) { return ODX_ERR_BLOB_STATE; }
    return odx_ota_write_chunk_data(ota, offset, data, len);
}

static odx_status_t odx_ota_check_commit_state(odx_ota_t *ota) {
    if (ota->state == ODX_OTA_STATE_STREAMING) { return ODX_OK; }
    if ((ota->state == ODX_OTA_STATE_VERIFIED) || (ota->state == ODX_OTA_STATE_COMMITTED)) {
        return ODX_ERR_BLOB_STATE;
    }
    odx_ota_fail_abort(ota, ODX_OTA_STATE_ABORTED);
    return ODX_ERR_BLOB_STATE;
}

static odx_status_t odx_ota_verify_commit(odx_ota_t *ota, uint32_t total_size, uint32_t wire_crc32c,
                                          uint32_t *out_crc) {
    uint32_t calc_crc = odx_crc32c_finalize(ota->img_crc_acc);
    if (calc_crc != wire_crc32c) {
        ota->stats.crc_errors++;
        odx_ota_fail_abort(ota, ODX_OTA_STATE_REJECTED);
        return ODX_ERR_BAD_CRC;
    }
    uint8_t digest[32];
    const uint8_t *digest_ptr = NULL;
    if (ota->cfg.hash_finish != NULL) {
        memset(digest, 0, sizeof(digest));
        ota->cfg.hash_finish(ota->cfg.crypto_ctx, digest);
        digest_ptr = digest;
    }
    if ((ota->cfg.verify_image != NULL) &&
        !ota->cfg.verify_image(ota->cfg.crypto_ctx, total_size, calc_crc, digest_ptr)) {
        ota->stats.auth_failures++;
        odx_ota_fail_abort(ota, ODX_OTA_STATE_REJECTED);
        return ODX_ERR_ACCESS_DENIED;
    }
    *out_crc = calc_crc;
    return ODX_OK;
}

static bool odx_ota_commit_size_ok(const odx_ota_t *ota, uint32_t total_size) {
    return (ota->img_written > 0U) && (total_size == ota->img_written) &&
           ((ota->expected_size == 0U) || (total_size == ota->expected_size));
}

odx_status_t odx_ota_on_commit(void *user_ctx, uint16_t entry_id, uint32_t total_size, uint32_t wire_crc32c) {
    (void)entry_id;
    odx_ota_t *ota = (odx_ota_t *)user_ctx;
    if ((ota == NULL) || !ota->initialized) { return ODX_ERR_INVALID_ARG; }
    odx_status_t cst = odx_ota_check_commit_state(ota);
    if (cst != ODX_OK) { return cst; }
    if (!odx_ota_commit_size_ok(ota, total_size)) {
        odx_ota_fail_abort(ota, ODX_OTA_STATE_ABORTED);
        return ODX_ERR_INCOMPLETE;
    }
    uint32_t calc_crc = 0U;
    odx_status_t vst = odx_ota_verify_commit(ota, total_size, wire_crc32c, &calc_crc);
    if (vst != ODX_OK) { return vst; }
    ota->image_size = total_size;
    ota->image_crc32c = calc_crc;
    ota->flash_dirty = false;
    ota->stats.images_verified++;
    if (ota->cfg.require_sbo_commit) {
        ota->state = ODX_OTA_STATE_VERIFIED;
        return ODX_OK;
    }
    ota->state = ODX_OTA_STATE_COMMITTED;
    if (ota->cfg.on_commit != NULL) { ota->cfg.on_commit(ota->cfg.app_ctx, ota->image_size, ota->image_crc32c); }
    return ODX_OK;
}

void odx_ota_on_abort(void *user_ctx, uint16_t entry_id, odx_status_t reason) {
    (void)entry_id;
    (void)reason;
    odx_ota_t *ota = (odx_ota_t *)user_ctx;
    if ((ota == NULL) || !ota->initialized || (ota->state == ODX_OTA_STATE_VERIFIED) ||
        (ota->state == ODX_OTA_STATE_COMMITTED)) {
        return;
    }
    odx_ota_fail_abort(ota, ODX_OTA_STATE_ABORTED);
}

odx_status_t odx_ota_commit_cmd_handler(void *user_ctx, int64_t arg) {
    (void)arg;
    odx_ota_t *ota = (odx_ota_t *)user_ctx;
    if ((ota == NULL) || !ota->initialized) { return ODX_ERR_INVALID_ARG; }
    if (ota->state != ODX_OTA_STATE_VERIFIED) { return ODX_ERR_BLOB_STATE; }
    ota->state = ODX_OTA_STATE_COMMITTED;
    if (ota->cfg.on_commit != NULL) { ota->cfg.on_commit(ota->cfg.app_ctx, ota->image_size, ota->image_crc32c); }
    return ODX_OK;
}

odx_status_t odx_ota_bind_link(odx_ota_t *ota, odx_link_t *link, uint16_t id, const char *name) {
    if ((ota == NULL) || !ota->initialized || (link == NULL)) { return ODX_ERR_INVALID_ARG; }
    odx_status_t st =
        odx_blob_bind_sink(link, id, name, ODX_RW, odx_ota_on_chunk, odx_ota_on_commit, odx_ota_on_abort, ota);
    if (st == ODX_OK) {
        ota->bound_link = link;
        ota->bound_entry_id = id;
    }
    return st;
}

odx_status_t odx_ota_bind_commit_cmd(odx_ota_t *ota, odx_link_t *link, uint16_t cmd_id, const char *name) {
    if ((ota == NULL) || !ota->initialized || (link == NULL)) { return ODX_ERR_INVALID_ARG; }
    return odx_link_cmd_bind(link, cmd_id, name, odx_ota_commit_cmd_handler, ota, ODX_ACCESS_RW_SBO);
}

odx_status_t odx_ota_bind(odx_ota_t *ota, odx_link_t *link, const char *name, odx_mode_flags_t flags) {
    if ((ota == NULL) || !ota->initialized || (link == NULL)) { return ODX_ERR_INVALID_ARG; }
    odx_status_t st = odx_blob(link, name, flags, odx_ota_on_chunk, odx_ota_on_commit, odx_ota_on_abort, ota);
    if (st == ODX_OK) {
        ota->bound_link = link;
        ota->bound_entry_id = link->cfg.entries[link->entry_count - 1U].id;
    }
    return st;
}

odx_status_t odx_ota_bind_commit(odx_ota_t *ota, odx_link_t *link, const char *name) {
    if ((ota == NULL) || !ota->initialized || (link == NULL)) { return ODX_ERR_INVALID_ARG; }
    return odx_cmd(link, name, odx_ota_commit_cmd_handler, ota, ODX_MODE_SBO);
}

const odx_ota_blob_sink_t *odx_ota_blob_sink(void) {
    static const odx_ota_blob_sink_t k_sink = {odx_ota_on_chunk, odx_ota_on_commit, odx_ota_on_abort};
    return &k_sink;
}
