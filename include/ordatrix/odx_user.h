/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_user.h
 * @brief Optional compile-time user configuration overrides for Ordatrix core defaults.
 *
 * Usage (without modifying repository headers):
 *   1. Define `ODX_INCLUDE_USER_DEFINE_FILE` (or configure CMake with `-DODX_ENABLE_USER_FILE=ON`).
 *   2. Optionally pass `-DODX_USER_FILE_DIR=/path/to/dir` containing your own `odx_user.h`, or pass
 *      `-DODX_USER_FILE="my_odx_user.h"`, or uncomment macro overrides below in place.
 *
 * Every macro uses `#ifndef` guards downstream in Ordatrix headers and is validated at compile time
 * via `ODX_STATIC_ASSERT` range checks.
 *
 * | Macro | Default | Valid Range |
 * | --- | --- | --- |
 * | `ODX_LINK_NAME_MAX` | `32U` | `[8U .. 256U]` |
 * | `ODX_LINK_REMOTE_NAME_MAX` | `128U` | `[ODX_LINK_NAME_MAX .. 256U]` |
 * | `ODX_ENUM_NAME_MAX` | `32U` | `[8U .. 128U]` |
 * | `ODX_ENUM_MAX_ITEMS` | `32U` | `[1U .. 64U]` |
 * | `ODX_LINK_LOG_MAX_TEXT` | `240U` | `[16U .. 240U]` |
 * | `ODX_DEFAULT_FRAME_SIZE` | `512U` | `[64U .. 4096U]` |
 * | `ODX_CRC32C_SMALL_TABLE` | `0` | `{0, 1}` |
 * | `ODX_DISABLE_STATUS_STRINGS` | `0` | `{0, 1}` |
 * | `ODX_SESSION_IDEMPOTENT_SLOTS` | `16U` | `[1U .. 64U]` |
 * | `ODX_LINK_MAX_PENDING_SINGLE` | `4U` | `[1U .. 32U]` |
 * | `ODX_LINK_MAX_PENDING_EVENTS` | `4U` | `[1U .. 32U]` |
 * | `ODX_LINK_EVENT_MAX_RETRIES` | `8U` | `[1U .. 32U]` |
 * | `ODX_DEFAULT_DGRAM_TTL_MS` | `500U` | `[0U .. 65535U]` |
 * | `ODX_SBO_DEFAULT_TTL_MS` | `2000U` | `[50U .. 600000U]` |
 * | `ODX_DEFAULT_REQ_TIMEOUT_MS` | `1000U` | `[10U .. 600000U]` |
 * | `ODX_RX_ASSEMBLY_DEFAULT_MS` | `500U` | `[10U .. 600000U]` |
 *
 * See commented macro definitions below for additional context.
 */
#ifndef ODX_USER_H
#define ODX_USER_H

/* --------------------------------------------------------------------------
 * 1. Catalog Symbol & Enum Dictionary Limits
 * -------------------------------------------------------------------------- */

/* Maximum null-terminated local entry name length in bytes (`[8U .. 256U]`, default `32U`).
 * Increase (e.g. `64U` or `96U`) when firmware registers long UTF-8 / multi-byte labels. */
/* #define ODX_LINK_NAME_MAX 64U */

/* Maximum null-terminated decoded remote catalog name length on receivers
 * (`[ODX_LINK_NAME_MAX .. 256U]`, default `128U` or `ODX_LINK_NAME_MAX` if larger).
 * Allows default hosts to browse and address long UTF-8 peer names without recompiling. */
/* #define ODX_LINK_REMOTE_NAME_MAX 128U */

/* Maximum null-terminated enum descriptor type name length (`[8U .. 128U]`, default `32U`). */
/* #define ODX_ENUM_NAME_MAX 32U */

/* Maximum enumerators in a single `ODX_ENUM` dictionary (`[1U .. 64U]`, default `32U`). */
/* #define ODX_ENUM_MAX_ITEMS 32U */

/* Maximum UTF-8 diagnostic log message payload length in bytes (`[16U .. 240U]`, default `240U`
 * when `ODX_DGRAM_BATCH_MAX_REC_SIZE >= 242U`, else clamped cleanly). */
/* #define ODX_LINK_LOG_MAX_TEXT 240U */

/* --------------------------------------------------------------------------
 * 2. Wire MTU & CRC Table Footprint
 * -------------------------------------------------------------------------- */

/* Fallback wire frame ceiling when `max_frame_size == 0` (`[64U .. 4096U]`, default `512U`).
 * Session minimal RAM equals `3 * ODX_DEFAULT_FRAME_SIZE` (`2x` RX + `1x` TX). */
/* #define ODX_DEFAULT_FRAME_SIZE 512U */

/* Set to `1` to use the compact 64-byte nibble lookup table for `CRC-32C` instead of the
 * 1024-byte `.rodata` table (`0` default). Useful on small-Flash microcontrollers. */
/* #define ODX_CRC32C_SMALL_TABLE 1 */

/* --------------------------------------------------------------------------
 * 3. Session Dedup & Pending Transaction Slots
 * -------------------------------------------------------------------------- */

/* Number of server-side idempotent `request_id` replay slots (`[1U .. 64U]`, default `16U`).
 * Maps directly to `ODX_IDEMP_CACHE_SIZE` inside `odx_session_t`. */
/* #define ODX_SESSION_IDEMPOTENT_SLOTS 16U */

/* Maximum simultaneously tracked short `ODX_MSG_BUF_SINGLE` TX slots (`[1U .. 32U]`, default `4U`). */
/* #define ODX_LINK_MAX_PENDING_SINGLE 4U */

/* Maximum simultaneously tracked reliable `0xFF03` event push slots (`[1U .. 32U]`, default `4U`). */
/* #define ODX_LINK_MAX_PENDING_EVENTS 4U */

/* Maximum `0xFF03` reliable event push retry attempts before failure (`[1U .. 32U]`, default `8U`). */
/* #define ODX_LINK_EVENT_MAX_RETRIES 8U */

/* --------------------------------------------------------------------------
 * 4. Default Protocol Timers (milliseconds)
 * -------------------------------------------------------------------------- */

/* Default datagram batch/fragment freshness TTL in ms (`[0U .. 65535U]`, default `500U`). */
/* #define ODX_DEFAULT_DGRAM_TTL_MS 500U */

/* Default Select-Before-Operate prepare-to-commit lifetime in ms (`[50U .. 600000U]`, default `2000U`). */
/* #define ODX_SBO_DEFAULT_TTL_MS 2000U */

/* Default reliable request/command timeout budget in ms (`[10U .. 600000U]`, default `1000U`). */
/* #define ODX_DEFAULT_REQ_TIMEOUT_MS 1000U */

/* Default inter-byte stream frame assembly timeout in ms (`[10U .. 600000U]`, default `500U`). */
/* #define ODX_RX_ASSEMBLY_DEFAULT_MS 500U */

/* --------------------------------------------------------------------------
 * 5. Optional Code-Size Trimming
 * -------------------------------------------------------------------------- */

/* Set to `1` to omit the `odx_status_str()` ASCII table from `.rodata` (`0` default). */
/* #define ODX_DISABLE_STATUS_STRINGS 1 */

#endif /* ODX_USER_H */
