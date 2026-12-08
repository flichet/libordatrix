/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_socket.h
 * @brief Cross-platform POSIX/WinSock2 non-blocking UDP/TCP socket adapter API.
 */
#ifndef ODX_SOCKET_H
#define ODX_SOCKET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ordatrix/odx_io.h"
#include "ordatrix/odx_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/// @brief Default IPv4 Ethernet UDP maximum frame size in bytes (1500 MTU - 20 IP - 8 UDP).
#define ODX_SOCK_DEFAULT_UDP_FRAME 1472U
/// @brief Default IPv4 Ethernet TCP maximum frame size in bytes (1500 MTU - 20 IP - 20 TCP).
#define ODX_SOCK_DEFAULT_TCP_FRAME 1460U

/** @brief Non-blocking UDP socket handle tracking current peer endpoint. */
typedef struct {
    intptr_t fd;             /**< Native OS socket descriptor (`-1` when closed). */
    uint32_t peer_addr_be;   /**< Latched peer IPv4 address in network byte order. */
    uint16_t peer_port_host; /**< Latched peer UDP port in host byte order. */
    bool is_open;            /**< True when UDP socket descriptor is open. */
    bool has_peer;           /**< True when `peer_addr_be`/`peer_port_host` is latched. */
} odx_sock_udp_t;

/** @brief Non-blocking TCP connection handle tracking handshake state and peer IPv4 string. */
typedef struct {
    intptr_t fd;      /**< Native OS TCP socket descriptor. */
    bool is_open;     /**< True when TCP socket descriptor is open. */
    bool connected;   /**< True once TCP handshake has completed. */
    bool connecting;  /**< True while asynchronous connect is in progress. */
    char peer_ip[16]; /**< Null-terminated remote peer dotted-quad IPv4 string. */
} odx_sock_tcp_t;

/** @brief Non-blocking TCP listening socket handle. */
typedef struct {
    intptr_t fd;  /**< Native OS listening socket descriptor. */
    bool is_open; /**< True when listener socket is bound and active. */
} odx_sock_tcp_listener_t;

/** @brief Initialize OS networking subsystem (reference-counted WinSock startup on Windows). */
odx_status_t odx_sock_runtime_init(void);
/** @brief Release OS networking runtime initialized via `odx_sock_runtime_init`. */
void odx_sock_runtime_shutdown(void);

/** @brief Return monotonic millisecond clock reading. */
uint32_t odx_sock_now_ms(void);
/** @brief Generate a non-zero pseudo-random `boot_id` suitable for session initialization. */
uint32_t odx_sock_generate_boot_id(void);

/** @brief Bind a non-blocking UDP socket to IPv4 `bind_ip:bind_port` (`0` picks ephemeral port). */
odx_status_t odx_sock_udp_open(odx_sock_udp_t *sock, const char *bind_ip, uint16_t bind_port);
/** @brief Close UDP socket handle `sock`. */
void odx_sock_udp_close(odx_sock_udp_t *sock);
/** @brief Return the bound local UDP port in host byte order (0 if closed). */
uint16_t odx_sock_udp_local_port(const odx_sock_udp_t *sock);
/** @brief Latch default target IPv4 address and port on `sock` for `odx_sock_udp_send`. */
odx_status_t odx_sock_udp_set_peer(odx_sock_udp_t *sock, const char *peer_ip, uint16_t peer_port);
/** @brief Non-blocking `send_dgram` callback compatible with `odx_dgram_io_t`. */
int32_t odx_sock_udp_send(void *io_ctx, const uint8_t *frame, uint16_t len);
/** @brief Non-blocking UDP datagram receive into `out` (does not alter latched peer endpoint; use
 * `odx_sock_udp_set_peer()`). */
odx_status_t odx_sock_udp_recv(odx_sock_udp_t *sock, uint8_t *out, uint16_t cap, uint16_t *out_len);
/** @brief Return an `odx_dgram_io_t` contract wired to UDP socket helpers and `odx_sock_now_ms`. */
odx_dgram_io_t odx_sock_dgram_io(void);

/** @brief Bind and listen on IPv4 TCP `bind_ip:port` (`0` assigns ephemeral port). */
odx_status_t odx_sock_tcp_listen(odx_sock_tcp_listener_t *lst, const char *bind_ip, uint16_t port, int32_t backlog);
/** @brief Return bound TCP listening port in host byte order (0 if closed). */
uint16_t odx_sock_tcp_listener_port(const odx_sock_tcp_listener_t *lst);
/** @brief Wait up to `timeout_ms` for an incoming connection on `lst`. */
odx_status_t odx_sock_tcp_listener_wait(const odx_sock_tcp_listener_t *lst, uint32_t timeout_ms);
/** @brief Non-blocking accept of one incoming client socket into `out_conn`. */
odx_status_t odx_sock_tcp_accept(odx_sock_tcp_listener_t *lst, odx_sock_tcp_t *out_conn);
/** @brief Close TCP listening socket `lst`. */
void odx_sock_tcp_listener_close(odx_sock_tcp_listener_t *lst);

/** @brief Connect TCP socket `sock` to `host_ip:port` (blocking up to `timeout_ms`, non-blocking if
 * `0`). */
odx_status_t odx_sock_tcp_connect(odx_sock_tcp_t *sock, const char *host_ip, uint16_t port, uint32_t timeout_ms);
/** @brief Poll completion of an asynchronous non-blocking TCP `connect()` up to `timeout_ms`. */
odx_status_t odx_sock_tcp_poll_connect(odx_sock_tcp_t *sock, uint32_t timeout_ms);
/** @brief Non-blocking `send_bytes` callback compatible with `odx_pipe_io_t`. */
int32_t odx_sock_tcp_send(void *io_ctx, const uint8_t *data, uint16_t len);
/** @brief Non-blocking TCP byte read (`*out_len == 0` on EAGAIN, `ODX_ERR_IO` on EOF/error). */
odx_status_t odx_sock_tcp_recv(odx_sock_tcp_t *sock, uint8_t *out, size_t cap, size_t *out_len);
/** @brief Close TCP stream socket `sock`. */
void odx_sock_tcp_close(odx_sock_tcp_t *sock);
/** @brief Return true when `sock` is open and fully connected. */
bool odx_sock_tcp_is_connected(const odx_sock_tcp_t *sock);
/** @brief Return dotted-quad IPv4 string of remote peer for `sock` (`""` if disconnected). */
const char *odx_sock_tcp_peer_ip(const odx_sock_tcp_t *sock);
/** @brief Return an `odx_pipe_io_t` contract wired to TCP socket helpers and `odx_sock_now_ms`. */
odx_pipe_io_t odx_sock_pipe_io(void);

/** @brief Paired UDP+TCP handle context passed as `transport_ctx` to `odx_sock_transport()`. */
typedef struct {
    odx_sock_udp_t *udp; /**< Optional non-blocking UDP fast-telemetry socket. */
    odx_sock_tcp_t *tcp; /**< Optional non-blocking TCP reliable-pipe socket. */
} odx_sock_transport_t;

/** @brief Return an `odx_transport_t` vtable wrapping `odx_sock_transport_t` (dual fast+reliable).
 */
odx_transport_t odx_sock_transport(void);

/** @brief Wait up to `timeout_ms` for UDP/TCP readability (or TCP writability when
 * `wait_tcp_write`). */
odx_status_t odx_sock_wait_io(const odx_sock_udp_t *udp, const odx_sock_tcp_t *tcp, bool wait_tcp_write,
                              uint32_t timeout_ms);
/** @brief Wait up to `timeout_ms` for UDP or TCP readability. */
odx_status_t odx_sock_wait_readable(const odx_sock_udp_t *udp, const odx_sock_tcp_t *tcp, uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif

#endif /* ODX_SOCKET_H */
