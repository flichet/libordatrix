/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ODX_SOCKET_INTERNAL_H
#define ODX_SOCKET_INTERNAL_H

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>
#include <windows.h>
#include <bcrypt.h>
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif
typedef SOCKET odx_native_sock_t;
typedef int odx_socklen_t;
#define ODX_NATIVE_INVALID INVALID_SOCKET
#else
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#ifdef __APPLE__
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#endif
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
typedef int odx_native_sock_t;
typedef socklen_t odx_socklen_t;
#define ODX_NATIVE_INVALID (-1)
#endif

#include "ordatrix/odx_socket.h"

intptr_t odx_sock_native_to_fd(odx_native_sock_t s);
odx_native_sock_t odx_sock_fd_to_native(intptr_t fd, bool is_open);
void odx_sock_native_close(odx_native_sock_t s);
bool odx_sock_would_block(void);
bool odx_sock_is_eintr(void);
odx_status_t odx_sock_set_nonblocking(odx_native_sock_t s);
void odx_sock_set_tcp_opts(odx_native_sock_t s);
void odx_sock_set_reuseaddr(odx_native_sock_t s);
odx_status_t odx_sock_fill_ipv4(const char *ip, uint16_t port_host, struct sockaddr_in *out);
uint16_t odx_sock_query_local_port(odx_native_sock_t s);
uint32_t odx_sock_io_tick_ms(void *io_ctx);

#endif /* ODX_SOCKET_INTERNAL_H */
