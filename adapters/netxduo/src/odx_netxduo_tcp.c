/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_netxduo.h"

#include <string.h>

#ifndef NX_UPPER_BOUND_ERROR
#define NX_UPPER_BOUND_ERROR 0x1EU
#endif
#ifndef NX_WINDOW_OVERFLOW
#define NX_WINDOW_OVERFLOW 0x39U
#endif
#ifndef NX_CONNECTION_PENDING
#define NX_CONNECTION_PENDING 0x49U
#endif

static void odx_netxduo_latch_peer(odx_netxduo_t *nx);

static void odx_netxduo_tcp_listen_cb(NX_TCP_SOCKET *socket_ptr, UINT port) {
    (void)port;
    if (socket_ptr == NULL) { return; }
    odx_netxduo_invoke_wake((const odx_netxduo_t *)socket_ptr->nx_tcp_socket_reserved_ptr);
}

static void odx_netxduo_tcp_disconnect_cb(NX_TCP_SOCKET *socket_ptr) {
    if (socket_ptr == NULL) { return; }
    odx_netxduo_invoke_wake((const odx_netxduo_t *)socket_ptr->nx_tcp_socket_reserved_ptr);
}

static void odx_netxduo_tcp_rx_notify_cb(NX_TCP_SOCKET *socket_ptr) {
    if (socket_ptr == NULL) { return; }
    odx_netxduo_invoke_wake((const odx_netxduo_t *)socket_ptr->nx_tcp_socket_reserved_ptr);
}

static uint32_t odx_netxduo_now_ms(const odx_netxduo_t *nx) {
    return ((nx != NULL) && (nx->cfg.get_tick_ms != NULL)) ? nx->cfg.get_tick_ms(nx->cfg.tick_ctx) : 0U;
}

static void odx_netxduo_tcp_mark_connected(odx_netxduo_t *nx) {
    nx->tcp_connected = true;
    nx->tcp_state = ODX_NETXDUO_TCP_CONNECTED;
    nx->stats.tcp_reconnects++;
    odx_netxduo_latch_peer(nx);
}

static odx_status_t odx_netxduo_tcp_setup_client(odx_netxduo_t *nx) {
    UINT bport = nx->cfg.tcp_port;
    if (nx_tcp_client_socket_bind(&nx->tcp_sock, bport, NX_NO_WAIT) != NX_SUCCESS) {
        odx_netxduo_tcp_teardown(nx);
        return ODX_ERR_IO;
    }
    nx->tcp_bound = true;
    UINT rport = (nx->cfg.remote_tcp_port > 0U) ? nx->cfg.remote_tcp_port : ODX_NETXDUO_DEFAULT_PORT;
    UINT crc = nx_tcp_client_socket_connect(&nx->tcp_sock, nx->cfg.remote_ip, rport, NX_NO_WAIT);
    if (crc == NX_SUCCESS) {
        odx_netxduo_tcp_mark_connected(nx);
    } else if (crc == NX_IN_PROGRESS) {
        nx->tcp_state = ODX_NETXDUO_TCP_CONNECTING;
        nx->connect_start_ms = odx_netxduo_now_ms(nx);
    } else {
        nx->tcp_state = ODX_NETXDUO_TCP_IDLE;
    }
    return ODX_OK;
}

odx_status_t odx_netxduo_tcp_setup(odx_netxduo_t *nx) {
    ULONG win = (nx->cfg.tcp_window_size > 0UL) ? nx->cfg.tcp_window_size : 4096UL;
    UINT q = (nx->cfg.tcp_listen_queue > 0U) ? nx->cfg.tcp_listen_queue : 4U;
    UINT lport = (nx->cfg.tcp_port > 0U) ? nx->cfg.tcp_port : ODX_NETXDUO_DEFAULT_PORT;
    const char *sname = "odx_tcp";
    if (nx_tcp_socket_create(nx->cfg.ip, &nx->tcp_sock, (CHAR *)(uintptr_t)sname, NX_IP_NORMAL, NX_FRAGMENT_OKAY, 64UL,
                             win, NX_NULL, odx_netxduo_tcp_disconnect_cb) != NX_SUCCESS) {
        return ODX_ERR_IO;
    }
    nx->tcp_created = true;
    nx->tcp_sock.nx_tcp_socket_reserved_ptr = nx;
    (void)nx_tcp_socket_receive_notify(&nx->tcp_sock, odx_netxduo_tcp_rx_notify_cb);

    if (nx->cfg.role == ODX_NETXDUO_ROLE_SERVER) {
        if (nx_tcp_server_socket_listen(nx->cfg.ip, lport, &nx->tcp_sock, q, odx_netxduo_tcp_listen_cb) != NX_SUCCESS) {
            odx_netxduo_tcp_teardown(nx);
            return ODX_ERR_IO;
        }
        nx->tcp_listening = true;
        nx->tcp_state = ODX_NETXDUO_TCP_LISTENING;
        return ODX_OK;
    }
    return odx_netxduo_tcp_setup_client(nx);
}

void odx_netxduo_tcp_teardown(odx_netxduo_t *nx) {
    if ((nx == NULL) || !nx->tcp_created) { return; }
    if (nx->tcp_connected || (nx->tcp_state == ODX_NETXDUO_TCP_CONNECTING)) {
        (void)nx_tcp_socket_disconnect(&nx->tcp_sock, NX_NO_WAIT);
        nx->tcp_connected = false;
    }
    if (nx->cfg.role == ODX_NETXDUO_ROLE_SERVER) {
        UINT lport = (nx->cfg.tcp_port > 0U) ? nx->cfg.tcp_port : ODX_NETXDUO_DEFAULT_PORT;
        (void)nx_tcp_server_socket_unaccept(&nx->tcp_sock);
        if (nx->tcp_listening) {
            (void)nx_tcp_server_socket_unlisten(nx->cfg.ip, lport);
            nx->tcp_listening = false;
        }
    } else if (nx->tcp_bound) {
        (void)nx_tcp_client_socket_unbind(&nx->tcp_sock);
        nx->tcp_bound = false;
    }
    (void)nx_tcp_socket_delete(&nx->tcp_sock);
    nx->tcp_created = false;
    nx->tcp_state = ODX_NETXDUO_TCP_IDLE;
}

static void odx_netxduo_latch_peer(odx_netxduo_t *nx) {
    ULONG pip = 0UL;
    ULONG pport = 0UL;
    if (nx_tcp_socket_peer_info_get(&nx->tcp_sock, &pip, &pport) == NX_SUCCESS) {
        if (pip != 0UL) { nx->peer_ip = pip; }
        if ((nx->peer_udp_port == 0U) && (nx->cfg.remote_udp_port != 0U)) {
            nx->peer_udp_port = nx->cfg.remote_udp_port;
        }
    }
}

static void odx_netxduo_handle_disconnect(odx_netxduo_t *nx, odx_link_t *link) {
    odx_netxduo_tcp_drain_rx(nx, link);
    nx->tcp_connected = false;
    nx->stats.tcp_disconnects++;
    if (nx->cfg.role == ODX_NETXDUO_ROLE_SERVER) {
        nx->peer_ip = 0UL;
        nx->peer_udp_port = nx->cfg.remote_udp_port;
    } else {
        nx->peer_udp_port = (nx->cfg.remote_udp_port > 0U) ? nx->cfg.remote_udp_port : nx->cfg.remote_tcp_port;
    }
    if (link != NULL) {
        link->remote_dgram_ep = 0U;
        link->session.rx_count = 0U;
        link->session.rx_off = 0U;
        link->session.tx_count = 0U;
        link->session.tx_off = 0U;
        link->session.tx_flush_stalled = false;
        link->session.sbo_armed = false;
        link->session.sbo_token = 0ULL;
        link->staged_param_valid = false;
        link->staged_cmd_valid = false;
        memset(link->session.idemp_cache, 0, sizeof(link->session.idemp_cache));
        link->session.idemp_next = 0U;
        odx_link_cancel_pending_schema(link, ODX_ERR_IO);
        odx_session_abort_txn(&link->session, ODX_ERR_IO);
        if ((nx->cfg.role == ODX_NETXDUO_ROLE_SERVER) && (link->cfg.expected_node_id == ODX_NODE_ID_ANY)) {
            odx_link_set_expected_node_id(link, ODX_NODE_ID_ANY);
        }
        odx_link_on_disconnect(link);
    }
    (void)nx_tcp_socket_disconnect(&nx->tcp_sock, NX_NO_WAIT);
    if (nx->cfg.role == ODX_NETXDUO_ROLE_SERVER) {
        UINT lport = (nx->cfg.tcp_port > 0U) ? nx->cfg.tcp_port : ODX_NETXDUO_DEFAULT_PORT;
        (void)nx_tcp_server_socket_unaccept(&nx->tcp_sock);
        UINT rrc = nx_tcp_server_socket_relisten(nx->cfg.ip, lport, &nx->tcp_sock);
        if ((rrc == NX_SUCCESS) || (rrc == NX_CONNECTION_PENDING)) {
            nx->tcp_listening = true;
            nx->tcp_state = ODX_NETXDUO_TCP_LISTENING;
        } else {
            nx->tcp_listening = false;
            nx->tcp_state = ODX_NETXDUO_TCP_IDLE;
        }
    } else {
        nx->tcp_state = ODX_NETXDUO_TCP_IDLE;
    }
}

static void odx_netxduo_tcp_relisten(odx_netxduo_t *nx, UINT lport) {
    UINT rrc = nx_tcp_server_socket_relisten(nx->cfg.ip, lport, &nx->tcp_sock);
    if ((rrc == NX_SUCCESS) || (rrc == NX_CONNECTION_PENDING)) {
        nx->tcp_listening = true;
        nx->tcp_state = ODX_NETXDUO_TCP_LISTENING;
    } else {
        nx->tcp_listening = false;
        nx->tcp_state = ODX_NETXDUO_TCP_IDLE;
    }
}

static void odx_netxduo_tcp_step_server_conn(odx_netxduo_t *nx, UINT lport, uint32_t now_ms) {
    ULONG pip = 0UL;
    ULONG pport = 0UL;
    if (nx_tcp_socket_peer_info_get(&nx->tcp_sock, &pip, &pport) == NX_SUCCESS) {
        odx_netxduo_tcp_mark_connected(nx);
        return;
    }
    uint32_t cto = (nx->cfg.connect_timeout_ms > 0U) ? nx->cfg.connect_timeout_ms : 2000U;
    if ((nx->tcp_sock.nx_tcp_socket_state == NX_TCP_CLOSED) || ((uint32_t)(now_ms - nx->connect_start_ms) >= cto)) {
        (void)nx_tcp_socket_disconnect(&nx->tcp_sock, NX_NO_WAIT);
        (void)nx_tcp_server_socket_unaccept(&nx->tcp_sock);
        odx_netxduo_tcp_relisten(nx, lport);
    }
}

static void odx_netxduo_tcp_step_server(odx_netxduo_t *nx, uint32_t now_ms) {
    UINT lport = (nx->cfg.tcp_port > 0U) ? nx->cfg.tcp_port : ODX_NETXDUO_DEFAULT_PORT;
    if (nx->tcp_state == ODX_NETXDUO_TCP_CONNECTING) {
        odx_netxduo_tcp_step_server_conn(nx, lport, now_ms);
    } else if (nx->tcp_state == ODX_NETXDUO_TCP_IDLE) {
        odx_netxduo_tcp_relisten(nx, lport);
    } else if (nx->tcp_state == ODX_NETXDUO_TCP_LISTENING) {
        UINT arc = nx_tcp_server_socket_accept(&nx->tcp_sock, NX_NO_WAIT);
        if (arc == NX_SUCCESS) {
            odx_netxduo_tcp_mark_connected(nx);
        } else if (arc == NX_IN_PROGRESS) {
            nx->tcp_state = ODX_NETXDUO_TCP_CONNECTING;
            nx->connect_start_ms = now_ms;
        }
    }
}

static void odx_netxduo_tcp_step_client(odx_netxduo_t *nx, uint32_t now_ms) {
    ULONG pip = 0UL;
    ULONG pport = 0UL;
    if (nx_tcp_socket_peer_info_get(&nx->tcp_sock, &pip, &pport) == NX_SUCCESS) {
        odx_netxduo_tcp_mark_connected(nx);
        return;
    }
    if (nx->tcp_state == ODX_NETXDUO_TCP_CONNECTING) {
        uint32_t cto = (nx->cfg.connect_timeout_ms > 0U) ? nx->cfg.connect_timeout_ms : 2000U;
        if ((nx->tcp_sock.nx_tcp_socket_state == NX_TCP_CLOSED) || ((uint32_t)(now_ms - nx->connect_start_ms) >= cto)) {
            (void)nx_tcp_socket_disconnect(&nx->tcp_sock, NX_NO_WAIT);
            nx->tcp_state = ODX_NETXDUO_TCP_IDLE;
        }
    }
    if (nx->tcp_state == ODX_NETXDUO_TCP_IDLE) {
        UINT rport = (nx->cfg.remote_tcp_port > 0U) ? nx->cfg.remote_tcp_port : ODX_NETXDUO_DEFAULT_PORT;
        UINT crc = nx_tcp_client_socket_connect(&nx->tcp_sock, nx->cfg.remote_ip, rport, NX_NO_WAIT);
        if (crc == NX_SUCCESS) {
            odx_netxduo_tcp_mark_connected(nx);
        } else if (crc == NX_IN_PROGRESS) {
            nx->tcp_state = ODX_NETXDUO_TCP_CONNECTING;
            nx->connect_start_ms = now_ms;
        }
    }
}

void odx_netxduo_tcp_step(odx_netxduo_t *nx, odx_link_t *link, uint32_t now_ms) {
    if (!nx->tcp_created) { return; }
    if (nx->tcp_connected) {
        ULONG pip = 0UL;
        ULONG pport = 0UL;
        if (nx_tcp_socket_peer_info_get(&nx->tcp_sock, &pip, &pport) != NX_SUCCESS) {
            odx_netxduo_handle_disconnect(nx, link);
        }
        return;
    }
    if (nx->cfg.role == ODX_NETXDUO_ROLE_SERVER) {
        odx_netxduo_tcp_step_server(nx, now_ms);
    } else {
        odx_netxduo_tcp_step_client(nx, now_ms);
    }
}

/* Returns: 1 = sent, 0 = retry with smaller max_seg, -1 = stop/backpressure, -2 = error. */
static int odx_netxduo_tcp_fill_pkt(odx_netxduo_t *nx, NX_PACKET *pkt, const uint8_t *seg_ptr, size_t seg) {
    size_t tail = (pkt->nx_packet_data_end >= pkt->nx_packet_prepend_ptr)
                      ? (size_t)(pkt->nx_packet_data_end - pkt->nx_packet_prepend_ptr)
                      : 0U;
    if ((nx->cfg.xfer_mode == ODX_NETXDUO_MODE_ZEROCOPY) && (tail >= seg)) {
        memcpy(pkt->nx_packet_prepend_ptr, seg_ptr, seg);
        pkt->nx_packet_append_ptr = pkt->nx_packet_prepend_ptr + seg;
        pkt->nx_packet_length = (ULONG)seg;
        if (nx->cfg.dcache_clean != NULL) { nx->cfg.dcache_clean(nx->cfg.cache_ctx, pkt->nx_packet_prepend_ptr, seg); }
        nx->stats.tx_zerocopy_packets++;
        return 1;
    }
    UINT drc = nx_packet_data_append(pkt, (VOID *)(uintptr_t)seg_ptr, (ULONG)seg, nx->cfg.pool, NX_NO_WAIT);
    if (drc != NX_SUCCESS) {
        (void)nx_packet_release(pkt);
        if ((drc == NX_NO_PACKET) || (drc == NX_WINDOW_OVERFLOW)) { return -1; }
        nx->stats.tx_send_failures++;
        return -2;
    }
    nx->stats.tx_buffered_packets++;
    return 1;
}

static int odx_netxduo_tcp_send_seg(odx_netxduo_t *nx, const uint8_t *seg_ptr, size_t seg, size_t *max_seg) {
    NX_PACKET *pkt = NX_NULL;
    UINT arc = nx_packet_allocate(nx->cfg.pool, &pkt, NX_TCP_PACKET, NX_NO_WAIT);
    if (arc != NX_SUCCESS) {
        if ((arc == NX_NO_PACKET) || (arc == NX_WINDOW_OVERFLOW)) { return -1; }
        nx->stats.tx_send_failures++;
        return -2;
    }
    int frc = odx_netxduo_tcp_fill_pkt(nx, pkt, seg_ptr, seg);
    if (frc <= 0) { return frc; }
    UINT src = nx_tcp_socket_send(&nx->tcp_sock, pkt, NX_NO_WAIT);
    if (src != NX_SUCCESS) {
        (void)nx_packet_release(pkt);
        if ((src == NX_UPPER_BOUND_ERROR) && (*max_seg > 536U)) {
            *max_seg = 536U;
            return 0;
        }
        if ((src == NX_NO_PACKET) || (src == NX_WINDOW_OVERFLOW)) { return -1; }
        nx->stats.tx_send_failures++;
        return -2;
    }
    nx->stats.tcp_tx_packets++;
    return 1;
}

static bool odx_netxduo_tcp_send_args_ok(const odx_netxduo_t *nx, const uint8_t *data, uint16_t len) {
    return (nx != NULL) && nx->initialized && nx->tcp_connected && (data != NULL) && (len > 0U);
}

int32_t odx_netxduo_tcp_send(void *ctx, const uint8_t *data, uint16_t len) {
    odx_netxduo_t *nx = (odx_netxduo_t *)ctx;
    if (!odx_netxduo_tcp_send_args_ok(nx, data, len)) { return (int32_t)ODX_ERR_IO; }
    size_t total_sent = 0U;
    size_t max_seg = (size_t)ODX_NETXDUO_DEFAULT_TCP_FRAME;
    while (total_sent < (size_t)len) {
        size_t rem = (size_t)len - total_sent;
        size_t seg = (rem < max_seg) ? rem : max_seg;
        int rc = odx_netxduo_tcp_send_seg(nx, data + total_sent, seg, &max_seg);
        if (rc == 0) { continue; }
        if (rc == -1) { return (int32_t)total_sent; }
        if (rc < 0) { return (total_sent > 0U) ? (int32_t)total_sent : (int32_t)ODX_ERR_IO; }
        total_sent += seg;
    }
    return (int32_t)total_sent;
}

static void odx_netxduo_tcp_feed_chunks(odx_netxduo_t *nx, odx_link_t *link, NX_PACKET *pkt) {
    uint8_t chunk[128];
    ULONG off = 0UL;
    while (off < pkt->nx_packet_length) {
        ULONG rem = pkt->nx_packet_length - off;
        ULONG want = (rem < (ULONG)sizeof(chunk)) ? rem : (ULONG)sizeof(chunk);
        ULONG copied = 0UL;
        if ((nx_packet_data_extract_offset(pkt, off, chunk, want, &copied) != NX_SUCCESS) || (copied == 0UL)) { break; }
        (void)odx_link_feed_bytes(link, chunk, (size_t)copied);
        off += copied;
    }
    nx->stats.rx_buffered_packets++;
}

static void odx_netxduo_tcp_feed_pkt(odx_netxduo_t *nx, odx_link_t *link, NX_PACKET *pkt) {
    size_t head_len = (pkt->nx_packet_append_ptr >= pkt->nx_packet_prepend_ptr)
                          ? (size_t)(pkt->nx_packet_append_ptr - pkt->nx_packet_prepend_ptr)
                          : 0U;
    bool single = (pkt->nx_packet_next == NX_NULL) && (head_len > 0U) && (head_len == (size_t)pkt->nx_packet_length);
    if ((nx->cfg.xfer_mode == ODX_NETXDUO_MODE_ZEROCOPY) && single) {
        if (nx->cfg.dcache_invalidate != NULL) {
            nx->cfg.dcache_invalidate(nx->cfg.cache_ctx, pkt->nx_packet_prepend_ptr, head_len);
        }
        (void)odx_link_feed_bytes(link, pkt->nx_packet_prepend_ptr, head_len);
        nx->stats.rx_zerocopy_packets++;
        return;
    }
    if (pkt->nx_packet_length == 0UL) { return; }
    odx_netxduo_tcp_feed_chunks(nx, link, pkt);
}

void odx_netxduo_tcp_drain_rx(odx_netxduo_t *nx, odx_link_t *link) {
    if ((nx == NULL) || !nx->tcp_created || (link == NULL)) { return; }
    for (UINT lim = 0U; lim < 64U; ++lim) {
        NX_PACKET *pkt = NX_NULL;
        if (nx_tcp_socket_receive(&nx->tcp_sock, &pkt, NX_NO_WAIT) != NX_SUCCESS) { break; }
        nx->stats.tcp_rx_packets++;
        odx_netxduo_tcp_feed_pkt(nx, link, pkt);
        (void)nx_packet_release(pkt);
    }
}
