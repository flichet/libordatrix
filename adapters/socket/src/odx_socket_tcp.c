/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_socket_internal.h"
#include "ordatrix/odx_link.h"

#include <limits.h>
#include <string.h>

odx_status_t odx_sock_tcp_listen(odx_sock_tcp_listener_t *lst, const char *bind_ip, uint16_t port, int32_t backlog) {
    if (lst == NULL) { return ODX_ERR_INVALID_ARG; }
    memset(lst, 0, sizeof(*lst));
    lst->fd = (intptr_t)-1;

    odx_native_sock_t s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == ODX_NATIVE_INVALID) { return ODX_ERR_IO; }
    if (odx_sock_set_nonblocking(s) != ODX_OK) {
        odx_sock_native_close(s);
        return ODX_ERR_IO;
    }
    if (port != 0U) { odx_sock_set_reuseaddr(s); }

    struct sockaddr_in sa;
    odx_status_t st = odx_sock_fill_ipv4(bind_ip, port, &sa);
    if (st != ODX_OK) {
        odx_sock_native_close(s);
        return st;
    }
    if (bind(s, (const struct sockaddr *)&sa, (odx_socklen_t)sizeof(sa)) != 0) {
        odx_sock_native_close(s);
        return ODX_ERR_IO;
    }
    int bl = (backlog > 0) ? (int)backlog : 4;
    if (listen(s, bl) != 0) {
        odx_sock_native_close(s);
        return ODX_ERR_IO;
    }
    lst->fd = odx_sock_native_to_fd(s);
    lst->is_open = true;
    return ODX_OK;
}

uint16_t odx_sock_tcp_listener_port(const odx_sock_tcp_listener_t *lst) {
    return (lst != NULL) ? odx_sock_query_local_port(odx_sock_fd_to_native(lst->fd, lst->is_open)) : 0U;
}

static int odx_sock_tcp_wait_readable(odx_native_sock_t lfd, uint32_t rem_ms) {
#ifdef _WIN32
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(lfd, &rfds);
    struct timeval tv;
    tv.tv_sec = (long)(rem_ms / 1000U);
    tv.tv_usec = (long)((rem_ms % 1000U) * 1000U);
    return select(0, &rfds, NULL, NULL, &tv);
#else
    struct pollfd pfd;
    pfd.fd = lfd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    int poll_ms = (rem_ms > (uint32_t)INT_MAX) ? INT_MAX : (int)rem_ms;
    return poll(&pfd, 1U, poll_ms);
#endif
}

static odx_status_t odx_sock_tcp_listener_wait_loop(odx_native_sock_t lfd, uint32_t timeout_ms) {
    uint32_t start_ms = odx_sock_now_ms();
    for (;;) {
        uint32_t rem_ms = 0U;
        if (timeout_ms > 0U) {
            uint32_t elapsed = odx_sock_now_ms() - start_ms;
            if (elapsed >= timeout_ms) { return ODX_ERR_TIMEOUT; }
            rem_ms = timeout_ms - elapsed;
        }
        int rc = odx_sock_tcp_wait_readable(lfd, rem_ms);
        if (rc > 0) { return ODX_OK; }
        if (rc == 0) { return ODX_ERR_TIMEOUT; }
        if (odx_sock_is_eintr() && (timeout_ms > 0U)) { continue; }
        return odx_sock_is_eintr() ? ODX_ERR_TIMEOUT : ODX_ERR_IO;
    }
}

odx_status_t odx_sock_tcp_listener_wait(const odx_sock_tcp_listener_t *lst, uint32_t timeout_ms) {
    if (lst == NULL) { return ODX_ERR_INVALID_ARG; }
    odx_native_sock_t lfd = odx_sock_fd_to_native(lst->fd, lst->is_open);
    if (lfd == ODX_NATIVE_INVALID) { return ODX_ERR_IO; }
    return odx_sock_tcp_listener_wait_loop(lfd, timeout_ms);
}

odx_status_t odx_sock_tcp_accept(odx_sock_tcp_listener_t *lst, odx_sock_tcp_t *out_conn) {
    if ((lst == NULL) || (out_conn == NULL)) { return ODX_ERR_INVALID_ARG; }
    memset(out_conn, 0, sizeof(*out_conn));
    out_conn->fd = (intptr_t)-1;

    odx_native_sock_t lfd = odx_sock_fd_to_native(lst->fd, lst->is_open);
    if (lfd == ODX_NATIVE_INVALID) { return ODX_ERR_IO; }
    struct sockaddr_in peer_sa;
    memset(&peer_sa, 0, sizeof(peer_sa));
    odx_socklen_t peer_len = (odx_socklen_t)sizeof(peer_sa);
    odx_native_sock_t c = accept(lfd, (struct sockaddr *)&peer_sa, &peer_len);
    if (c == ODX_NATIVE_INVALID) {
#ifdef _WIN32
        int err = WSAGetLastError();
        if (odx_sock_would_block() || (err == WSAEINTR) || (err == WSAECONNRESET)) { return ODX_ERR_INCOMPLETE; }
#else
        int err = errno;
        if (odx_sock_would_block() || (err == EINTR) || (err == ECONNABORTED)) { return ODX_ERR_INCOMPLETE; }
#endif
        return ODX_ERR_IO;
    }
    if (odx_sock_set_nonblocking(c) != ODX_OK) {
        odx_sock_native_close(c);
        return ODX_ERR_IO;
    }
    odx_sock_set_tcp_opts(c);
    out_conn->fd = odx_sock_native_to_fd(c);
    out_conn->is_open = true;
    out_conn->connected = true;
    if (peer_sa.sin_family == AF_INET) {
#ifdef _WIN32
        (void)inet_ntop(AF_INET, &peer_sa.sin_addr, out_conn->peer_ip, sizeof(out_conn->peer_ip));
#else
        (void)inet_ntop(AF_INET, &peer_sa.sin_addr, out_conn->peer_ip, (socklen_t)sizeof(out_conn->peer_ip));
#endif
    }
    return ODX_OK;
}

void odx_sock_tcp_listener_close(odx_sock_tcp_listener_t *lst) {
    if (lst == NULL) { return; }
    odx_sock_native_close(odx_sock_fd_to_native(lst->fd, lst->is_open));
    lst->fd = (intptr_t)-1;
    lst->is_open = false;
}

static odx_native_sock_t odx_sock_tcp_open_nonblock(const struct sockaddr_in *sa) {
    (void)sa;
    odx_native_sock_t s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == ODX_NATIVE_INVALID) { return ODX_NATIVE_INVALID; }
    if (odx_sock_set_nonblocking(s) != ODX_OK) {
        odx_sock_native_close(s);
        return ODX_NATIVE_INVALID;
    }
    odx_sock_set_tcp_opts(s);
    return s;
}

static odx_status_t odx_sock_tcp_finish_connect(odx_sock_tcp_t *sock, int rc, uint32_t timeout_ms) {
    if (rc == 0) {
        sock->connected = true;
        return ODX_OK;
    }
    if (!odx_sock_would_block() && !odx_sock_is_eintr()) {
        odx_sock_tcp_close(sock);
        return ODX_ERR_IO;
    }
    sock->connecting = true;
    if (timeout_ms == 0U) { return ODX_ERR_INCOMPLETE; }
    odx_status_t pst = odx_sock_tcp_poll_connect(sock, timeout_ms);
    if (pst != ODX_OK) { odx_sock_tcp_close(sock); }
    return pst;
}

odx_status_t odx_sock_tcp_connect(odx_sock_tcp_t *sock, const char *host_ip, uint16_t port, uint32_t timeout_ms) {
    if ((sock == NULL) || (host_ip == NULL) || (host_ip[0] == '\0') || (port == 0U)) { return ODX_ERR_INVALID_ARG; }
    memset(sock, 0, sizeof(*sock));
    sock->fd = (intptr_t)-1;

    struct sockaddr_in sa;
    if (odx_sock_fill_ipv4(host_ip, port, &sa) != ODX_OK) { return ODX_ERR_INVALID_ARG; }
    odx_native_sock_t s = odx_sock_tcp_open_nonblock(&sa);
    if (s == ODX_NATIVE_INVALID) { return ODX_ERR_IO; }

    int rc = connect(s, (const struct sockaddr *)&sa, (odx_socklen_t)sizeof(sa));
    sock->fd = odx_sock_native_to_fd(s);
    sock->is_open = true;
    (void)inet_ntop(AF_INET, &sa.sin_addr, sock->peer_ip, (odx_socklen_t)sizeof(sock->peer_ip));
    return odx_sock_tcp_finish_connect(sock, rc, timeout_ms);
}

static int odx_sock_tcp_wait_writable(odx_sock_tcp_t *sock, odx_native_sock_t s, uint32_t rem_ms, bool *closed_err) {
    *closed_err = false;
#ifdef _WIN32
    (void)sock;
    fd_set wfds;
    fd_set efds;
    FD_ZERO(&wfds);
    FD_ZERO(&efds);
    FD_SET(s, &wfds);
    FD_SET(s, &efds);
    struct timeval tv;
    tv.tv_sec = (long)(rem_ms / 1000U);
    tv.tv_usec = (long)((rem_ms % 1000U) * 1000U);
    return select(0, NULL, &wfds, &efds, &tv);
#else
    struct pollfd pfd;
    pfd.fd = s;
    pfd.events = POLLOUT;
    pfd.revents = 0;
    int poll_ms = (rem_ms > (uint32_t)INT_MAX) ? INT_MAX : (int)rem_ms;
    int sel = poll(&pfd, 1U, poll_ms);
    if ((sel > 0) && ((pfd.revents & POLLNVAL) != 0)) {
        odx_sock_tcp_close(sock);
        *closed_err = true;
    }
    return sel;
#endif
}

static odx_status_t odx_sock_tcp_poll_wait_loop(odx_sock_tcp_t *sock, odx_native_sock_t s, uint32_t timeout_ms,
                                                int *out_sel) {
    uint32_t start_ms = odx_sock_now_ms();
    for (;;) {
        uint32_t rem_ms = 0U;
        if (timeout_ms > 0U) {
            uint32_t elapsed = odx_sock_now_ms() - start_ms;
            if (elapsed >= timeout_ms) { return ODX_ERR_TIMEOUT; }
            rem_ms = timeout_ms - elapsed;
        }
        bool closed_err = false;
        int sel = odx_sock_tcp_wait_writable(sock, s, rem_ms, &closed_err);
        if (closed_err) { return ODX_ERR_IO; }
        if (sel >= 0) {
            *out_sel = sel;
            return ODX_OK;
        }
        if (odx_sock_is_eintr() && (timeout_ms > 0U)) { continue; }
        if (odx_sock_is_eintr()) { return ODX_ERR_INCOMPLETE; }
        odx_sock_tcp_close(sock);
        return ODX_ERR_IO;
    }
}

odx_status_t odx_sock_tcp_poll_connect(odx_sock_tcp_t *sock, uint32_t timeout_ms) {
    if (sock == NULL) { return ODX_ERR_INVALID_ARG; }
    if (sock->connected) { return ODX_OK; }
    odx_native_sock_t s = odx_sock_fd_to_native(sock->fd, sock->is_open);
    if ((s == ODX_NATIVE_INVALID) || !sock->connecting) { return ODX_ERR_IO; }

    int sel = 0;
    odx_status_t wst = odx_sock_tcp_poll_wait_loop(sock, s, timeout_ms, &sel);
    if (wst != ODX_OK) { return wst; }
    if (sel == 0) { return (timeout_ms > 0U) ? ODX_ERR_TIMEOUT : ODX_ERR_INCOMPLETE; }

    int so_err = 0;
    odx_socklen_t opt_len = (odx_socklen_t)sizeof(so_err);
#ifdef _WIN32
    int gs = getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&so_err, &opt_len);
#else
    int gs = getsockopt(s, SOL_SOCKET, SO_ERROR, &so_err, &opt_len);
#endif
    if ((gs != 0) || (so_err != 0)) {
        odx_sock_tcp_close(sock);
        return ODX_ERR_IO;
    }
    sock->connecting = false;
    sock->connected = true;
    return ODX_OK;
}

static int32_t odx_sock_native_send(odx_native_sock_t s, const uint8_t *data, uint16_t len) {
#ifdef _WIN32
    return (int32_t)send(s, (const char *)data, (int)len, 0);
#elif defined(MSG_NOSIGNAL)
    return (int32_t)send(s, data, len, MSG_NOSIGNAL);
#else
    return (int32_t)send(s, data, len, 0);
#endif
}

static int32_t odx_sock_tcp_send_loop(odx_native_sock_t s, const uint8_t *data, uint16_t len) {
    for (;;) {
        int32_t sent = odx_sock_native_send(s, data, len);
        if (sent >= 0) { return sent; }
        if (odx_sock_is_eintr()) { continue; }
        return odx_sock_would_block() ? 0 : (int32_t)ODX_ERR_IO;
    }
}

int32_t odx_sock_tcp_send(void *io_ctx, const uint8_t *data, uint16_t len) {
    const odx_sock_tcp_t *sock = (const odx_sock_tcp_t *)io_ctx;
    if ((sock == NULL) || ((len > 0U) && (data == NULL))) { return (int32_t)ODX_ERR_INVALID_ARG; }
    if (len == 0U) { return 0; }
    odx_native_sock_t s = odx_sock_fd_to_native(sock->fd, sock->is_open);
    if ((s == ODX_NATIVE_INVALID) || !sock->connected) { return (int32_t)ODX_ERR_IO; }
    return odx_sock_tcp_send_loop(s, data, len);
}

static ptrdiff_t odx_sock_native_recv(odx_native_sock_t s, uint8_t *out, size_t bounded) {
#ifdef _WIN32
    return (ptrdiff_t)recv(s, (char *)out, (int)bounded, 0);
#else
    return (ptrdiff_t)recv(s, out, bounded, 0);
#endif
}

static odx_status_t odx_sock_tcp_recv_loop(odx_sock_tcp_t *sock, odx_native_sock_t s, uint8_t *out, size_t bounded,
                                           size_t *out_len) {
    for (;;) {
        ptrdiff_t n = odx_sock_native_recv(s, out, bounded);
        if (n > 0) {
            *out_len = (size_t)n;
            return ODX_OK;
        }
        if (n == 0) {
            sock->connected = false;
            return ODX_ERR_IO;
        }
        if (odx_sock_is_eintr()) { continue; }
        if (odx_sock_would_block()) { return ODX_OK; }
        sock->connected = false;
        return ODX_ERR_IO;
    }
}

odx_status_t odx_sock_tcp_recv(odx_sock_tcp_t *sock, uint8_t *out, size_t cap, size_t *out_len) {
    if ((sock == NULL) || (out == NULL) || (cap == 0U) || (out_len == NULL)) { return ODX_ERR_INVALID_ARG; }
    *out_len = 0U;
    odx_native_sock_t s = odx_sock_fd_to_native(sock->fd, sock->is_open);
    if ((s == ODX_NATIVE_INVALID) || !sock->connected) { return ODX_ERR_IO; }
    size_t bounded = (cap > (size_t)INT_MAX) ? (size_t)INT_MAX : cap;
    return odx_sock_tcp_recv_loop(sock, s, out, bounded, out_len);
}

void odx_sock_tcp_close(odx_sock_tcp_t *sock) {
    if (sock == NULL) { return; }
    odx_sock_native_close(odx_sock_fd_to_native(sock->fd, sock->is_open));
    sock->fd = (intptr_t)-1;
    sock->is_open = false;
    sock->connected = false;
    sock->connecting = false;
    sock->peer_ip[0] = '\0';
}

bool odx_sock_tcp_is_connected(const odx_sock_tcp_t *sock) {
    return (sock != NULL) && sock->is_open && sock->connected && (sock->fd != (intptr_t)-1);
}

const char *odx_sock_tcp_peer_ip(const odx_sock_tcp_t *sock) {
    if ((sock == NULL) || !sock->is_open || (sock->peer_ip[0] == '\0')) { return ""; }
    return sock->peer_ip;
}

odx_pipe_io_t odx_sock_pipe_io(void) {
    odx_pipe_io_t io = {odx_sock_tcp_send, odx_sock_io_tick_ms, NULL};
    return io;
}

static int32_t odx_sock_tr_send_fast(void *ctx, const uint8_t *frame, uint16_t len) {
    const odx_sock_transport_t *t = (const odx_sock_transport_t *)ctx;
    if ((t == NULL) || (t->udp == NULL) || !t->udp->is_open) { return (int32_t)ODX_ERR_IO; }
    return odx_sock_udp_send(t->udp, frame, len);
}

static int32_t odx_sock_tr_send_reliable(void *ctx, const uint8_t *data, uint16_t len) {
    const odx_sock_transport_t *t = (const odx_sock_transport_t *)ctx;
    if ((t == NULL) || (t->tcp == NULL) || !odx_sock_tcp_is_connected(t->tcp)) { return (int32_t)ODX_ERR_IO; }
    return odx_sock_tcp_send(t->tcp, data, len);
}

static bool odx_sock_tr_is_ready(void *ctx) {
    const odx_sock_transport_t *t = (const odx_sock_transport_t *)ctx;
    if (t == NULL) { return false; }
    if (t->tcp != NULL) { return odx_sock_tcp_is_connected(t->tcp); }
    return (t->udp != NULL) && t->udp->is_open;
}

static odx_status_t odx_sock_tr_poll_udp(const odx_sock_transport_t *t, odx_link_t *link, uint8_t *rx_buf, uint16_t cap,
                                         uint32_t now_ms) {
    if ((t->udp == NULL) || !t->udp->is_open) { return ODX_OK; }
    for (int iter = 0; iter < 64; ++iter) {
        uint16_t ulen = 0U;
        odx_status_t ust = odx_sock_udp_recv(t->udp, rx_buf, cap, &ulen);
        if (ust == ODX_OK) {
            if (ulen > 0U) { (void)odx_link_feed_dgram(link, rx_buf, ulen, now_ms); }
        } else {
            return (ust != ODX_ERR_INCOMPLETE) ? ust : ODX_OK;
        }
    }
    return ODX_OK;
}

static odx_status_t odx_sock_tr_poll_tcp(const odx_sock_transport_t *t, odx_link_t *link, uint8_t *rx_buf, size_t cap) {
    if ((t->tcp == NULL) || !odx_sock_tcp_is_connected(t->tcp)) { return ODX_OK; }
    for (int iter = 0; iter < 64; ++iter) {
        size_t got = 0U;
        odx_status_t tst = odx_sock_tcp_recv(t->tcp, rx_buf, cap, &got);
        if (tst != ODX_OK) { return tst; }
        if (got == 0U) { break; }
        odx_status_t fst = odx_link_feed_bytes(link, rx_buf, got);
        if (fst != ODX_OK) { return fst; }
    }
    return ODX_OK;
}

static int32_t odx_sock_tr_poll(void *ctx, void *link_ptr, uint32_t now_ms) {
    const odx_sock_transport_t *t = (const odx_sock_transport_t *)ctx;
    odx_link_t *link = (odx_link_t *)link_ptr;
    if ((t == NULL) || (link == NULL)) { return (int32_t)ODX_ERR_INVALID_ARG; }
    uint8_t rx_buf[ODX_MAX_FRAME_SIZE];
    odx_status_t res = odx_sock_tr_poll_udp(t, link, rx_buf, (uint16_t)sizeof(rx_buf), now_ms);
    odx_status_t tst = odx_sock_tr_poll_tcp(t, link, rx_buf, sizeof(rx_buf));
    return (tst != ODX_OK) ? (int32_t)tst : (int32_t)res;
}

odx_transport_t odx_sock_transport(void) {
    odx_transport_t tr = {
        odx_sock_tr_send_fast, odx_sock_tr_send_reliable,      odx_sock_tr_poll, odx_sock_io_tick_ms, NULL,
        odx_sock_tr_is_ready,  ODX_TRANSPORT_CAP_RELIABLE_PIPE};
    return tr;
}
