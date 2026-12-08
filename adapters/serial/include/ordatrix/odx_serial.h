/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_serial.h
 * @brief Cross-platform C11 serial port and local OS pipe byte-stream adapter API.
 */
#ifndef ODX_SERIAL_H
#define ODX_SERIAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ordatrix/odx_io.h"
#include "ordatrix/odx_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Cross-platform byte-stream handle (serial port or bidirectional pipe pair).
 */
typedef struct {
    intptr_t rx_fd; /**< OS handle for receiving bytes. */
    intptr_t tx_fd; /**< OS handle for transmitting bytes (may alias `rx_fd` on COM/TTY). */
    bool is_open;   /**< True while descriptors are open and valid. */
    bool is_pipe;   /**< True for anonymous bidirectional IPC pipe pairs. */
} odx_serial_port_t;

/** @brief Return monotonic platform millisecond timestamp. */
uint32_t odx_serial_now_ms(void);
/** @brief Generate a non-zero pseudo-random `boot_id` suitable for session initialization. */
uint32_t odx_serial_generate_boot_id(void);

/** @brief Open OS serial device `device_path` in non-blocking raw mode at `baud_rate`. */
odx_status_t odx_serial_open(odx_serial_port_t *port, const char *device_path, uint32_t baud_rate);
/** @brief Create a connected bidirectional in-process anonymous pipe pair `(a, b)` for testing or
 * IPC. */
odx_status_t odx_serial_open_pair(odx_serial_port_t *a, odx_serial_port_t *b);
/** @brief Close OS descriptors associated with `port` and mark it closed. */
void odx_serial_close(odx_serial_port_t *port);
/** @brief Return true when `port` is open with valid descriptor state. */
bool odx_serial_is_open(const odx_serial_port_t *port);

/** @brief Non-blocking `send_bytes` callback compatible with `odx_pipe_io_t`. */
int32_t odx_serial_write(void *io_ctx, const uint8_t *data, uint16_t len);
/** @brief Non-blocking read of up to `cap` available bytes from `port` (`0` bytes on EAGAIN). */
odx_status_t odx_serial_read(odx_serial_port_t *port, uint8_t *out, size_t cap, size_t *out_len);
/** @brief Wait up to `timeout_ms` until `port` becomes readable (or writable if `wait_write`). */
odx_status_t odx_serial_wait_io(const odx_serial_port_t *port, bool wait_write, uint32_t timeout_ms);
/** @brief Build a pipe I/O contract backed by `odx_serial_write` and `odx_serial_now_ms`. */
odx_pipe_io_t odx_serial_pipe_io(void);
/** @brief Build an `odx_transport_t` unified vtable backed by `odx_serial_port_t`. */
odx_transport_t odx_serial_transport(void);

#ifdef __cplusplus
}
#endif

#endif /* ODX_SERIAL_H */
