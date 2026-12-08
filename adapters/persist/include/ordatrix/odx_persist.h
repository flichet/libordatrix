/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_persist.h
 * @brief Power-fail-safe dual-slot A/B parameter persistence module for `odx_link_t` (`0 malloc`).
 */
#ifndef ODX_PERSIST_H
#define ODX_PERSIST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_link.h"
#include "ordatrix/odx_link_opts.h"
#include "ordatrix/odx_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef ODX_ERR_NOT_FOUND
/** @brief Status code alias returned when neither NV slot holds a valid snapshot. */
#define ODX_ERR_NOT_FOUND ODX_ERR_SCHEMA_UNKNOWN
#endif

/** @brief Fixed 32-bit binary persistence slot magic (`"OXNV"`, `0x564E584F` Little-Endian). */
#define ODX_PERSIST_MAGIC 0x564E584FU
/** @brief Fixed slot header length in bytes (`24 B`). */
#define ODX_PERSIST_HDR_SIZE 24U
/** @brief Minimum required caller scratch and NV slot capacity in bytes. */
#define ODX_PERSIST_MIN_SCRATCH 64U
/** @brief Maximum encodable NV slot byte capacity (`24 B hdr + 65535 B payload + 4 B CRC`). */
#define ODX_PERSIST_MAX_SLOT_SIZE (ODX_PERSIST_HDR_SIZE + 0xFFFFU + 4U)

/** @brief Non-volatile A/B dual-slot storage abstraction vtable (`0 malloc`). */
typedef struct odx_persist_nv_io {
    /**
     * @brief Read @p len bytes from NV slot @p slot (`0` or `1`) at byte @p offset into @p dst.
     * @param nv_ctx Caller NV backend context.
     * @param slot   Slot index (`0` = A, `1` = B).
     * @param offset Byte offset within the slot.
     * @param dst    Destination buffer of at least @p len bytes.
     * @param len    Byte count to read.
     * @return ODX_OK on success or negative `odx_status_t`.
     */
    odx_status_t (*read)(void *nv_ctx, uint8_t slot, uint32_t offset, uint8_t *dst, size_t len);
    /**
     * @brief Erase NV slot @p slot (`0` or `1`) and atomically program @p len bytes from @p src.
     * @param nv_ctx Caller NV backend context.
     * @param slot   Slot index (`0` = A, `1` = B).
     * @param src    Encoded snapshot bytes starting at slot offset `0`.
     * @param len    Total snapshot length including trailer `CRC-32C`.
     * @return ODX_OK on success or negative `odx_status_t`.
     */
    odx_status_t (*erase_write)(void *nv_ctx, uint8_t slot, const uint8_t *src, size_t len);
    /**
     * @brief Optional hardware-accelerated CRC hook (falls back to `odx_crc32c` when `NULL`).
     * @param alg  Algorithm selector (`ODX_CRC32C`).
     * @param data Input byte span.
     * @param len  Byte length.
     * @return Finalized 32-bit CRC digest.
     */
    uint32_t (*crc)(odx_crc_profile_t alg, const uint8_t *data, size_t len);
} odx_persist_nv_io_t;

/** @brief Static caller-owned configuration passed to `odx_persist_init`. */
typedef struct odx_persist_cfg {
    const odx_persist_nv_io_t *nv_io; /**< Required non-volatile storage vtable. */
    void *nv_ctx;                     /**< Opaque backend context passed to @p nv_io. */
    uint8_t *scratch_buf;             /**< Caller scratch buffer (`>= ODX_PERSIST_MIN_SCRATCH`). */
    size_t scratch_cap;               /**< Byte capacity of @p scratch_buf. */
    size_t slot_cap;                  /**< Optional effective slot cap (`0` defaults to `scratch_cap`). */
} odx_persist_cfg_t;

/** @brief Recovery diagnostics returned optionally by `odx_persist_load`. */
typedef struct odx_persist_report {
    uint8_t active_slot;     /**< Winning valid NV slot index (`0` or `1`). */
    uint32_t generation;     /**< Monotonic generation counter of the restored snapshot. */
    uint64_t catalog_hash;   /**< Schema hash captured when the snapshot was written. */
    uint16_t restored_count; /**< Number of matching writable parameters applied cleanly. */
    uint16_t skipped_count;  /**< Number of records skipped (missing/read-only/bounds/type mismatch). */
} odx_persist_report_t;

/** @brief Runtime persistence engine instance (`0 malloc`). */
typedef struct odx_persist {
    odx_persist_cfg_t cfg;    /**< Active caller configuration and NV hooks. */
    size_t eff_slot_cap;      /**< Effective usable slot byte limit. */
    uint32_t last_generation; /**< Highest generation sequence saved or restored. */
    uint8_t last_slot;        /**< Last active NV slot index (`0` or `1`). */
    bool initialized;         /**< True after successful `odx_persist_init`. */
} odx_persist_t;

/** @brief User context binding an `odx_persist_t` and `odx_link_t` to `odx_persist_cmd_handler`. */
typedef struct odx_persist_cmd_binding {
    odx_persist_t *persist; /**< Initialized persistence instance. */
    odx_link_t *link;       /**< Target `odx_link_t` whose writable parameters are persisted. */
} odx_persist_cmd_binding_t;

/**
 * @brief Initialize @p persist with caller NV hooks and scratch buffer (`0 malloc`).
 *
 * @param persist Target persistence instance.
 * @param cfg     Valid NV backend, scratch buffer (`>= ODX_PERSIST_MIN_SCRATCH`), and slot limit.
 * @return ODX_OK on success or `ODX_ERR_INVALID_ARG`.
 */
odx_status_t odx_persist_init(odx_persist_t *persist, const odx_persist_cfg_t *cfg);

/**
 * @brief Snapshot all writable `ODX_LINK_KIND_PARAM` entries of @p link to the inactive NV slot.
 *
 * Performs full header + record + `CRC-32C` encoding into scratch RAM, erases/writes the
 * older/invalid slot, and reads back the written slot to verify `CRC-32C` and generation match
 * fail-closed.
 *
 * @param persist Initialized persistence engine.
 * @param link    Link instance whose writable scalar parameters are serialized.
 * @return ODX_OK on verified write, `ODX_ERR_TOO_LARGE` if slot capacity exceeded,
 * `ODX_ERR_BAD_CRC`, or negative error.
 */
odx_status_t odx_persist_save(odx_persist_t *persist, const odx_link_t *link);

/**
 * @brief Restore parameters from the newest CRC-valid A/B slot, falling back if corrupted.
 *
 * Validates each restored float for finiteness and enforces `ODX_LINK_LIMITS` min/max bounds before
 * mutating RAM.
 *
 * @param persist    Initialized persistence engine.
 * @param link       Link instance receiving matching parameter values.
 * @param out_report Optional diagnostic recovery summary (may be `NULL`).
 * @return ODX_OK if a valid slot was loaded, `ODX_ERR_NOT_FOUND` if both slots invalid, or
 * `ODX_ERR_INVALID_ARG`.
 */
odx_status_t odx_persist_load(odx_persist_t *persist, odx_link_t *link, odx_persist_report_t *out_report);

/**
 * @brief Ready-to-bind `odx_cmd_fn_t` (`arg == 0` saves, `arg != 0` loads via
 * `odx_persist_cmd_binding_t`).
 *
 * @param user_ctx Pointer to `odx_persist_cmd_binding_t`.
 * @param arg      Command argument (`0` = save, non-zero = load).
 * @return ODX_OK on success or negative `odx_status_t`.
 */
odx_status_t odx_persist_cmd_handler(void *user_ctx, int64_t arg);

/**
 * @brief Flat C11 helper binding @p persist save/load command onto @p link under symbolic @p name.
 */
odx_status_t odx_persist_bind(odx_persist_cmd_binding_t *binding, odx_persist_t *persist, odx_link_t *link,
                              const char *name, odx_mode_flags_t flags);

#ifdef __cplusplus
}
#endif

#endif /* ODX_PERSIST_H */
