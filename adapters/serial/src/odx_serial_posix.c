/* SPDX-License-Identifier: Apache-2.0 */
#ifndef _WIN32
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE
#endif
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "odx_serial_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <termios.h>
#include <unistd.h>

static speed_t odx_serial_map_baud(uint32_t baud_rate, bool *ok) {
    *ok = true;
    switch (baud_rate) {
    case 9600U:
        return B9600;
    case 19200U:
        return B19200;
    case 38400U:
        return B38400;
    case 57600U:
        return B57600;
    case 115200U:
        return B115200;
#ifdef B230400
    case 230400U:
        return B230400;
#endif
#ifdef B460800
    case 460800U:
        return B460800;
#endif
#ifdef B921600
    case 921600U:
        return B921600;
#endif
#ifdef B1000000
    case 1000000U:
        return B1000000;
#endif
#ifdef B1500000
    case 1500000U:
        return B1500000;
#endif
#ifdef B2000000
    case 2000000U:
        return B2000000;
#endif
#ifdef B3000000
    case 3000000U:
        return B3000000;
#endif
#ifdef B4000000
    case 4000000U:
        return B4000000;
#endif
    default:
        *ok = false;
        return B9600;
    }
}

static odx_status_t odx_serial_set_nonblock(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) { return ODX_ERR_IO; }
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) { return ODX_ERR_IO; }
    return ODX_OK;
}

static void odx_serial_close_fd(int fd) {
    if (fd >= 0) { (void)close(fd); }
}

static bool odx_serial_configure_termios(int fd, speed_t spd) {
    struct termios tio;
    memset(&tio, 0, sizeof(tio));
    if (tcgetattr(fd, &tio) != 0) { return false; }
    tcflag_t iflag_clear = (tcflag_t)(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON | IXOFF);
#ifdef IXANY
    iflag_clear |= (tcflag_t)IXANY;
#endif
    tio.c_iflag &= ~iflag_clear;
    tio.c_oflag &= ~(tcflag_t)OPOST;
    tio.c_lflag &= ~(tcflag_t)(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
    tcflag_t cflag_clear = (tcflag_t)(CSIZE | PARENB | CSTOPB);
#ifdef CRTSCTS
    cflag_clear |= (tcflag_t)CRTSCTS;
#endif
    tio.c_cflag &= ~cflag_clear;
    tio.c_cflag |= (tcflag_t)(CS8 | CREAD | CLOCAL);
    tio.c_cc[VMIN] = 0;
    tio.c_cc[VTIME] = 0;
    return (cfsetispeed(&tio, spd) == 0) && (cfsetospeed(&tio, spd) == 0) && (tcsetattr(fd, TCSANOW, &tio) == 0) &&
           (odx_serial_set_nonblock(fd) == ODX_OK);
}

odx_status_t odx_serial_open(odx_serial_port_t *port, const char *device_path, uint32_t baud_rate) {
    if ((port == NULL) || (device_path == NULL) || (device_path[0] == '\0') || (baud_rate == 0U)) {
        return ODX_ERR_INVALID_ARG;
    }
    odx_serial_reset_fields(port);

    bool baud_ok = false;
    speed_t spd = odx_serial_map_baud(baud_rate, &baud_ok);
    if (!baud_ok) { return ODX_ERR_INVALID_ARG; }

    int fd = open(device_path, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) { return ODX_ERR_IO; }

    if (!odx_serial_configure_termios(fd, spd)) {
        odx_serial_close_fd(fd);
        return ODX_ERR_IO;
    }

    (void)tcflush(fd, TCIOFLUSH);
    port->rx_fd = (intptr_t)fd;
    port->tx_fd = (intptr_t)fd;
    port->is_open = true;
    port->is_pipe = false;
    return ODX_OK;
}

odx_status_t odx_serial_open_pair(odx_serial_port_t *a, odx_serial_port_t *b) {
    if ((a == NULL) || (b == NULL) || (a == b)) { return ODX_ERR_INVALID_ARG; }
    odx_serial_reset_fields(a);
    odx_serial_reset_fields(b);

    int sv[2] = {-1, -1};
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) { return ODX_ERR_IO; }
#ifdef SO_NOSIGPIPE
    int one = 1;
    if ((setsockopt(sv[0], SOL_SOCKET, SO_NOSIGPIPE, &one, (socklen_t)sizeof(one)) != 0) ||
        (setsockopt(sv[1], SOL_SOCKET, SO_NOSIGPIPE, &one, (socklen_t)sizeof(one)) != 0)) {
        odx_serial_close_fd(sv[0]);
        odx_serial_close_fd(sv[1]);
        return ODX_ERR_IO;
    }
#endif
    if ((odx_serial_set_nonblock(sv[0]) != ODX_OK) || (odx_serial_set_nonblock(sv[1]) != ODX_OK)) {
        odx_serial_close_fd(sv[0]);
        odx_serial_close_fd(sv[1]);
        return ODX_ERR_IO;
    }

    a->rx_fd = (intptr_t)sv[0];
    a->tx_fd = (intptr_t)sv[0];
    a->is_open = true;
    a->is_pipe = true;

    b->rx_fd = (intptr_t)sv[1];
    b->tx_fd = (intptr_t)sv[1];
    b->is_open = true;
    b->is_pipe = true;
    return ODX_OK;
}

void odx_serial_close(odx_serial_port_t *port) {
    if (port == NULL) { return; }
    if (port->is_open) {
        int rx = (int)port->rx_fd;
        int tx = (int)port->tx_fd;
        if ((tx >= 0) && (tx != rx)) { odx_serial_close_fd(tx); }
        odx_serial_close_fd(rx);
    }
    odx_serial_reset_fields(port);
}

static ssize_t odx_serial_tx_once(const odx_serial_port_t *port, const uint8_t *data, uint16_t len) {
#ifdef MSG_NOSIGNAL
    int sflags = MSG_NOSIGNAL;
#else
    int sflags = 0;
#endif
    return port->is_pipe ? send((int)port->tx_fd, data, len, sflags) : write((int)port->tx_fd, data, len);
}

static int32_t odx_serial_write_loop(const odx_serial_port_t *port, const uint8_t *data, uint16_t len) {
    for (;;) {
        ssize_t sent = odx_serial_tx_once(port, data, len);
        if (sent >= 0) { return (int32_t)sent; }
        if (errno == EINTR) { continue; }
        return ((errno == EAGAIN) || (errno == EWOULDBLOCK)) ? 0 : (int32_t)ODX_ERR_IO;
    }
}

int32_t odx_serial_write(void *io_ctx, const uint8_t *data, uint16_t len) {
    const odx_serial_port_t *port = (const odx_serial_port_t *)io_ctx;
    if ((port == NULL) || ((len > 0U) && (data == NULL))) { return (int32_t)ODX_ERR_INVALID_ARG; }
    if (len == 0U) { return port->is_open ? 0 : (int32_t)ODX_ERR_IO; }
    if (!port->is_open || (port->tx_fd < (intptr_t)0)) { return (int32_t)ODX_ERR_IO; }
    return odx_serial_write_loop(port, data, len);
}

static odx_status_t odx_serial_read_loop(const odx_serial_port_t *port, uint8_t *out, size_t want, size_t *out_len) {
    for (;;) {
        ssize_t n = read((int)port->rx_fd, out, want);
        if (n > 0) {
            *out_len = (size_t)n;
            return ODX_OK;
        }
        if (n == 0) { return port->is_pipe ? ODX_ERR_IO : ODX_OK; }
        if (errno == EINTR) { continue; }
        return ((errno == EAGAIN) || (errno == EWOULDBLOCK)) ? ODX_OK : ODX_ERR_IO;
    }
}

odx_status_t odx_serial_read(odx_serial_port_t *port, uint8_t *out, size_t cap, size_t *out_len) {
    if ((port == NULL) || (out == NULL) || (cap == 0U) || (out_len == NULL)) { return ODX_ERR_INVALID_ARG; }
    *out_len = 0U;
    if (!port->is_open || (port->rx_fd < (intptr_t)0)) { return ODX_ERR_IO; }
    size_t want = (cap > (size_t)INT_MAX) ? (size_t)INT_MAX : cap;
    return odx_serial_read_loop(port, out, want, out_len);
}

static int odx_serial_poll_once(const odx_serial_port_t *port, bool wait_write, uint32_t rem_ms) {
    struct pollfd fds[2];
    nfds_t nfds = 1U;
    fds[0].fd = (int)port->rx_fd;
    fds[0].events = (short)(POLLIN | ((wait_write && (port->rx_fd == port->tx_fd)) ? POLLOUT : 0));
    fds[0].revents = 0;
    if (wait_write && (port->rx_fd != port->tx_fd)) {
        fds[1].fd = (int)port->tx_fd;
        fds[1].events = POLLOUT;
        fds[1].revents = 0;
        nfds = 2U;
    }
    int poll_ms = (rem_ms > (uint32_t)INT_MAX) ? INT_MAX : (int)rem_ms;
    return poll(fds, nfds, poll_ms);
}

static bool odx_serial_compute_rem_ms(uint32_t start_ms, uint32_t timeout_ms, uint32_t *rem_ms) {
    *rem_ms = 0U;
    if (timeout_ms == 0U) { return true; }
    uint32_t elapsed = odx_serial_now_ms() - start_ms;
    if (elapsed >= timeout_ms) { return false; }
    *rem_ms = timeout_ms - elapsed;
    return true;
}

static odx_status_t odx_serial_wait_loop(const odx_serial_port_t *port, bool wait_write, uint32_t timeout_ms,
                                         uint32_t start_ms) {
    for (;;) {
        uint32_t rem_ms = 0U;
        if (!odx_serial_compute_rem_ms(start_ms, timeout_ms, &rem_ms)) { return ODX_OK; }
        int rc = odx_serial_poll_once(port, wait_write, rem_ms);
        if (rc >= 0) { return ODX_OK; }
        if ((errno == EINTR) && (timeout_ms > 0U)) { continue; }
        return (errno == EINTR) ? ODX_OK : ODX_ERR_IO;
    }
}

odx_status_t odx_serial_wait_io(const odx_serial_port_t *port, bool wait_write, uint32_t timeout_ms) {
    if ((port == NULL) || !port->is_open || (port->rx_fd < (intptr_t)0) || (port->tx_fd < (intptr_t)0)) {
        return ODX_ERR_INVALID_ARG;
    }
    return odx_serial_wait_loop(port, wait_write, timeout_ms, odx_serial_now_ms());
}

#else
typedef int odx_serial_unused_tu_t;
#endif /* !_WIN32 */
