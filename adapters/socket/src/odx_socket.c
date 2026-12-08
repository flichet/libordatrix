/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_socket_internal.h"

#include <limits.h>
#include <string.h>

#ifndef _WIN32
#include <stdatomic.h>
#endif

static uint32_t odx_sock_next_seq(void) {
#ifdef _WIN32
    static volatile LONG g_boot_seq = 0;
    return (uint32_t)InterlockedIncrement(&g_boot_seq);
#else
    static atomic_uint_fast32_t g_boot_seq = 0U;
    return (uint32_t)(atomic_fetch_add_explicit(&g_boot_seq, 1U, memory_order_relaxed) + 1U);
#endif
}

intptr_t odx_sock_native_to_fd(odx_native_sock_t s) { return (s == ODX_NATIVE_INVALID) ? (intptr_t)-1 : (intptr_t)s; }

odx_native_sock_t odx_sock_fd_to_native(intptr_t fd, bool is_open) {
    if (!is_open || (fd == (intptr_t)-1)) { return ODX_NATIVE_INVALID; }
#ifndef _WIN32
    if (fd < (intptr_t)0) { return ODX_NATIVE_INVALID; }
#endif
    return (odx_native_sock_t)fd;
}

void odx_sock_native_close(odx_native_sock_t s) {
    if (s == ODX_NATIVE_INVALID) { return; }
#ifdef _WIN32
    (void)closesocket(s);
#else
    (void)close(s);
#endif
}

bool odx_sock_would_block(void) {
#ifdef _WIN32
    int err = WSAGetLastError();
    return (err == WSAEWOULDBLOCK) || (err == WSAEINPROGRESS);
#else
    int err = errno;
    return (err == EAGAIN) || (err == EWOULDBLOCK) || (err == EINPROGRESS);
#endif
}

bool odx_sock_is_eintr(void) {
#ifdef _WIN32
    return WSAGetLastError() == WSAEINTR;
#else
    return errno == EINTR;
#endif
}

odx_status_t odx_sock_set_nonblocking(odx_native_sock_t s) {
#ifdef _WIN32
    u_long mode = 1UL;
    return (ioctlsocket(s, (long)FIONBIO, &mode) == 0) ? ODX_OK : ODX_ERR_IO;
#else
    int flags = fcntl(s, F_GETFL, 0);
    if (flags < 0) { return ODX_ERR_IO; }
    return (fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0) ? ODX_OK : ODX_ERR_IO;
#endif
}

void odx_sock_set_tcp_opts(odx_native_sock_t s) {
    int yes = 1;
#ifdef _WIN32
    (void)setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&yes, (int)sizeof(yes));
#else
    (void)setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &yes, (socklen_t)sizeof(yes));
#ifdef SO_NOSIGPIPE
    (void)setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &yes, (socklen_t)sizeof(yes));
#endif
#endif
}

void odx_sock_set_reuseaddr(odx_native_sock_t s) {
#ifdef _WIN32
    (void)s;
#else
    int yes = 1;
    (void)setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &yes, (socklen_t)sizeof(yes));
#endif
}

odx_status_t odx_sock_fill_ipv4(const char *ip, uint16_t port_host, struct sockaddr_in *out) {
    memset(out, 0, sizeof(*out));
    out->sin_family = AF_INET;
    out->sin_port = htons(port_host);
    if ((ip == NULL) || (ip[0] == '\0')) {
        out->sin_addr.s_addr = htonl(INADDR_ANY);
        return ODX_OK;
    }
    if (inet_pton(AF_INET, ip, &out->sin_addr) != 1) { return ODX_ERR_INVALID_ARG; }
    return ODX_OK;
}

uint16_t odx_sock_query_local_port(odx_native_sock_t s) {
    if (s == ODX_NATIVE_INVALID) { return 0U; }
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    odx_socklen_t len = (odx_socklen_t)sizeof(sa);
    if (getsockname(s, (struct sockaddr *)&sa, &len) != 0) { return 0U; }
    return ntohs(sa.sin_port);
}

uint32_t odx_sock_io_tick_ms(void *io_ctx) {
    (void)io_ctx;
    return odx_sock_now_ms();
}

odx_status_t odx_sock_runtime_init(void) {
#ifdef _WIN32
    WSADATA wsa;
    memset(&wsa, 0, sizeof(wsa));
    return (WSAStartup(MAKEWORD(2, 2), &wsa) == 0) ? ODX_OK : ODX_ERR_IO;
#else
    return ODX_OK;
#endif
}

void odx_sock_runtime_shutdown(void) {
#ifdef _WIN32
    (void)WSACleanup();
#endif
}

uint32_t odx_sock_now_ms(void) {
#ifdef _WIN32
    LARGE_INTEGER freq;
    LARGE_INTEGER qpc;
    freq.QuadPart = 0;
    qpc.QuadPart = 0;
    if (!QueryPerformanceFrequency(&freq) || (freq.QuadPart <= 0) || !QueryPerformanceCounter(&qpc)) {
        return (uint32_t)GetTickCount64();
    }
    uint64_t f = (uint64_t)freq.QuadPart;
    uint64_t t = (uint64_t)qpc.QuadPart;
    uint64_t ms = (t / f) * 1000ULL + ((t % f) * 1000ULL) / f;
    return (uint32_t)ms;
#else
    struct timespec ts;
    memset(&ts, 0, sizeof(ts));
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) { return 0U; }
    uint64_t ms = (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
    return (uint32_t)ms;
#endif
}

uint32_t odx_sock_generate_boot_id(void) {
    uint64_t rnd = 0ULL;
    uint64_t seed = ((uint64_t)odx_sock_now_ms() << 16U) ^ (uint64_t)odx_sock_next_seq();
#ifdef _WIN32
    LARGE_INTEGER qpc;
    qpc.QuadPart = 0;
    (void)QueryPerformanceCounter(&qpc);
    (void)BCryptGenRandom(NULL, (PUCHAR)&rnd, (ULONG)sizeof(rnd), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    seed ^= rnd ^ ((uint64_t)qpc.QuadPart << 13U) ^ ((uint64_t)GetCurrentProcessId() << 32U);
#else
    int urnd = open("/dev/urandom", O_RDONLY);
    if (urnd >= 0) {
        size_t off = 0U;
        uint8_t *rp = (uint8_t *)&rnd;
        while (off < sizeof(rnd)) {
            ssize_t r = read(urnd, rp + off, sizeof(rnd) - off);
            if (r > 0) {
                off += (size_t)r;
            } else if ((r < 0) && (errno == EINTR)) {
                continue;
            } else {
                break;
            }
        }
        (void)close(urnd);
    }
    struct timespec ts;
    memset(&ts, 0, sizeof(ts));
    (void)clock_gettime(CLOCK_MONOTONIC, &ts);
    seed ^= rnd ^ ((uint64_t)ts.tv_nsec << 17U) ^ ((uint64_t)getpid() << 32U);
#endif
    seed += 0x9E3779B97F4A7C15ULL;
    seed = (seed ^ (seed >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    seed = (seed ^ (seed >> 27U)) * 0x94D049BB133111EBULL;
    seed ^= (seed >> 31U);
    uint32_t id = (uint32_t)(seed ^ (seed >> 32U));
    return (id == 0U) ? 1U : id;
}

odx_status_t odx_sock_udp_open(odx_sock_udp_t *sock, const char *bind_ip, uint16_t bind_port) {
    if (sock == NULL) { return ODX_ERR_INVALID_ARG; }
    memset(sock, 0, sizeof(*sock));
    sock->fd = (intptr_t)-1;

    odx_native_sock_t s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == ODX_NATIVE_INVALID) { return ODX_ERR_IO; }
    if (odx_sock_set_nonblocking(s) != ODX_OK) {
        odx_sock_native_close(s);
        return ODX_ERR_IO;
    }
#ifdef _WIN32
    BOOL connreset = FALSE;
    DWORD bytes_ret = 0U;
    (void)WSAIoctl(s, SIO_UDP_CONNRESET, &connreset, (DWORD)sizeof(connreset), NULL, 0U, &bytes_ret, NULL, NULL);
#endif

    struct sockaddr_in sa;
    odx_status_t st = odx_sock_fill_ipv4(bind_ip, bind_port, &sa);
    if (st != ODX_OK) {
        odx_sock_native_close(s);
        return st;
    }
    if (bind(s, (const struct sockaddr *)&sa, (odx_socklen_t)sizeof(sa)) != 0) {
        odx_sock_native_close(s);
        return ODX_ERR_IO;
    }
    sock->fd = odx_sock_native_to_fd(s);
    sock->is_open = true;
    return ODX_OK;
}

void odx_sock_udp_close(odx_sock_udp_t *sock) {
    if (sock == NULL) { return; }
    odx_sock_native_close(odx_sock_fd_to_native(sock->fd, sock->is_open));
    sock->fd = (intptr_t)-1;
    sock->is_open = false;
    sock->has_peer = false;
}

uint16_t odx_sock_udp_local_port(const odx_sock_udp_t *sock) {
    return (sock != NULL) ? odx_sock_query_local_port(odx_sock_fd_to_native(sock->fd, sock->is_open)) : 0U;
}

odx_status_t odx_sock_udp_set_peer(odx_sock_udp_t *sock, const char *peer_ip, uint16_t peer_port) {
    if ((sock == NULL) || (peer_ip == NULL) || (peer_port == 0U)) { return ODX_ERR_INVALID_ARG; }
    struct in_addr addr;
    memset(&addr, 0, sizeof(addr));
    if (inet_pton(AF_INET, peer_ip, &addr) != 1) { return ODX_ERR_INVALID_ARG; }
    sock->peer_addr_be = addr.s_addr;
    sock->peer_port_host = peer_port;
    sock->has_peer = true;
    return ODX_OK;
}

int32_t odx_sock_udp_send(void *io_ctx, const uint8_t *frame, uint16_t len) {
    const odx_sock_udp_t *sock = (const odx_sock_udp_t *)io_ctx;
    if ((sock == NULL) || (frame == NULL) || (len == 0U)) { return (int32_t)ODX_ERR_INVALID_ARG; }
    odx_native_sock_t s = odx_sock_fd_to_native(sock->fd, sock->is_open);
    if ((s == ODX_NATIVE_INVALID) || !sock->has_peer) { return (int32_t)ODX_ERR_IO; }
    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(sock->peer_port_host);
    dst.sin_addr.s_addr = sock->peer_addr_be;

    for (;;) {
#ifdef _WIN32
        int sent = sendto(s, (const char *)frame, (int)len, 0, (const struct sockaddr *)&dst, (int)sizeof(dst));
#else
        ssize_t sent = sendto(s, frame, len, 0, (const struct sockaddr *)&dst, (socklen_t)sizeof(dst));
#endif
        if (sent >= 0) { return (int32_t)sent; }
        if (odx_sock_is_eintr()) { continue; }
        return odx_sock_would_block() ? (int32_t)ODX_ERR_TX_BUSY : (int32_t)ODX_ERR_IO;
    }
}

odx_status_t odx_sock_udp_recv(odx_sock_udp_t *sock, uint8_t *out, uint16_t cap, uint16_t *out_len) {
    if ((sock == NULL) || (out == NULL) || (cap == 0U) || (out_len == NULL)) { return ODX_ERR_INVALID_ARG; }
    *out_len = 0U;
    odx_native_sock_t s = odx_sock_fd_to_native(sock->fd, sock->is_open);
    if (s == ODX_NATIVE_INVALID) { return ODX_ERR_IO; }

    for (;;) {
#ifdef _WIN32
        int n = recvfrom(s, (char *)out, (int)cap, 0, NULL, NULL);
        if (n < 0) {
            int err = WSAGetLastError();
            if (err == WSAEINTR) { continue; }
            if (err == WSAEWOULDBLOCK) { return ODX_ERR_INCOMPLETE; }
            if ((err == WSAECONNRESET) || (err == WSAEMSGSIZE)) {
                *out_len = 0U;
                return ODX_OK;
            }
            return ODX_ERR_IO;
        }
#else
        ssize_t n = recvfrom(s, out, cap, 0, NULL, NULL);
        if (n < 0) {
            if (errno == EINTR) { continue; }
            if (odx_sock_would_block()) { return ODX_ERR_INCOMPLETE; }
            return ODX_ERR_IO;
        }
#endif
        *out_len = (uint16_t)n;
        return ODX_OK;
    }
}

odx_dgram_io_t odx_sock_dgram_io(void) {
    odx_dgram_io_t io = {odx_sock_udp_send, odx_sock_io_tick_ms, NULL};
    return io;
}

static int odx_sock_wait_step(odx_native_sock_t us, odx_native_sock_t ts, bool wait_tcp_write, uint32_t rem_ms) {
#ifdef _WIN32
    fd_set rfds;
    fd_set wfds;
    FD_ZERO(&rfds);
    FD_ZERO(&wfds);
    bool has_wfds = false;
    if (us != ODX_NATIVE_INVALID) { FD_SET(us, &rfds); }
    if (ts != ODX_NATIVE_INVALID) {
        FD_SET(ts, &rfds);
        if (wait_tcp_write) {
            FD_SET(ts, &wfds);
            has_wfds = true;
        }
    }
    struct timeval tv;
    tv.tv_sec = (long)(rem_ms / 1000U);
    tv.tv_usec = (long)((rem_ms % 1000U) * 1000U);
    return select(0, &rfds, has_wfds ? &wfds : NULL, NULL, &tv);
#else
    struct pollfd fds[2];
    nfds_t nfds = 0U;
    if (us != ODX_NATIVE_INVALID) {
        fds[nfds].fd = us;
        fds[nfds].events = POLLIN;
        fds[nfds].revents = 0;
        nfds++;
    }
    if (ts != ODX_NATIVE_INVALID) {
        fds[nfds].fd = ts;
        fds[nfds].events = (short)(POLLIN | (wait_tcp_write ? POLLOUT : 0));
        fds[nfds].revents = 0;
        nfds++;
    }
    int poll_ms = (rem_ms > (uint32_t)INT_MAX) ? INT_MAX : (int)rem_ms;
    return poll(fds, nfds, poll_ms);
#endif
}

static odx_status_t odx_sock_wait_loop(odx_native_sock_t us, odx_native_sock_t ts, bool wait_tcp_write,
                                       uint32_t timeout_ms) {
    uint32_t start_ms = odx_sock_now_ms();
    for (;;) {
        uint32_t rem_ms = 0U;
        if (timeout_ms > 0U) {
            uint32_t elapsed = odx_sock_now_ms() - start_ms;
            if (elapsed >= timeout_ms) { return ODX_OK; }
            rem_ms = timeout_ms - elapsed;
        }
        int rc = odx_sock_wait_step(us, ts, wait_tcp_write, rem_ms);
        if (rc >= 0) { return ODX_OK; }
        if (odx_sock_is_eintr()) {
            if (timeout_ms == 0U) { return ODX_OK; }
            continue;
        }
        return ODX_ERR_IO;
    }
}

odx_status_t odx_sock_wait_io(const odx_sock_udp_t *udp, const odx_sock_tcp_t *tcp, bool wait_tcp_write,
                              uint32_t timeout_ms) {
    odx_native_sock_t us = (udp != NULL) ? odx_sock_fd_to_native(udp->fd, udp->is_open) : ODX_NATIVE_INVALID;
    odx_native_sock_t ts =
        ((tcp != NULL) && tcp->connected) ? odx_sock_fd_to_native(tcp->fd, tcp->is_open) : ODX_NATIVE_INVALID;
    if ((us == ODX_NATIVE_INVALID) && (ts == ODX_NATIVE_INVALID)) { return ODX_ERR_INVALID_ARG; }
    return odx_sock_wait_loop(us, ts, wait_tcp_write, timeout_ms);
}

odx_status_t odx_sock_wait_readable(const odx_sock_udp_t *udp, const odx_sock_tcp_t *tcp, uint32_t timeout_ms) {
    return odx_sock_wait_io(udp, tcp, false, timeout_ms);
}
