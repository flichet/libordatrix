/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ODX_NX_MOCK_INTERNAL_H
#define ODX_NX_MOCK_INTERNAL_H

#include "nx_api.h"

#include <mutex>

inline constexpr ULONG kNxMockMagic = 0x4E584D4BUL;
inline constexpr UINT kNxMaxQ = 64U;
inline constexpr UINT kNxMaxIps = 16U;
inline constexpr UINT kNxMaxUdp = 32U;
inline constexpr UINT kNxMaxTcp = 32U;

struct OdxNxPktQ {
    NX_PACKET *items[kNxMaxQ]{};
    UINT head{0U};
    UINT tail{0U};
    UINT count{0U};
};

struct OdxNxTcpSlot {
    NX_TCP_SOCKET *sock{nullptr};
    bool used{false};
    bool is_server{false};
    bool listening{false};
    bool syn_received{false};
    bool connected{false};
    bool bound{false};
    bool accept_stall{false};
    UINT local_port{0U};
    ULONG peer_ip{0UL};
    UINT peer_port{0U};
    OdxNxTcpSlot *peer{nullptr};
    VOID (*listen_cb)(NX_TCP_SOCKET *, UINT){nullptr};
    OdxNxPktQ rxq{};
    UINT tx_fail_count{0U};
    UINT tx_fail_status{NX_OVERFLOW};
    UINT relisten_pending_count{0U};
};

extern std::mutex g_nx_mu;
extern OdxNxTcpSlot g_nx_tcps[kNxMaxTcp];
extern UINT g_nx_ephem_port;

void odx_nx_q_push(OdxNxPktQ *q, NX_PACKET *p);
NX_PACKET *odx_nx_q_pop(OdxNxPktQ *q);
void odx_nx_q_drain(OdxNxPktQ *q);
NX_PACKET *odx_nx_clone_chain(NX_PACKET_POOL *dst_pool, const NX_PACKET *src);

#endif /* ODX_NX_MOCK_INTERNAL_H */
