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
#endif

#include "odx_serial_internal.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#else
#include <fcntl.h>
#include <stdatomic.h>
#include <time.h>
#include <unistd.h>
#endif

#include "ordatrix/odx_link.h"

static uint32_t odx_serial_next_seq(void) {
#ifdef _WIN32
    static volatile LONG g_serial_boot_seq = 0;
    return (uint32_t)InterlockedIncrement(&g_serial_boot_seq);
#else
    static atomic_uint_fast32_t g_serial_boot_seq = 0U;
    return (uint32_t)(atomic_fetch_add_explicit(&g_serial_boot_seq, 1U, memory_order_relaxed) + 1U);
#endif
}

void odx_serial_reset_fields(odx_serial_port_t *port) {
    port->rx_fd = (intptr_t)-1;
    port->tx_fd = (intptr_t)-1;
    port->is_open = false;
    port->is_pipe = false;
}

uint32_t odx_serial_now_ms(void) {
#ifdef _WIN32
    LARGE_INTEGER freq;
    LARGE_INTEGER cnt;
    if (!QueryPerformanceFrequency(&freq) || !QueryPerformanceCounter(&cnt) || (freq.QuadPart <= 0) ||
        (cnt.QuadPart < 0)) {
        return 0U;
    }
    uint64_t f = (uint64_t)freq.QuadPart;
    uint64_t c = (uint64_t)cnt.QuadPart;
    uint64_t q = c / f;
    uint64_t r = c % f;
    return (uint32_t)((q * 1000ULL) + ((r * 1000ULL) / f));
#else
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) { return 0U; }
    uint64_t ms = ((uint64_t)ts.tv_sec * 1000ULL) + ((uint64_t)ts.tv_nsec / 1000000ULL);
    return (uint32_t)ms;
#endif
}

static uint32_t odx_serial_io_tick_ms(void *io_ctx) {
    (void)io_ctx;
    return odx_serial_now_ms();
}

uint32_t odx_serial_generate_boot_id(void) {
    uint32_t val = 0U;
#ifdef _WIN32
    if (BCryptGenRandom(NULL, (PUCHAR)&val, (ULONG)sizeof(val), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        val = (uint32_t)GetCurrentProcessId() ^ (uint32_t)GetCurrentThreadId();
    }
#else
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd >= 0) {
        ssize_t got = read(fd, &val, sizeof(val));
        (void)close(fd);
        if (got != (ssize_t)sizeof(val)) { val ^= (uint32_t)getpid(); }
    } else {
        val = (uint32_t)getpid();
    }
#endif
    val ^= odx_serial_now_ms() ^ (odx_serial_next_seq() * 2654435761U);
    return (val != 0U) ? val : 1U;
}

bool odx_serial_is_open(const odx_serial_port_t *port) {
#ifdef _WIN32
    return (port != NULL) && port->is_open && (port->rx_fd != (intptr_t)-1) && (port->rx_fd != (intptr_t)0) &&
           (port->tx_fd != (intptr_t)-1) && (port->tx_fd != (intptr_t)0);
#else
    return (port != NULL) && port->is_open && (port->rx_fd >= (intptr_t)0) && (port->tx_fd >= (intptr_t)0);
#endif
}

odx_pipe_io_t odx_serial_pipe_io(void) {
    odx_pipe_io_t io = {odx_serial_write, odx_serial_io_tick_ms, NULL};
    return io;
}

static bool odx_serial_tr_is_ready(void *ctx) { return odx_serial_is_open((const odx_serial_port_t *)ctx); }

static int32_t odx_serial_tr_poll(void *ctx, void *link_ptr, uint32_t now_ms) {
    (void)now_ms;
    odx_serial_port_t *port = (odx_serial_port_t *)ctx;
    odx_link_t *link = (odx_link_t *)link_ptr;
    if ((port == NULL) || (link == NULL)) { return (int32_t)ODX_ERR_INVALID_ARG; }
    if (!odx_serial_is_open(port)) { return (int32_t)ODX_ERR_IO; }
    uint8_t rx_buf[512];
    for (int iter = 0; iter < 64; ++iter) {
        size_t got = 0U;
        odx_status_t st = odx_serial_read(port, rx_buf, sizeof(rx_buf), &got);
        if (st != ODX_OK) {
            if (st == ODX_ERR_IO) { odx_serial_close(port); }
            return (int32_t)st;
        }
        if (got == 0U) { break; }
        st = odx_link_feed_bytes(link, rx_buf, got);
        if (st != ODX_OK) { return (int32_t)st; }
    }
    return (int32_t)ODX_OK;
}

odx_transport_t odx_serial_transport(void) {
    odx_transport_t tr = {NULL, odx_serial_write,       odx_serial_tr_poll,    odx_serial_io_tick_ms,
                          NULL, odx_serial_tr_is_ready, ODX_TRANSPORT_CAP_NONE};
    return tr;
}
