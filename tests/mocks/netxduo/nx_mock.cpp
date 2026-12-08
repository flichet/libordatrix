/* SPDX-License-Identifier: Apache-2.0 */
#include "nx_mock_internal.h"

#include <cstring>
#include <vector>

namespace {

struct OdxNxPool {
    std::mutex mu;
    std::vector<UCHAR> mem;
    std::vector<NX_PACKET> blocks;
    ULONG block_stride{0UL};
    ULONG hdr_pad{64UL};
    ULONG total{0UL};
    ULONG avail{0UL};
};

struct OdxNxUdpSlot {
    NX_UDP_SOCKET *sock{nullptr};
    bool used{false};
    bool bound{false};
    UINT port{0U};
    OdxNxPktQ rxq{};
    UINT tx_fail_count{0U};
};

NX_IP *g_nx_ips[kNxMaxIps]{};
OdxNxUdpSlot g_nx_udps[kNxMaxUdp]{};

} /* namespace */

std::mutex g_nx_mu;
OdxNxTcpSlot g_nx_tcps[kNxMaxTcp]{};
UINT g_nx_ephem_port = 40000U;

void odx_nx_q_push(OdxNxPktQ *q, NX_PACKET *p) {
    if (q->count >= kNxMaxQ) {
        if (p != nullptr) { (void)nx_packet_release(p); }
        return;
    }
    q->items[q->tail] = p;
    q->tail = (q->tail + 1U) % kNxMaxQ;
    q->count++;
}

NX_PACKET *odx_nx_q_pop(OdxNxPktQ *q) {
    if (q->count == 0U) { return nullptr; }
    NX_PACKET *p = q->items[q->head];
    q->items[q->head] = nullptr;
    q->head = (q->head + 1U) % kNxMaxQ;
    q->count--;
    return p;
}

void odx_nx_q_drain(OdxNxPktQ *q) {
    while (q->count > 0U) {
        NX_PACKET *p = odx_nx_q_pop(q);
        if (p != nullptr) { nx_packet_release(p); }
    }
}

NX_PACKET *odx_nx_clone_chain(NX_PACKET_POOL *dst_pool, const NX_PACKET *src) {
    if ((dst_pool == nullptr) || (src == nullptr)) { return nullptr; }
    NX_PACKET *head = nullptr;
    if (nx_packet_allocate(dst_pool, &head, NX_TCP_PACKET, NX_NO_WAIT) != NX_SUCCESS) { return nullptr; }
    const NX_PACKET *cur = src;
    while (cur != nullptr) {
        const ULONG chunk = static_cast<ULONG>(cur->nx_packet_append_ptr - cur->nx_packet_prepend_ptr);
        if ((chunk > 0UL) &&
            (nx_packet_data_append(head, cur->nx_packet_prepend_ptr, chunk, dst_pool, NX_NO_WAIT) != NX_SUCCESS)) {
            nx_packet_release(head);
            return nullptr;
        }
        cur = cur->nx_packet_next;
    }
    return head;
}

extern "C" {

void odx_nx_mock_reset(void) {
    std::lock_guard<std::mutex> lk(g_nx_mu);
    std::memset(g_nx_ips, 0, sizeof(g_nx_ips));
    for (UINT i = 0U; i < kNxMaxUdp; ++i) {
        g_nx_udps[i] = OdxNxUdpSlot{};
    }
    for (UINT i = 0U; i < kNxMaxTcp; ++i) {
        g_nx_tcps[i] = OdxNxTcpSlot{};
    }
    g_nx_ephem_port = 40000U;
}

ULONG odx_nx_mock_pool_in_use(const NX_PACKET_POOL *pool_ptr) {
    if ((pool_ptr == nullptr) || (pool_ptr->nx_packet_pool_id != kNxMockMagic)) { return 0UL; }
    auto *pl = static_cast<OdxNxPool *>(pool_ptr->_mock_slot);
    std::lock_guard<std::mutex> lk(pl->mu);
    return pl->total - pl->avail;
}

void odx_nx_mock_set_udp_tx_fail(NX_UDP_SOCKET *socket_ptr, UINT fail_count) {
    std::lock_guard<std::mutex> lk(g_nx_mu);
    for (UINT i = 0U; i < kNxMaxUdp; ++i) {
        if (g_nx_udps[i].used && (g_nx_udps[i].sock == socket_ptr)) { g_nx_udps[i].tx_fail_count = fail_count; }
    }
}

void odx_nx_mock_inject_udp_raw(NX_UDP_SOCKET *dst_socket_ptr, ULONG src_ip, UINT src_port, const UCHAR *data,
                                ULONG len) {
    if ((dst_socket_ptr == nullptr) || (dst_socket_ptr->nx_udp_socket_id != kNxMockMagic)) { return; }
    VOID (*notify)(NX_UDP_SOCKET *) = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_nx_mu);
        auto *dst = static_cast<OdxNxUdpSlot *>(dst_socket_ptr->_mock_slot);
        auto *pool = static_cast<NX_PACKET_POOL *>(dst_socket_ptr->nx_udp_socket_ip_ptr->_mock_slot);
        NX_PACKET *pkt = nullptr;
        if ((dst != nullptr) && (pool != nullptr) &&
            (nx_packet_allocate(pool, &pkt, NX_UDP_PACKET, NX_NO_WAIT) == NX_SUCCESS)) {
            if ((len == 0UL) ||
                (nx_packet_data_append(pkt, const_cast<UCHAR *>(data), len, pool, NX_NO_WAIT) == NX_SUCCESS)) {
                pkt->_mock_src_ip = src_ip;
                pkt->_mock_src_port = src_port;
                odx_nx_q_push(&dst->rxq, pkt);
                notify = dst_socket_ptr->nx_udp_receive_callback;
            } else {
                nx_packet_release(pkt);
            }
        }
    }
    if (notify != nullptr) { notify(dst_socket_ptr); }
}

UINT nx_packet_pool_create(NX_PACKET_POOL *pool_ptr, CHAR *name_ptr, ULONG payload_size, VOID *memory_ptr,
                           ULONG pool_size) {
    (void)memory_ptr;
    if ((pool_ptr == nullptr) || (payload_size < 64UL) || (pool_size < payload_size)) { return NX_PTR_ERROR; }
    std::memset(pool_ptr, 0, sizeof(*pool_ptr));
    const ULONG hdr_pad = 64UL;
    const ULONG stride = payload_size + hdr_pad;
    ULONG count = pool_size / payload_size;
    if (count < 4UL) { count = 4UL; }
    auto *pl = new OdxNxPool();
    pl->mem.resize(static_cast<size_t>(count) * static_cast<size_t>(stride), 0U);
    pl->blocks.resize(static_cast<size_t>(count));
    pl->block_stride = stride;
    pl->hdr_pad = hdr_pad;
    pl->total = count;
    pl->avail = count;
    pool_ptr->nx_packet_pool_name = name_ptr;
    pool_ptr->nx_packet_pool_id = kNxMockMagic;
    pool_ptr->nx_packet_pool_payload_size = payload_size;
    pool_ptr->nx_packet_pool_total = count;
    pool_ptr->nx_packet_pool_available = count;
    pool_ptr->_mock_slot = pl;
    return NX_SUCCESS;
}

UINT nx_packet_pool_delete(NX_PACKET_POOL *pool_ptr) {
    if ((pool_ptr == nullptr) || (pool_ptr->nx_packet_pool_id != kNxMockMagic)) { return NX_PTR_ERROR; }
    auto *pl = static_cast<OdxNxPool *>(pool_ptr->_mock_slot);
    delete pl;
    std::memset(pool_ptr, 0, sizeof(*pool_ptr));
    return NX_SUCCESS;
}

UINT nx_packet_allocate(NX_PACKET_POOL *pool_ptr, NX_PACKET **packet_ptr, ULONG packet_type, ULONG wait_option) {
    (void)wait_option;
    if ((pool_ptr == nullptr) || (packet_ptr == nullptr) || (pool_ptr->nx_packet_pool_id != kNxMockMagic)) {
        return NX_PTR_ERROR;
    }
    auto *pl = static_cast<OdxNxPool *>(pool_ptr->_mock_slot);
    std::lock_guard<std::mutex> lk(pl->mu);
    for (ULONG i = 0UL; i < pl->total; ++i) {
        if (!pl->blocks[i]._mock_in_use) {
            NX_PACKET *found = &pl->blocks[i];
            UCHAR *base = pl->mem.data() + (static_cast<size_t>(i) * static_cast<size_t>(pl->block_stride));
            const ULONG off = (packet_type <= pl->hdr_pad) ? packet_type : pl->hdr_pad;
            std::memset(found, 0, sizeof(*found));
            found->_mock_in_use = true;
            found->nx_packet_pool_owner = pool_ptr;
            found->nx_packet_data_start = base;
            found->nx_packet_data_end = base + pl->block_stride;
            found->nx_packet_prepend_ptr = base + off;
            found->nx_packet_append_ptr = found->nx_packet_prepend_ptr;
            found->nx_packet_last = found;
            pl->avail--;
            pool_ptr->nx_packet_pool_available = pl->avail;
            *packet_ptr = found;
            return NX_SUCCESS;
        }
    }
    *packet_ptr = nullptr;
    return NX_NO_PACKET;
}

UINT nx_packet_release(NX_PACKET *packet_ptr) {
    if (packet_ptr == nullptr) { return NX_PTR_ERROR; }
    NX_PACKET *cur = packet_ptr;
    while (cur != nullptr) {
        NX_PACKET *next = cur->nx_packet_next;
        NX_PACKET_POOL *pool_ptr = cur->nx_packet_pool_owner;
        if ((pool_ptr != nullptr) && (pool_ptr->nx_packet_pool_id == kNxMockMagic)) {
            auto *pl = static_cast<OdxNxPool *>(pool_ptr->_mock_slot);
            std::lock_guard<std::mutex> lk(pl->mu);
            if (cur->_mock_in_use) {
                cur->_mock_in_use = false;
                cur->nx_packet_next = nullptr;
                cur->nx_packet_last = nullptr;
                pl->avail++;
                pool_ptr->nx_packet_pool_available = pl->avail;
            }
        }
        cur = next;
    }
    return NX_SUCCESS;
}

UINT nx_packet_data_append(NX_PACKET *packet_ptr, VOID *data_start, ULONG data_size, NX_PACKET_POOL *pool_ptr,
                           ULONG wait_option) {
    if ((packet_ptr == nullptr) || ((data_size > 0UL) && (data_start == nullptr)) || (pool_ptr == nullptr)) {
        return NX_PTR_ERROR;
    }
    const auto *src = static_cast<const UCHAR *>(data_start);
    ULONG rem = data_size;
    NX_PACKET *tail = (packet_ptr->nx_packet_last != nullptr) ? packet_ptr->nx_packet_last : packet_ptr;
    while (tail->nx_packet_next != nullptr) {
        tail = tail->nx_packet_next;
    }
    while (rem > 0UL) {
        ULONG room = static_cast<ULONG>(tail->nx_packet_data_end - tail->nx_packet_append_ptr);
        if (room == 0UL) {
            NX_PACKET *blk = nullptr;
            const UINT rc = nx_packet_allocate(pool_ptr, &blk, 0UL, wait_option);
            if (rc != NX_SUCCESS) { return rc; }
            tail->nx_packet_next = blk;
            tail = blk;
            packet_ptr->nx_packet_last = blk;
            room = static_cast<ULONG>(tail->nx_packet_data_end - tail->nx_packet_append_ptr);
        }
        const ULONG take = (rem < room) ? rem : room;
        std::memcpy(tail->nx_packet_append_ptr, src, static_cast<size_t>(take));
        tail->nx_packet_append_ptr += take;
        packet_ptr->nx_packet_length += take;
        src += take;
        rem -= take;
    }
    return NX_SUCCESS;
}

UINT nx_packet_data_extract_offset(NX_PACKET *packet_ptr, ULONG offset, VOID *buffer_start, ULONG buffer_length,
                                   ULONG *bytes_copied) {
    if ((packet_ptr == nullptr) || (buffer_start == nullptr) || (bytes_copied == nullptr)) { return NX_PTR_ERROR; }
    auto *dst = static_cast<UCHAR *>(buffer_start);
    ULONG copied = 0UL;
    ULONG skip = offset;
    const NX_PACKET *cur = packet_ptr;
    while ((cur != nullptr) && (copied < buffer_length)) {
        const ULONG clen = static_cast<ULONG>(cur->nx_packet_append_ptr - cur->nx_packet_prepend_ptr);
        if (skip >= clen) {
            skip -= clen;
            cur = cur->nx_packet_next;
            continue;
        }
        const ULONG avail = clen - skip;
        const ULONG want = buffer_length - copied;
        const ULONG take = (avail < want) ? avail : want;
        std::memcpy(dst + copied, cur->nx_packet_prepend_ptr + skip, static_cast<size_t>(take));
        copied += take;
        skip = 0UL;
        cur = cur->nx_packet_next;
    }
    *bytes_copied = copied;
    return NX_SUCCESS;
}

UINT nx_ip_create(NX_IP *ip_ptr, CHAR *name_ptr, ULONG ip_address, ULONG network_mask, NX_PACKET_POOL *default_pool,
                  VOID (*ip_link_driver)(void *), VOID *memory_ptr, ULONG memory_size, UINT priority) {
    (void)network_mask;
    (void)ip_link_driver;
    (void)memory_ptr;
    (void)memory_size;
    (void)priority;
    if (ip_ptr == nullptr) { return NX_PTR_ERROR; }
    std::memset(ip_ptr, 0, sizeof(*ip_ptr));
    ip_ptr->nx_ip_name = name_ptr;
    ip_ptr->nx_ip_address = ip_address;
    ip_ptr->nx_ip_id = kNxMockMagic;
    ip_ptr->_mock_slot = default_pool;
    std::lock_guard<std::mutex> lk(g_nx_mu);
    for (UINT i = 0U; i < kNxMaxIps; ++i) {
        if (g_nx_ips[i] == nullptr) {
            g_nx_ips[i] = ip_ptr;
            break;
        }
    }
    return NX_SUCCESS;
}

UINT nx_ip_delete(NX_IP *ip_ptr) {
    if (ip_ptr == nullptr) { return NX_PTR_ERROR; }
    {
        std::lock_guard<std::mutex> lk(g_nx_mu);
        for (UINT i = 0U; i < kNxMaxIps; ++i) {
            if (g_nx_ips[i] == ip_ptr) { g_nx_ips[i] = nullptr; }
        }
    }
    std::memset(ip_ptr, 0, sizeof(*ip_ptr));
    return NX_SUCCESS;
}

UINT nx_udp_socket_create(NX_IP *ip_ptr, NX_UDP_SOCKET *socket_ptr, CHAR *name_ptr, ULONG type_of_service,
                          ULONG fragment, UINT time_to_live, ULONG queue_maximum) {
    (void)type_of_service;
    (void)fragment;
    (void)time_to_live;
    (void)queue_maximum;
    if ((ip_ptr == nullptr) || (socket_ptr == nullptr)) { return NX_PTR_ERROR; }
    std::memset(socket_ptr, 0, sizeof(*socket_ptr));
    std::lock_guard<std::mutex> lk(g_nx_mu);
    OdxNxUdpSlot *slot = nullptr;
    for (UINT i = 0U; i < kNxMaxUdp; ++i) {
        if (!g_nx_udps[i].used) {
            slot = &g_nx_udps[i];
            break;
        }
    }
    if (slot == nullptr) { return NX_OVERFLOW; }
    *slot = OdxNxUdpSlot{};
    slot->used = true;
    slot->sock = socket_ptr;
    socket_ptr->nx_udp_socket_name = name_ptr;
    socket_ptr->nx_udp_socket_ip_ptr = ip_ptr;
    socket_ptr->nx_udp_socket_id = kNxMockMagic;
    socket_ptr->_mock_slot = slot;
    return NX_SUCCESS;
}

UINT nx_udp_socket_delete(NX_UDP_SOCKET *socket_ptr) {
    if ((socket_ptr == nullptr) || (socket_ptr->nx_udp_socket_id != kNxMockMagic)) { return NX_INVALID_SOCKET; }
    {
        std::lock_guard<std::mutex> lk(g_nx_mu);
        auto *slot = static_cast<OdxNxUdpSlot *>(socket_ptr->_mock_slot);
        if (slot != nullptr) {
            odx_nx_q_drain(&slot->rxq);
            *slot = OdxNxUdpSlot{};
        }
    }
    std::memset(socket_ptr, 0, sizeof(*socket_ptr));
    return NX_SUCCESS;
}

UINT nx_udp_socket_bind(NX_UDP_SOCKET *socket_ptr, UINT port, ULONG wait_option) {
    (void)wait_option;
    if ((socket_ptr == nullptr) || (socket_ptr->nx_udp_socket_id != kNxMockMagic)) { return NX_INVALID_SOCKET; }
    std::lock_guard<std::mutex> lk(g_nx_mu);
    auto *slot = static_cast<OdxNxUdpSlot *>(socket_ptr->_mock_slot);
    const UINT p = (port == NX_ANY_PORT) ? g_nx_ephem_port++ : port;
    slot->bound = true;
    slot->port = p;
    socket_ptr->nx_udp_socket_bound = true;
    socket_ptr->nx_udp_socket_port = p;
    return NX_SUCCESS;
}

UINT nx_udp_socket_unbind(NX_UDP_SOCKET *socket_ptr) {
    if ((socket_ptr == nullptr) || (socket_ptr->nx_udp_socket_id != kNxMockMagic)) { return NX_INVALID_SOCKET; }
    std::lock_guard<std::mutex> lk(g_nx_mu);
    auto *slot = static_cast<OdxNxUdpSlot *>(socket_ptr->_mock_slot);
    if (slot != nullptr) {
        slot->bound = false;
        slot->port = 0U;
        odx_nx_q_drain(&slot->rxq);
    }
    socket_ptr->nx_udp_socket_bound = false;
    socket_ptr->nx_udp_socket_port = 0U;
    return NX_SUCCESS;
}

UINT nx_udp_socket_receive_notify(NX_UDP_SOCKET *socket_ptr, VOID (*udp_receive_notify)(NX_UDP_SOCKET *socket_ptr)) {
    if ((socket_ptr == nullptr) || (socket_ptr->nx_udp_socket_id != kNxMockMagic)) { return NX_INVALID_SOCKET; }
    std::lock_guard<std::mutex> lk(g_nx_mu);
    socket_ptr->nx_udp_receive_callback = udp_receive_notify;
    return NX_SUCCESS;
}

UINT nx_udp_source_extract(NX_PACKET *packet_ptr, ULONG *ip_address, UINT *port) {
    if (packet_ptr == nullptr) { return NX_PTR_ERROR; }
    if (ip_address != nullptr) { *ip_address = packet_ptr->_mock_src_ip; }
    if (port != nullptr) { *port = packet_ptr->_mock_src_port; }
    return NX_SUCCESS;
}

UINT nx_udp_socket_send(NX_UDP_SOCKET *socket_ptr, NX_PACKET *packet_ptr, ULONG ip_address, UINT port) {
    if ((socket_ptr == nullptr) || (packet_ptr == nullptr) || (socket_ptr->nx_udp_socket_id != kNxMockMagic)) {
        return NX_INVALID_SOCKET;
    }
    VOID (*notify)(NX_UDP_SOCKET *) = nullptr;
    NX_UDP_SOCKET *notify_sock = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_nx_mu);
        auto *src = static_cast<OdxNxUdpSlot *>(socket_ptr->_mock_slot);
        if ((src != nullptr) && (src->tx_fail_count > 0U)) {
            src->tx_fail_count--;
            return NX_OVERFLOW;
        }
        OdxNxUdpSlot *dst = nullptr;
        for (UINT i = 0U; i < kNxMaxUdp; ++i) {
            if (g_nx_udps[i].used && g_nx_udps[i].bound && (g_nx_udps[i].port == port) &&
                (g_nx_udps[i].sock->nx_udp_socket_ip_ptr->nx_ip_address == ip_address)) {
                dst = &g_nx_udps[i];
                break;
            }
        }
        if (dst != nullptr) {
            auto *pool = static_cast<NX_PACKET_POOL *>(dst->sock->nx_udp_socket_ip_ptr->_mock_slot);
            NX_PACKET *copy =
                odx_nx_clone_chain((pool != nullptr) ? pool : packet_ptr->nx_packet_pool_owner, packet_ptr);
            if (copy != nullptr) {
                copy->_mock_src_ip = socket_ptr->nx_udp_socket_ip_ptr->nx_ip_address;
                copy->_mock_src_port = socket_ptr->nx_udp_socket_port;
                odx_nx_q_push(&dst->rxq, copy);
                notify = dst->sock->nx_udp_receive_callback;
                notify_sock = dst->sock;
            }
        }
    }
    (void)nx_packet_release(packet_ptr);
    if ((notify != nullptr) && (notify_sock != nullptr)) { notify(notify_sock); }
    return NX_SUCCESS;
}

UINT nx_udp_socket_receive(NX_UDP_SOCKET *socket_ptr, NX_PACKET **packet_ptr, ULONG wait_option) {
    (void)wait_option;
    if ((socket_ptr == nullptr) || (packet_ptr == nullptr) || (socket_ptr->nx_udp_socket_id != kNxMockMagic)) {
        return NX_INVALID_SOCKET;
    }
    std::lock_guard<std::mutex> lk(g_nx_mu);
    auto *slot = static_cast<OdxNxUdpSlot *>(socket_ptr->_mock_slot);
    NX_PACKET *pkt = (slot != nullptr) ? odx_nx_q_pop(&slot->rxq) : nullptr;
    *packet_ptr = pkt;
    return (pkt != nullptr) ? NX_SUCCESS : NX_NO_PACKET;
}

} /* extern "C" */
