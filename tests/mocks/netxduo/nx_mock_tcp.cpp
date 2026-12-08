/* SPDX-License-Identifier: Apache-2.0 */
#include "nx_mock_internal.h"

#include <cstring>

extern "C" {

void odx_nx_mock_set_tcp_tx_fail(NX_TCP_SOCKET *socket_ptr, UINT fail_count) {
    odx_nx_mock_set_tcp_tx_status(socket_ptr, NX_OVERFLOW, fail_count);
}

void odx_nx_mock_set_tcp_tx_status(NX_TCP_SOCKET *socket_ptr, UINT status, UINT fail_count) {
    std::lock_guard<std::mutex> lk(g_nx_mu);
    for (UINT i = 0U; i < kNxMaxTcp; ++i) {
        if (g_nx_tcps[i].used && (g_nx_tcps[i].sock == socket_ptr)) {
            g_nx_tcps[i].tx_fail_status = status;
            g_nx_tcps[i].tx_fail_count = fail_count;
        }
    }
}

void odx_nx_mock_set_tcp_relisten_pending(NX_TCP_SOCKET *socket_ptr, UINT count) {
    std::lock_guard<std::mutex> lk(g_nx_mu);
    for (UINT i = 0U; i < kNxMaxTcp; ++i) {
        if (g_nx_tcps[i].used && (g_nx_tcps[i].sock == socket_ptr)) { g_nx_tcps[i].relisten_pending_count = count; }
    }
}

void odx_nx_mock_set_tcp_accept_stall(NX_TCP_SOCKET *server_socket_ptr, bool stall) {
    std::lock_guard<std::mutex> lk(g_nx_mu);
    for (UINT i = 0U; i < kNxMaxTcp; ++i) {
        if (g_nx_tcps[i].used && (g_nx_tcps[i].sock == server_socket_ptr)) { g_nx_tcps[i].accept_stall = stall; }
    }
}

void odx_nx_mock_force_tcp_disconnect(NX_TCP_SOCKET *socket_ptr) {
    (void)nx_tcp_socket_disconnect(socket_ptr, NX_NO_WAIT);
}

UINT nx_tcp_socket_create(NX_IP *ip_ptr, NX_TCP_SOCKET *socket_ptr, CHAR *name_ptr, ULONG type_of_service,
                          ULONG fragment, ULONG time_to_live, ULONG window_size,
                          VOID (*tcp_urgent_data_callback)(NX_TCP_SOCKET *socket_ptr),
                          VOID (*tcp_disconnect_callback)(NX_TCP_SOCKET *socket_ptr)) {
    (void)type_of_service;
    (void)fragment;
    (void)time_to_live;
    (void)window_size;
    (void)tcp_urgent_data_callback;
    if ((ip_ptr == nullptr) || (socket_ptr == nullptr)) { return NX_PTR_ERROR; }
    std::memset(socket_ptr, 0, sizeof(*socket_ptr));
    std::lock_guard<std::mutex> lk(g_nx_mu);
    OdxNxTcpSlot *slot = nullptr;
    for (UINT i = 0U; i < kNxMaxTcp; ++i) {
        if (!g_nx_tcps[i].used) {
            slot = &g_nx_tcps[i];
            break;
        }
    }
    if (slot == nullptr) { return NX_OVERFLOW; }
    *slot = OdxNxTcpSlot{};
    slot->used = true;
    slot->sock = socket_ptr;
    socket_ptr->nx_tcp_socket_name = name_ptr;
    socket_ptr->nx_tcp_socket_ip_ptr = ip_ptr;
    socket_ptr->nx_tcp_socket_state = NX_TCP_CLOSED;
    socket_ptr->nx_tcp_disconnect_callback = tcp_disconnect_callback;
    socket_ptr->nx_tcp_socket_id = kNxMockMagic;
    socket_ptr->_mock_slot = slot;
    return NX_SUCCESS;
}

UINT nx_tcp_socket_delete(NX_TCP_SOCKET *socket_ptr) {
    if ((socket_ptr == nullptr) || (socket_ptr->nx_tcp_socket_id != kNxMockMagic)) { return NX_INVALID_SOCKET; }
    (void)nx_tcp_socket_disconnect(socket_ptr, NX_NO_WAIT);
    {
        std::lock_guard<std::mutex> lk(g_nx_mu);
        auto *slot = static_cast<OdxNxTcpSlot *>(socket_ptr->_mock_slot);
        if (slot != nullptr) {
            odx_nx_q_drain(&slot->rxq);
            *slot = OdxNxTcpSlot{};
        }
    }
    std::memset(socket_ptr, 0, sizeof(*socket_ptr));
    return NX_SUCCESS;
}

UINT nx_tcp_server_socket_listen(NX_IP *ip_ptr, UINT port, NX_TCP_SOCKET *socket_ptr, UINT listen_queue_size,
                                 VOID (*tcp_listen_callback)(NX_TCP_SOCKET *socket_ptr, UINT port)) {
    (void)ip_ptr;
    (void)listen_queue_size;
    if ((socket_ptr == nullptr) || (socket_ptr->nx_tcp_socket_id != kNxMockMagic)) { return NX_INVALID_SOCKET; }
    std::lock_guard<std::mutex> lk(g_nx_mu);
    auto *slot = static_cast<OdxNxTcpSlot *>(socket_ptr->_mock_slot);
    slot->is_server = true;
    slot->listening = true;
    slot->syn_received = false;
    slot->connected = false;
    slot->local_port = port;
    slot->listen_cb = tcp_listen_callback;
    socket_ptr->nx_tcp_socket_port = port;
    socket_ptr->nx_tcp_socket_state = NX_TCP_LISTEN_STATE;
    if (slot->relisten_pending_count > 0U) {
        slot->relisten_pending_count--;
        return NX_CONNECTION_PENDING;
    }
    return NX_SUCCESS;
}

UINT nx_tcp_server_socket_relisten(NX_IP *ip_ptr, UINT port, NX_TCP_SOCKET *socket_ptr) {
    (void)ip_ptr;
    if ((socket_ptr == nullptr) || (socket_ptr->nx_tcp_socket_id != kNxMockMagic)) { return NX_INVALID_SOCKET; }
    std::lock_guard<std::mutex> lk(g_nx_mu);
    auto *slot = static_cast<OdxNxTcpSlot *>(socket_ptr->_mock_slot);
    slot->is_server = true;
    slot->listening = true;
    slot->syn_received = false;
    slot->connected = false;
    slot->local_port = port;
    slot->peer = nullptr;
    socket_ptr->nx_tcp_socket_port = port;
    socket_ptr->nx_tcp_socket_state = NX_TCP_LISTEN_STATE;
    if (slot->relisten_pending_count > 0U) {
        slot->relisten_pending_count--;
        return NX_CONNECTION_PENDING;
    }
    return NX_SUCCESS;
}

UINT nx_tcp_server_socket_accept(NX_TCP_SOCKET *socket_ptr, ULONG wait_option) {
    (void)wait_option;
    if ((socket_ptr == nullptr) || (socket_ptr->nx_tcp_socket_id != kNxMockMagic)) { return NX_INVALID_SOCKET; }
    std::lock_guard<std::mutex> lk(g_nx_mu);
    auto *slot = static_cast<OdxNxTcpSlot *>(socket_ptr->_mock_slot);
    if (slot->connected) { return NX_SUCCESS; }
    if (slot->accept_stall || !slot->syn_received || (slot->peer == nullptr)) { return NX_NOT_CONNECTED; }
    slot->connected = true;
    slot->listening = false;
    slot->peer->connected = true;
    socket_ptr->nx_tcp_socket_state = NX_TCP_ESTABLISHED;
    slot->peer->sock->nx_tcp_socket_state = NX_TCP_ESTABLISHED;
    return NX_SUCCESS;
}

UINT nx_tcp_server_socket_unaccept(NX_TCP_SOCKET *socket_ptr) {
    if ((socket_ptr == nullptr) || (socket_ptr->nx_tcp_socket_id != kNxMockMagic)) { return NX_INVALID_SOCKET; }
    std::lock_guard<std::mutex> lk(g_nx_mu);
    auto *slot = static_cast<OdxNxTcpSlot *>(socket_ptr->_mock_slot);
    slot->connected = false;
    slot->syn_received = false;
    slot->peer = nullptr;
    socket_ptr->nx_tcp_socket_state = NX_TCP_CLOSED;
    odx_nx_q_drain(&slot->rxq);
    return NX_SUCCESS;
}

UINT nx_tcp_server_socket_unlisten(NX_IP *ip_ptr, UINT port) {
    std::lock_guard<std::mutex> lk(g_nx_mu);
    for (UINT i = 0U; i < kNxMaxTcp; ++i) {
        if (g_nx_tcps[i].used && g_nx_tcps[i].is_server && (g_nx_tcps[i].local_port == port) &&
            (g_nx_tcps[i].sock->nx_tcp_socket_ip_ptr == ip_ptr)) {
            g_nx_tcps[i].listening = false;
            g_nx_tcps[i].sock->nx_tcp_socket_state = NX_TCP_CLOSED;
        }
    }
    return NX_SUCCESS;
}

UINT nx_tcp_client_socket_bind(NX_TCP_SOCKET *socket_ptr, UINT port, ULONG wait_option) {
    (void)wait_option;
    if ((socket_ptr == nullptr) || (socket_ptr->nx_tcp_socket_id != kNxMockMagic)) { return NX_INVALID_SOCKET; }
    std::lock_guard<std::mutex> lk(g_nx_mu);
    auto *slot = static_cast<OdxNxTcpSlot *>(socket_ptr->_mock_slot);
    const UINT p = (port == NX_ANY_PORT) ? g_nx_ephem_port++ : port;
    slot->bound = true;
    slot->local_port = p;
    socket_ptr->nx_tcp_socket_port = p;
    return NX_SUCCESS;
}

UINT nx_tcp_client_socket_unbind(NX_TCP_SOCKET *socket_ptr) {
    if ((socket_ptr == nullptr) || (socket_ptr->nx_tcp_socket_id != kNxMockMagic)) { return NX_INVALID_SOCKET; }
    std::lock_guard<std::mutex> lk(g_nx_mu);
    auto *slot = static_cast<OdxNxTcpSlot *>(socket_ptr->_mock_slot);
    slot->bound = false;
    slot->local_port = 0U;
    socket_ptr->nx_tcp_socket_port = 0U;
    return NX_SUCCESS;
}

UINT nx_tcp_client_socket_connect(NX_TCP_SOCKET *socket_ptr, ULONG server_ip, UINT server_port, ULONG wait_option) {
    (void)wait_option;
    if ((socket_ptr == nullptr) || (socket_ptr->nx_tcp_socket_id != kNxMockMagic)) { return NX_INVALID_SOCKET; }
    VOID (*lcb)(NX_TCP_SOCKET *, UINT) = nullptr;
    NX_TCP_SOCKET *ssock = nullptr;
    UINT sport = 0U;
    {
        std::lock_guard<std::mutex> lk(g_nx_mu);
        auto *cli = static_cast<OdxNxTcpSlot *>(socket_ptr->_mock_slot);
        if (!cli->bound) { return NX_NOT_BOUND; }
        OdxNxTcpSlot *srv = nullptr;
        for (UINT i = 0U; i < kNxMaxTcp; ++i) {
            if (g_nx_tcps[i].used && g_nx_tcps[i].is_server && g_nx_tcps[i].listening &&
                (g_nx_tcps[i].local_port == server_port) &&
                (g_nx_tcps[i].sock->nx_tcp_socket_ip_ptr->nx_ip_address == server_ip)) {
                srv = &g_nx_tcps[i];
                break;
            }
        }
        if (srv == nullptr) {
            socket_ptr->nx_tcp_socket_state = NX_TCP_CLOSED;
            return NX_NOT_CONNECTED;
        }
        srv->syn_received = true;
        srv->peer = cli;
        srv->peer_ip = socket_ptr->nx_tcp_socket_ip_ptr->nx_ip_address;
        srv->peer_port = cli->local_port;
        srv->sock->nx_tcp_socket_state = NX_TCP_SYN_RECEIVED;
        cli->peer = srv;
        cli->peer_ip = server_ip;
        cli->peer_port = server_port;
        cli->connected = false;
        socket_ptr->nx_tcp_socket_state = NX_TCP_SYN_SENT;
        lcb = srv->listen_cb;
        ssock = srv->sock;
        sport = srv->local_port;
    }
    if (lcb != nullptr) { lcb(ssock, sport); }
    return NX_IN_PROGRESS;
}

UINT nx_tcp_socket_disconnect(NX_TCP_SOCKET *socket_ptr, ULONG wait_option) {
    (void)wait_option;
    if ((socket_ptr == nullptr) || (socket_ptr->nx_tcp_socket_id != kNxMockMagic)) { return NX_INVALID_SOCKET; }
    VOID (*pcb)(NX_TCP_SOCKET *) = nullptr;
    NX_TCP_SOCKET *psock = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_nx_mu);
        auto *slot = static_cast<OdxNxTcpSlot *>(socket_ptr->_mock_slot);
        OdxNxTcpSlot *peer = (slot != nullptr) ? slot->peer : nullptr;
        if (slot != nullptr) {
            slot->connected = false;
            slot->syn_received = false;
            slot->peer = nullptr;
            socket_ptr->nx_tcp_socket_state = NX_TCP_CLOSED;
        }
        if ((peer != nullptr) && (peer->peer == slot)) {
            peer->connected = false;
            peer->syn_received = false;
            peer->peer = nullptr;
            peer->sock->nx_tcp_socket_state = NX_TCP_CLOSED;
            pcb = peer->sock->nx_tcp_disconnect_callback;
            psock = peer->sock;
        }
    }
    if ((pcb != nullptr) && (psock != nullptr)) { pcb(psock); }
    return NX_SUCCESS;
}

UINT nx_tcp_socket_receive_notify(NX_TCP_SOCKET *socket_ptr, VOID (*tcp_receive_notify)(NX_TCP_SOCKET *socket_ptr)) {
    if ((socket_ptr == nullptr) || (socket_ptr->nx_tcp_socket_id != kNxMockMagic)) { return NX_INVALID_SOCKET; }
    std::lock_guard<std::mutex> lk(g_nx_mu);
    socket_ptr->nx_tcp_receive_callback = tcp_receive_notify;
    return NX_SUCCESS;
}

UINT nx_tcp_socket_peer_info_get(NX_TCP_SOCKET *socket_ptr, ULONG *peer_ip_address, ULONG *peer_port) {
    if ((socket_ptr == nullptr) || (socket_ptr->nx_tcp_socket_id != kNxMockMagic)) { return NX_INVALID_SOCKET; }
    std::lock_guard<std::mutex> lk(g_nx_mu);
    auto *slot = static_cast<OdxNxTcpSlot *>(socket_ptr->_mock_slot);
    if ((slot == nullptr) || !slot->connected) { return NX_NOT_CONNECTED; }
    if (peer_ip_address != nullptr) { *peer_ip_address = slot->peer_ip; }
    if (peer_port != nullptr) { *peer_port = static_cast<ULONG>(slot->peer_port); }
    return NX_SUCCESS;
}

UINT nx_tcp_socket_send(NX_TCP_SOCKET *socket_ptr, NX_PACKET *packet_ptr, ULONG wait_option) {
    (void)wait_option;
    if ((socket_ptr == nullptr) || (packet_ptr == nullptr) || (socket_ptr->nx_tcp_socket_id != kNxMockMagic)) {
        return NX_INVALID_SOCKET;
    }
    VOID (*rcb)(NX_TCP_SOCKET *) = nullptr;
    NX_TCP_SOCKET *rsock = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_nx_mu);
        auto *slot = static_cast<OdxNxTcpSlot *>(socket_ptr->_mock_slot);
        if ((slot == nullptr) || !slot->connected || (slot->peer == nullptr)) { return NX_NOT_CONNECTED; }
        if (slot->tx_fail_count > 0U) {
            slot->tx_fail_count--;
            return slot->tx_fail_status;
        }
        OdxNxTcpSlot *dst = slot->peer;
        auto *pool = static_cast<NX_PACKET_POOL *>(dst->sock->nx_tcp_socket_ip_ptr->_mock_slot);
        NX_PACKET *copy = odx_nx_clone_chain((pool != nullptr) ? pool : packet_ptr->nx_packet_pool_owner, packet_ptr);
        if (copy == nullptr) { return NX_NO_PACKET; }
        odx_nx_q_push(&dst->rxq, copy);
        rcb = dst->sock->nx_tcp_receive_callback;
        rsock = dst->sock;
    }
    (void)nx_packet_release(packet_ptr);
    if ((rcb != nullptr) && (rsock != nullptr)) { rcb(rsock); }
    return NX_SUCCESS;
}

UINT nx_tcp_socket_receive(NX_TCP_SOCKET *socket_ptr, NX_PACKET **packet_ptr, ULONG wait_option) {
    (void)wait_option;
    if ((socket_ptr == nullptr) || (packet_ptr == nullptr) || (socket_ptr->nx_tcp_socket_id != kNxMockMagic)) {
        return NX_INVALID_SOCKET;
    }
    std::lock_guard<std::mutex> lk(g_nx_mu);
    auto *slot = static_cast<OdxNxTcpSlot *>(socket_ptr->_mock_slot);
    NX_PACKET *pkt = (slot != nullptr) ? odx_nx_q_pop(&slot->rxq) : nullptr;
    *packet_ptr = pkt;
    return (pkt != nullptr) ? NX_SUCCESS : NX_NO_PACKET;
}

} /* extern "C" */
