/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_serial_internal.h"

#ifdef _WIN32

#include <stdio.h>
#include <string.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

static HANDLE odx_serial_fd_to_handle(intptr_t fd, bool is_open) {
    if (!is_open || (fd == (intptr_t)-1) || (fd == (intptr_t)0)) { return INVALID_HANDLE_VALUE; }
    return (HANDLE)fd;
}

static void odx_serial_close_handle(HANDLE h) {
    if ((h != INVALID_HANDLE_VALUE) && (h != NULL)) { (void)CloseHandle(h); }
}

static bool odx_serial_is_bare_com_name(const char *path) {
    if ((path[0] != 'C') && (path[0] != 'c')) { return false; }
    if ((path[1] != 'O') && (path[1] != 'o')) { return false; }
    if ((path[2] != 'M') && (path[2] != 'm')) { return false; }
    if ((path[3] < '0') || (path[3] > '9')) { return false; }
    for (size_t i = 4U; path[i] != '\0'; ++i) {
        if ((path[i] < '0') || (path[i] > '9')) { return false; }
    }
    return true;
}

odx_status_t odx_serial_open(odx_serial_port_t *port, const char *device_path, uint32_t baud_rate) {
    if ((port == NULL) || (device_path == NULL) || (device_path[0] == '\0') || (baud_rate == 0U)) {
        return ODX_ERR_INVALID_ARG;
    }
    odx_serial_reset_fields(port);

    char norm_path[260];
    const char *open_path = device_path;
    if (odx_serial_is_bare_com_name(device_path)) {
        int written = snprintf(norm_path, sizeof(norm_path), "\\\\.\\%s", device_path);
        if ((written <= 0) || ((size_t)written >= sizeof(norm_path))) { return ODX_ERR_INVALID_ARG; }
        open_path = norm_path;
    }

    HANDLE h =
        CreateFileA(open_path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) { return ODX_ERR_IO; }

    DCB dcb;
    memset(&dcb, 0, sizeof(dcb));
    dcb.DCBlength = (DWORD)sizeof(dcb);
    if (!GetCommState(h, &dcb)) {
        odx_serial_close_handle(h);
        return ODX_ERR_IO;
    }
    dcb.BaudRate = (DWORD)baud_rate;
    dcb.ByteSize = 8;
    dcb.Parity = NOPARITY;
    dcb.StopBits = ONESTOPBIT;
    dcb.fBinary = TRUE;
    dcb.fParity = FALSE;
    dcb.fOutxCtsFlow = FALSE;
    dcb.fOutxDsrFlow = FALSE;
    dcb.fDtrControl = DTR_CONTROL_ENABLE;
    dcb.fRtsControl = RTS_CONTROL_ENABLE;
    dcb.fOutX = FALSE;
    dcb.fInX = FALSE;
    dcb.fNull = FALSE;
    dcb.fAbortOnError = FALSE;
    dcb.fDsrSensitivity = FALSE;
    dcb.fErrorChar = FALSE;
    if (!SetCommState(h, &dcb)) {
        odx_serial_close_handle(h);
        return ODX_ERR_IO;
    }
    (void)SetupComm(h, 65536U, 65536U);

    COMMTIMEOUTS to;
    memset(&to, 0, sizeof(to));
    to.ReadIntervalTimeout = MAXDWORD;
    to.ReadTotalTimeoutMultiplier = 0;
    to.ReadTotalTimeoutConstant = 0;
    to.WriteTotalTimeoutMultiplier = 0;
    to.WriteTotalTimeoutConstant = 1;
    if (!SetCommTimeouts(h, &to)) {
        odx_serial_close_handle(h);
        return ODX_ERR_IO;
    }

    (void)PurgeComm(h, PURGE_RXCLEAR | PURGE_TXCLEAR);
    port->rx_fd = (intptr_t)h;
    port->tx_fd = (intptr_t)h;
    port->is_open = true;
    port->is_pipe = false;
    return ODX_OK;
}

odx_status_t odx_serial_open_pair(odx_serial_port_t *a, odx_serial_port_t *b) {
    if ((a == NULL) || (b == NULL) || (a == b)) { return ODX_ERR_INVALID_ARG; }
    odx_serial_reset_fields(a);
    odx_serial_reset_fields(b);

    HANDLE a_rx = NULL;
    HANDLE a_tx = NULL;
    HANDLE b_rx = NULL;
    HANDLE b_tx = NULL;
    if (!CreatePipe(&a_rx, &b_tx, NULL, 65536U) || !CreatePipe(&b_rx, &a_tx, NULL, 65536U)) {
        odx_serial_close_handle(a_rx);
        odx_serial_close_handle(b_tx);
        odx_serial_close_handle(b_rx);
        odx_serial_close_handle(a_tx);
        return ODX_ERR_IO;
    }

    DWORD nowait = PIPE_NOWAIT;
    if (!SetNamedPipeHandleState(a_rx, &nowait, NULL, NULL) || !SetNamedPipeHandleState(b_rx, &nowait, NULL, NULL) ||
        !SetNamedPipeHandleState(a_tx, &nowait, NULL, NULL) || !SetNamedPipeHandleState(b_tx, &nowait, NULL, NULL)) {
        odx_serial_close_handle(a_rx);
        odx_serial_close_handle(b_tx);
        odx_serial_close_handle(b_rx);
        odx_serial_close_handle(a_tx);
        return ODX_ERR_IO;
    }

    a->rx_fd = (intptr_t)a_rx;
    a->tx_fd = (intptr_t)a_tx;
    a->is_open = true;
    a->is_pipe = true;

    b->rx_fd = (intptr_t)b_rx;
    b->tx_fd = (intptr_t)b_tx;
    b->is_open = true;
    b->is_pipe = true;
    return ODX_OK;
}

void odx_serial_close(odx_serial_port_t *port) {
    if (port == NULL) { return; }
    HANDLE rx = odx_serial_fd_to_handle(port->rx_fd, port->is_open);
    HANDLE tx = odx_serial_fd_to_handle(port->tx_fd, port->is_open);
    if ((tx != INVALID_HANDLE_VALUE) && (tx != rx)) { odx_serial_close_handle(tx); }
    odx_serial_close_handle(rx);
    odx_serial_reset_fields(port);
}

int32_t odx_serial_write(void *io_ctx, const uint8_t *data, uint16_t len) {
    const odx_serial_port_t *port = (const odx_serial_port_t *)io_ctx;
    if ((port == NULL) || ((len > 0U) && (data == NULL))) { return (int32_t)ODX_ERR_INVALID_ARG; }
    if (len == 0U) { return port->is_open ? 0 : (int32_t)ODX_ERR_IO; }
    HANDLE h = odx_serial_fd_to_handle(port->tx_fd, port->is_open);
    if (h == INVALID_HANDLE_VALUE) { return (int32_t)ODX_ERR_IO; }

    DWORD written = 0U;
    if (WriteFile(h, data, (DWORD)len, &written, NULL)) { return (int32_t)written; }
    DWORD err = GetLastError();
    if ((err == ERROR_IO_PENDING) || (err == ERROR_MORE_DATA) || (err == ERROR_TIMEOUT) || (err == ERROR_SEM_TIMEOUT)) {
        return (int32_t)written;
    }
    return (int32_t)ODX_ERR_IO;
}

odx_status_t odx_serial_read(odx_serial_port_t *port, uint8_t *out, size_t cap, size_t *out_len) {
    if ((port == NULL) || (out == NULL) || (cap == 0U) || (out_len == NULL)) { return ODX_ERR_INVALID_ARG; }
    *out_len = 0U;
    HANDLE h = odx_serial_fd_to_handle(port->rx_fd, port->is_open);
    if (h == INVALID_HANDLE_VALUE) { return ODX_ERR_IO; }

    DWORD avail = 0U;
    if (port->is_pipe) {
        if (!PeekNamedPipe(h, NULL, 0, NULL, &avail, NULL)) { return ODX_ERR_IO; }
    } else {
        DWORD errs = 0U;
        COMSTAT st;
        memset(&st, 0, sizeof(st));
        if (!ClearCommError(h, &errs, &st)) { return ODX_ERR_IO; }
        avail = st.cbInQue;
    }

    if (avail == 0U) { return ODX_OK; }

    size_t want = (cap > (size_t)UINT32_MAX) ? (size_t)UINT32_MAX : cap;
    if ((size_t)avail < want) { want = (size_t)avail; }
    DWORD got = 0U;
    if (!ReadFile(h, out, (DWORD)want, &got, NULL)) {
        DWORD err = GetLastError();
        if (err == ERROR_NO_DATA) { return ODX_OK; }
        return ODX_ERR_IO;
    }
    *out_len = (size_t)got;
    return ODX_OK;
}

static bool odx_serial_win_ready(const odx_serial_port_t *port, bool wait_write, bool *out_err) {
    *out_err = false;
    HANDLE rx = odx_serial_fd_to_handle(port->rx_fd, port->is_open);
    if (rx == INVALID_HANDLE_VALUE) {
        *out_err = true;
        return false;
    }
    if (port->is_pipe) {
        DWORD avail = 0U;
        if (!PeekNamedPipe(rx, NULL, 0, NULL, &avail, NULL)) { return true; }
        if (avail > 0U) { return true; }
        (void)wait_write;
        return false;
    }
    DWORD errs = 0U;
    COMSTAT st;
    memset(&st, 0, sizeof(st));
    if (!ClearCommError(rx, &errs, &st)) {
        *out_err = true;
        return false;
    }
    if (st.cbInQue > 0U) { return true; }
    return wait_write && (st.cbOutQue == 0U);
}

odx_status_t odx_serial_wait_io(const odx_serial_port_t *port, bool wait_write, uint32_t timeout_ms) {
    if ((port == NULL) || !port->is_open || (port->rx_fd == (intptr_t)-1) || (port->rx_fd == (intptr_t)0) ||
        (port->tx_fd == (intptr_t)-1) || (port->tx_fd == (intptr_t)0)) {
        return ODX_ERR_INVALID_ARG;
    }
    uint32_t start_ms = odx_serial_now_ms();
    for (;;) {
        bool io_err = false;
        if (odx_serial_win_ready(port, wait_write, &io_err)) { return ODX_OK; }
        if (io_err) { return ODX_ERR_IO; }
        if (timeout_ms == 0U) { return ODX_OK; }
        if (port->is_pipe && wait_write) {
            (void)SwitchToThread();
            bool re_err = false;
            if (odx_serial_win_ready(port, wait_write, &re_err)) { return ODX_OK; }
            if (re_err) { return ODX_ERR_IO; }
            Sleep(1U);
            return ODX_OK;
        }
        uint32_t elapsed = odx_serial_now_ms() - start_ms;
        if (elapsed >= timeout_ms) { return ODX_OK; }
        Sleep(1U);
    }
}

#else
typedef int odx_serial_unused_tu_t;
#endif /* _WIN32 */
