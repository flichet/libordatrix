/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_io.h
 * @brief Transport-independent datagram and byte-stream I/O contracts.
 */
#ifndef ODX_IO_H
#define ODX_IO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_frame.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Default unconfirmed transport capability mask (`BestEffort` datagrams / `EVENT_PUSH`). */
#define ODX_TRANSPORT_CAP_NONE 0x00U
/** @brief Transport reliable byte-stream channel guarantees ordered lossless delivery (no extra APP ACK). */
#define ODX_TRANSPORT_CAP_RELIABLE_PIPE 0x01U

/**
 * @brief Unified hardware- and OS-independent transport vtable isolating `odx_link_t`.
 *
 * A transport may supply `send_fast` (best-effort datagram contour), `send_reliable`
 * (ordered byte-stream contour), or both. When `send_fast` is NULL and `send_reliable`
 * is provided, `odx_link_t` automatically operates in single-channel unified mode.
 */
typedef struct {
    int32_t (*send_fast)(void *ctx, const uint8_t *frame, uint16_t len);    /**< Optional fast datagram TX callback. */
    int32_t (*send_reliable)(void *ctx, const uint8_t *data, uint16_t len); /**< Optional reliable TX callback. */
    int32_t (*poll)(void *ctx, void *link, uint32_t now_ms); /**< Optional poll callback driving RX/TX. */
    uint32_t (*get_tick_ms)(void *ctx);                      /**< Optional monotonic millisecond clock callback. */
    odx_crc_fn_t crc;            /**< Optional CRC override (`NULL` selects built-in software profiles). */
    bool (*is_ready)(void *ctx); /**< Optional readiness predicate callback. */
    uint32_t caps;               /**< Transport capability flags (`ODX_TRANSPORT_CAP_*`). */
} odx_transport_t;

/** @brief Read the monotonic millisecond clock from `transport` (0 if NULL). */
static inline uint32_t odx_transport_now_ms(const odx_transport_t *t, void *ctx) {
    if ((t != NULL) && (t->get_tick_ms != NULL)) { return t->get_tick_ms(ctx); }
    return 0U;
}

/** @brief Compute profile CRC using `t->crc` when provided or built-in software CRC. */
static inline uint32_t odx_transport_crc(const odx_transport_t *t, odx_crc_profile_t profile, const void *data,
                                         size_t len) {
    if ((t != NULL) && (t->crc != NULL)) { return t->crc(profile, data, len); }
    return odx_crc_compute(profile, data, len);
}

/** @brief Return true when `t` is connected/ready to accept outbound traffic. */
static inline bool odx_transport_is_ready(const odx_transport_t *t, void *ctx) {
    if (t == NULL) { return false; }
    if (t->is_ready != NULL) { return t->is_ready(ctx); }
    return (t->send_fast != NULL) || (t->send_reliable != NULL);
}

/**
 * @brief Platform-independent datagram channel and timing contract.
 */
typedef struct {
    int32_t (*send_dgram)(void *io_ctx, const uint8_t *frame, uint16_t len); /**< Datagram TX callback. */
    uint32_t (*get_tick_ms)(void *io_ctx); /**< Monotonic millisecond clock callback (`NULL` = `0`). */
    odx_crc_fn_t crc;                      /**< Optional custom CRC callback (`NULL` = software profiles). */
} odx_dgram_io_t;

/**
 * @brief Platform-independent byte-stream pipe channel and timing contract.
 */
typedef struct {
    int32_t (*send_bytes)(void *io_ctx, const uint8_t *data, uint16_t len); /**< Reliable stream TX callback. */
    uint32_t (*get_tick_ms)(void *io_ctx); /**< Monotonic millisecond clock callback (`NULL` = `0`). */
    odx_crc_fn_t crc;                      /**< Optional custom CRC callback (`NULL` = software profiles). */
} odx_pipe_io_t;

/** @brief Compute profile CRC using `io->crc` when provided or built-in software CRC. */
static inline uint32_t odx_dgram_io_crc(const odx_dgram_io_t *io, odx_crc_profile_t profile, const void *data,
                                        size_t len) {
    if ((io != NULL) && (io->crc != NULL)) { return io->crc(profile, data, len); }
    return odx_crc_compute(profile, data, len);
}

/** @brief Return the custom multi-profile CRC function pointer from a datagram I/O table, or NULL.
 */
static inline odx_crc_fn_t odx_dgram_io_crc_fn(const odx_dgram_io_t *io) { return (io != NULL) ? io->crc : NULL; }

/** @brief Read the monotonic millisecond clock from a datagram I/O contract (0 if NULL). */
static inline uint32_t odx_dgram_io_now_ms(const odx_dgram_io_t *io, void *io_ctx) {
    if ((io != NULL) && (io->get_tick_ms != NULL)) { return io->get_tick_ms(io_ctx); }
    return 0U;
}

/** @brief Compute profile CRC using `io->crc` when provided or built-in software CRC. */
static inline uint32_t odx_pipe_io_crc(const odx_pipe_io_t *io, odx_crc_profile_t profile, const void *data,
                                       size_t len) {
    if ((io != NULL) && (io->crc != NULL)) { return io->crc(profile, data, len); }
    return odx_crc_compute(profile, data, len);
}

/** @brief Return the custom multi-profile CRC function pointer from a pipe I/O table, or NULL. */
static inline odx_crc_fn_t odx_pipe_io_crc_fn(const odx_pipe_io_t *io) { return (io != NULL) ? io->crc : NULL; }

/** @brief Read the monotonic millisecond clock from a pipe I/O contract (0 if NULL). */
static inline uint32_t odx_pipe_io_now_ms(const odx_pipe_io_t *io, void *io_ctx) {
    if ((io != NULL) && (io->get_tick_ms != NULL)) { return io->get_tick_ms(io_ctx); }
    return 0U;
}

#ifdef __cplusplus
}
#endif

#endif /* ODX_IO_H */
