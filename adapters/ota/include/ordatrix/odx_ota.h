/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_ota.h
 * @brief Headerless fail-closed streaming OTA firmware receiver for `odx_link_t`.
 */
#ifndef ODX_OTA_H
#define ODX_OTA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ordatrix/odx_link.h"
#include "ordatrix/odx_link_opts.h"
#include "ordatrix/odx_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef ODX_ERR_ACCESS_DENIED
/** @brief Status code alias returned when OTA verification fails. */
#define ODX_ERR_ACCESS_DENIED ODX_ERR_REJECTED
#endif

/** @brief Streaming OTA receiver lifecycle phase. */
typedef enum {
    ODX_OTA_STATE_IDLE = 0,      /**< Ready for a new OTA upload starting at offset `0`. */
    ODX_OTA_STATE_STREAMING = 1, /**< Erased flash slot; writing raw image payload `[0 .. size)`. */
    ODX_OTA_STATE_VERIFIED = 2,  /**< Image CRC and optional verifier passed; awaiting SBO commit. */
    ODX_OTA_STATE_COMMITTED = 3, /**< Image committed (`on_commit` invoked). */
    ODX_OTA_STATE_REJECTED = 4,  /**< Failed size, CRC-32C, or verification gate; flash aborted. */
    ODX_OTA_STATE_ABORTED = 5    /**< Interrupted or I/O error; flash aborted cleanly. */
} odx_ota_state_t;

/** @brief Hardware-independent Flash erase/stream-write/abort vtable for `odx_ota_t`. */
typedef struct odx_ota_flash_io {
    /**
     * @brief Erase target firmware staging slot covering @p image_size bytes.
     * @param flash_ctx  Caller storage context.
     * @param image_size Expected image length in bytes (or `max_image_size` if unknown).
     * @return ODX_OK on success or negative `odx_status_t`.
     */
    odx_status_t (*erase)(void *flash_ctx, uint32_t image_size);
    /**
     * @brief Program @p len payload bytes starting at 0-based image offset @p offset.
     * @param flash_ctx Caller storage context.
     * @param offset    Byte offset within firmware image (`0 .. image_size - len`).
     * @param data      Chunk bytes to program.
     * @param len       Number of bytes to program.
     * @return ODX_OK on success or negative `odx_status_t`.
     */
    odx_status_t (*write)(void *flash_ctx, uint32_t offset, const uint8_t *data, size_t len);
    /**
     * @brief Abort and invalidate any partially programmed staging image in flash.
     * @param flash_ctx Caller storage context.
     */
    void (*abort)(void *flash_ctx);
} odx_ota_flash_io_t;

/** @brief Diagnostic counters maintained by `odx_ota_t`. */
typedef struct odx_ota_stats {
    uint32_t bytes_written;   /**< Total image bytes programmed in active/latest attempt. */
    uint32_t images_verified; /**< Images that passed size, CRC-32C, and `verify_image`. */
    uint32_t size_rejections; /**< Uploads rejected due to `size == 0` or `size > max_image_size`. */
    uint32_t crc_errors;      /**< Payload `CRC-32C` mismatches against `wire_crc32c`. */
    uint32_t auth_failures;   /**< Rejections from `verify_image` returning false. */
} odx_ota_stats_t;

/**
 * @brief Optional fail-closed image verifier called after streaming CRC-32C succeeds.
 *
 * @param crypto_ctx     Opaque cryptographic context.
 * @param image_size     Total verified image byte length.
 * @param image_crc32c   Finalized `ODX_CRC32C` over all programmed image bytes.
 * @param sha256_or_null 32-byte digest when `hash_*` hooks are configured, otherwise `NULL`.
 * @return true ONLY when image authenticity/compatibility verification succeeds.
 */
typedef bool (*odx_ota_verify_fn_t)(void *crypto_ctx, uint32_t image_size, uint32_t image_crc32c,
                                    const uint8_t *sha256_or_null);

/**
 * @brief Optional activation callback invoked strictly AFTER verification succeeds.
 *
 * @param app_ctx      Opaque application context.
 * @param image_size   Total committed image byte length.
 * @param image_crc32c Finalized `ODX_CRC32C` of committed image.
 */
typedef void (*odx_ota_commit_fn_t)(void *app_ctx, uint32_t image_size, uint32_t image_crc32c);

/** @brief Convenience bundle of BLOB sink callbacks compatible with `odx_blob_bind_sink`. */
typedef struct odx_ota_blob_sink_vtable {
    odx_blob_chunk_fn_t on_chunk;   /**< Chunk handler (`odx_ota_on_chunk`). */
    odx_blob_commit_fn_t on_commit; /**< Finish handler (`odx_ota_on_commit`). */
    odx_blob_abort_fn_t on_abort;   /**< Abort handler (`odx_ota_on_abort`). */
} odx_ota_blob_sink_t;

/** @brief Fail-closed static configuration for `odx_ota_init`. */
typedef struct odx_ota_cfg {
    const odx_ota_flash_io_t *flash_io;   /**< Required Flash erase/write/abort vtable. */
    void *flash_ctx;                      /**< Opaque context passed to @p flash_io. */
    uint32_t max_image_size;              /**< Maximum allowed firmware image size (`> 0`). */
    bool require_sbo_commit;              /**< True to park in `VERIFIED` until `SBO` command activates image. */
    odx_ota_verify_fn_t verify_image;     /**< Optional verifier (`NULL` allowed if no `hash_*` hooks set). */
    void (*hash_begin)(void *crypto_ctx); /**< Optional streaming hash init hook. */
    void (*hash_update)(void *crypto_ctx, const uint8_t *data, size_t len); /**< Optional hash update hook. */
    void (*hash_finish)(void *crypto_ctx, uint8_t out_sha256[32]);          /**< Optional 32-byte digest hook. */
    void *crypto_ctx;                                                       /**< Context passed to crypto/hash hooks. */
    odx_ota_commit_fn_t on_commit; /**< Optional activation callback after verification/SBO. */
    void *app_ctx;                 /**< Opaque context passed to @p on_commit. */
} odx_ota_cfg_t;

/** @brief Runtime instance state for a single headerless streaming OTA receiver. */
typedef struct odx_ota {
    odx_ota_cfg_t cfg;            /**< Active flash and verification configuration. */
    const odx_link_t *bound_link; /**< Bound link (`odx_ota_bind*`); must outlive `ota` (or until next `init`). */
    odx_ota_state_t state;        /**< Current OTA receiver FSM state. */
    uint32_t expected_size;       /**< Expected total image size (`0` if standalone unknown). */
    uint32_t img_written;         /**< Image bytes programmed so far in active transfer. */
    uint32_t image_size;          /**< Verified/committed image size in bytes. */
    uint32_t image_crc32c;        /**< Verified/committed finalized `ODX_CRC32C`. */
    uint32_t img_crc_acc;         /**< Running `CRC-32C` accumulator over flashed image bytes. */
    bool flash_dirty;             /**< True after staging slot erase before final verification. */
    bool initialized;             /**< True after valid `odx_ota_init`. */
    uint16_t bound_entry_id;      /**< Registered BLOB sink entry ID on @p bound_link (`0` if unbound). */
    odx_ota_stats_t stats;        /**< Cumulative staging and verification counters. */
} odx_ota_t;

/** @brief Fail-closed initialization rejecting missing `flash_io`, `max_image_size == 0`, or partial hash hooks. */
odx_status_t odx_ota_init(odx_ota_t *ota, const odx_ota_cfg_t *cfg);

/** @brief Reset OTA staging/verified/committed state back to `ODX_OTA_STATE_IDLE` (aborting dirty flash). */
odx_status_t odx_ota_reset(odx_ota_t *ota);

/** @brief Streaming `odx_blob_chunk_fn_t` erasing slot once on `offset == 0` and programming raw image bytes. */
odx_status_t odx_ota_on_chunk(void *user_ctx, uint16_t entry_id, uint32_t offset, const uint8_t *data, uint16_t len);

/** @brief Streaming `odx_blob_commit_fn_t` verifying exact size, `wire_crc32c`, and optional `verify_image`. */
odx_status_t odx_ota_on_commit(void *user_ctx, uint16_t entry_id, uint32_t total_size, uint32_t wire_crc32c);

/** @brief Streaming `odx_blob_abort_fn_t` rolling back dirty flash staging and transitioning to `ABORTED`. */
void odx_ota_on_abort(void *user_ctx, uint16_t entry_id, odx_status_t reason);

/** @brief Ready-to-bind `odx_cmd_fn_t` activating a `VERIFIED` OTA image via SBO command execution. */
odx_status_t odx_ota_commit_cmd_handler(void *user_ctx, int64_t arg);

/** @brief Bind @p ota directly onto @p link as a streaming `ODX_LINK_KIND_BLOB` target (`link` must outlive `ota`). */
odx_status_t odx_ota_bind_link(odx_ota_t *ota, odx_link_t *link, uint16_t id, const char *name);

/** @brief Bind `odx_ota_commit_cmd_handler` onto @p link with `ODX_ACCESS_RW_SBO` and explicit command ID. */
odx_status_t odx_ota_bind_commit_cmd(odx_ota_t *ota, odx_link_t *link, uint16_t cmd_id, const char *name);

/** @brief Flat C11 registration of @p ota as `ODX_LINK_KIND_BLOB` under @p name (`link` must outlive `ota`). */
odx_status_t odx_ota_bind(odx_ota_t *ota, odx_link_t *link, const char *name, odx_mode_flags_t flags);

/** @brief Flat C11 registration of `odx_ota_commit_cmd_handler` under symbolic @p name with `ODX_MODE_SBO`. */
odx_status_t odx_ota_bind_commit(odx_ota_t *ota, odx_link_t *link, const char *name);

/** @brief Return shared vtable bundle pointing to `odx_ota_on_chunk`, `odx_ota_on_commit`, and `odx_ota_on_abort`. */
const odx_ota_blob_sink_t *odx_ota_blob_sink(void);

#ifdef __cplusplus
}
#endif

#endif /* ODX_OTA_H */
