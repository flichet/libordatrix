/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_netxduo.h"

#include <string.h>

void odx_netxduo_invoke_wake(const odx_netxduo_t *nx) {
    if ((nx != NULL) && (nx->cfg.on_wake != NULL)) { nx->cfg.on_wake(nx->cfg.wake_ctx); }
}

static void odx_netxduo_udp_rx_notify_cb(NX_UDP_SOCKET *socket_ptr) {
    if (socket_ptr == NULL) { return; }
    odx_netxduo_invoke_wake((const odx_netxduo_t *)socket_ptr->nx_udp_socket_reserved_ptr);
}

static uint32_t odx_netxduo_tr_now_ms(void *ctx) {
    const odx_netxduo_t *nx = (const odx_netxduo_t *)ctx;
    if ((nx != NULL) && (nx->cfg.get_tick_ms != NULL)) { return nx->cfg.get_tick_ms(nx->cfg.tick_ctx); }
    return 0U;
}

static bool odx_netxduo_tr_is_ready(void *ctx) {
    const odx_netxduo_t *nx = (const odx_netxduo_t *)ctx;
    return (nx != NULL) && nx->initialized && nx->tcp_connected;
}

static bool odx_netxduo_udp_fill_pkt(odx_netxduo_t *nx, NX_PACKET *pkt, const uint8_t *frame, uint16_t len) {
    size_t tail = (pkt->nx_packet_data_end >= pkt->nx_packet_prepend_ptr)
                      ? (size_t)(pkt->nx_packet_data_end - pkt->nx_packet_prepend_ptr)
                      : 0U;
    if ((nx->cfg.xfer_mode == ODX_NETXDUO_MODE_ZEROCOPY) && (tail >= (size_t)len)) {
        memcpy(pkt->nx_packet_prepend_ptr, frame, len);
        pkt->nx_packet_append_ptr = pkt->nx_packet_prepend_ptr + len;
        pkt->nx_packet_length = (ULONG)len;
        if (nx->cfg.dcache_clean != NULL) { nx->cfg.dcache_clean(nx->cfg.cache_ctx, pkt->nx_packet_prepend_ptr, len); }
        nx->stats.tx_zerocopy_packets++;
        return true;
    }
    if (nx_packet_data_append(pkt, (VOID *)(uintptr_t)frame, (ULONG)len, nx->cfg.pool, NX_NO_WAIT) != NX_SUCCESS) {
        (void)nx_packet_release(pkt);
        nx->stats.tx_send_failures++;
        return false;
    }
    nx->stats.tx_buffered_packets++;
    return true;
}

static bool odx_netxduo_udp_args_ok(const odx_netxduo_t *nx, const uint8_t *frame, uint16_t len) {
    return (nx != NULL) && nx->initialized && nx->udp_created && (frame != NULL) && (len > 0U);
}

static int32_t odx_netxduo_udp_send(void *ctx, const uint8_t *frame, uint16_t len) {
    odx_netxduo_t *nx = (odx_netxduo_t *)ctx;
    if (!odx_netxduo_udp_args_ok(nx, frame, len)) { return (int32_t)ODX_ERR_IO; }
    if ((nx->peer_ip == 0UL) || (nx->peer_udp_port == 0U)) { return (int32_t)ODX_ERR_TX_BUSY; }
    NX_PACKET *pkt = NX_NULL;
    if (nx_packet_allocate(nx->cfg.pool, &pkt, NX_UDP_PACKET, NX_NO_WAIT) != NX_SUCCESS) {
        return (int32_t)ODX_ERR_TX_BUSY;
    }
    if (!odx_netxduo_udp_fill_pkt(nx, pkt, frame, len)) { return (int32_t)ODX_ERR_TX_BUSY; }
    if (nx_udp_socket_send(&nx->udp_sock, pkt, nx->peer_ip, nx->peer_udp_port) != NX_SUCCESS) {
        (void)nx_packet_release(pkt);
        nx->stats.tx_send_failures++;
        return (int32_t)ODX_ERR_IO;
    }
    nx->stats.udp_tx_packets++;
    return (int32_t)len;
}

static odx_status_t odx_netxduo_udp_feed_zerocopy(odx_netxduo_t *nx, odx_link_t *link, NX_PACKET *pkt, size_t head_len,
                                                  uint32_t now_ms) {
    if (nx->cfg.dcache_invalidate != NULL) {
        nx->cfg.dcache_invalidate(nx->cfg.cache_ctx, pkt->nx_packet_prepend_ptr, head_len);
    }
    nx->stats.rx_zerocopy_packets++;
    return odx_link_feed_dgram(link, pkt->nx_packet_prepend_ptr, (uint16_t)head_len, now_ms);
}

static odx_status_t odx_netxduo_udp_feed_buffered(odx_netxduo_t *nx, odx_link_t *link, NX_PACKET *pkt,
                                                  uint32_t now_ms) {
    if ((nx->cfg.udp_rx_scratch == NULL) || (pkt->nx_packet_length == 0UL) ||
        (pkt->nx_packet_length > (ULONG)nx->cfg.udp_rx_scratch_cap)) {
        return ODX_ERR_INCOMPLETE;
    }
    ULONG copied = 0UL;
    odx_status_t fst = ODX_ERR_INCOMPLETE;
    if ((nx_packet_data_extract_offset(pkt, 0UL, nx->cfg.udp_rx_scratch, pkt->nx_packet_length, &copied) ==
         NX_SUCCESS) &&
        (copied > 0UL) && (copied <= ODX_MAX_FRAME_SIZE)) {
        fst = odx_link_feed_dgram(link, nx->cfg.udp_rx_scratch, (uint16_t)copied, now_ms);
    }
    nx->stats.rx_buffered_packets++;
    return fst;
}

static odx_status_t odx_netxduo_udp_feed_pkt(odx_netxduo_t *nx, odx_link_t *link, NX_PACKET *pkt, uint32_t now_ms) {
    size_t head_len = (pkt->nx_packet_append_ptr >= pkt->nx_packet_prepend_ptr)
                          ? (size_t)(pkt->nx_packet_append_ptr - pkt->nx_packet_prepend_ptr)
                          : 0U;
    bool single = (pkt->nx_packet_next == NX_NULL) && (head_len > 0U) && (head_len == (size_t)pkt->nx_packet_length);
    if ((nx->cfg.xfer_mode == ODX_NETXDUO_MODE_ZEROCOPY) && single && (head_len <= ODX_MAX_FRAME_SIZE)) {
        return odx_netxduo_udp_feed_zerocopy(nx, link, pkt, head_len, now_ms);
    }
    return odx_netxduo_udp_feed_buffered(nx, link, pkt, now_ms);
}

static void odx_netxduo_udp_latch_peer(odx_netxduo_t *nx, NX_PACKET *pkt) {
    ULONG src_ip = 0UL;
    UINT src_port = 0U;
    if (nx_udp_source_extract(pkt, &src_ip, &src_port) != NX_SUCCESS) { return; }
    if ((nx->peer_ip == 0UL) && (src_ip != 0UL)) { nx->peer_ip = src_ip; }
    if ((nx->peer_udp_port == 0U) && (src_port != 0U) && (src_ip == nx->peer_ip)) { nx->peer_udp_port = src_port; }
}

static void odx_netxduo_udp_drain_rx(odx_netxduo_t *nx, odx_link_t *link, uint32_t now_ms) {
    if (!nx->udp_created || (link == NULL)) { return; }
    for (UINT lim = 0U; lim < 64U; ++lim) {
        NX_PACKET *pkt = NX_NULL;
        if (nx_udp_socket_receive(&nx->udp_sock, &pkt, NX_NO_WAIT) != NX_SUCCESS) { break; }
        nx->stats.udp_rx_packets++;
        const uint64_t prev_ok = link->dgram_rx.stats.frames_ok;
        odx_status_t fst = odx_netxduo_udp_feed_pkt(nx, link, pkt, now_ms);
        if ((fst == ODX_OK) && (link->dgram_rx.stats.frames_ok > prev_ok)) { odx_netxduo_udp_latch_peer(nx, pkt); }
        (void)nx_packet_release(pkt);
    }
}

static void odx_netxduo_step_io(odx_netxduo_t *nx, odx_link_t *eff_link, uint32_t now_ms) {
    if (nx->tcp_connected) { odx_netxduo_tcp_drain_rx(nx, eff_link); }
    odx_netxduo_tcp_step(nx, eff_link, now_ms);
    if (nx->tcp_connected) { odx_netxduo_tcp_drain_rx(nx, eff_link); }
    odx_netxduo_udp_drain_rx(nx, eff_link, now_ms);
    if ((eff_link != NULL) && (eff_link->remote_dgram_ep != 0U)) { nx->peer_udp_port = eff_link->remote_dgram_ep; }
    if ((eff_link != NULL) && (eff_link != nx->bound_link)) { nx->bound_link = eff_link; }
}

static int32_t odx_netxduo_tr_poll(void *ctx, void *link_ptr, uint32_t now_ms) {
    odx_netxduo_t *nx = (odx_netxduo_t *)ctx;
    if ((nx == NULL) || !nx->initialized) { return (int32_t)ODX_ERR_INVALID_ARG; }
    odx_link_t *eff_link = (link_ptr != NULL) ? (odx_link_t *)link_ptr : nx->bound_link;
    odx_netxduo_step_io(nx, eff_link, now_ms);
    return (int32_t)ODX_OK;
}

void odx_netxduo_cfg_init(odx_netxduo_cfg_t *cfg) {
    if (cfg == NULL) { return; }
    memset(cfg, 0, sizeof(*cfg));
    cfg->role = ODX_NETXDUO_ROLE_SERVER;
    cfg->xfer_mode = ODX_NETXDUO_MODE_ZEROCOPY;
    cfg->enable_udp = true;
    cfg->tcp_port = ODX_NETXDUO_DEFAULT_PORT;
    cfg->remote_tcp_port = ODX_NETXDUO_DEFAULT_PORT;
    cfg->tcp_listen_queue = 4U;
    cfg->tcp_window_size = 4096UL;
    cfg->connect_timeout_ms = 2000U;
}

static void odx_netxduo_apply_role_ports(odx_netxduo_t *nx) {
    if (nx->cfg.role == ODX_NETXDUO_ROLE_CLIENT) {
        if (nx->cfg.remote_tcp_port == 0U) { nx->cfg.remote_tcp_port = ODX_NETXDUO_DEFAULT_PORT; }
        nx->peer_ip = nx->cfg.remote_ip;
        nx->peer_udp_port = (nx->cfg.remote_udp_port > 0U) ? nx->cfg.remote_udp_port : nx->cfg.remote_tcp_port;
        return;
    }
    if (nx->cfg.tcp_port == 0U) { nx->cfg.tcp_port = ODX_NETXDUO_DEFAULT_PORT; }
    nx->peer_udp_port = nx->cfg.remote_udp_port;
}

static bool odx_netxduo_udp_setup(odx_netxduo_t *nx) {
    if (!nx->cfg.enable_udp) { return true; }
    UINT uport = nx->cfg.udp_port;
    if ((uport == 0U) && (nx->cfg.role == ODX_NETXDUO_ROLE_SERVER)) { uport = nx->cfg.tcp_port; }
    const char *uname = "odx_udp";
    if (nx_udp_socket_create(nx->cfg.ip, &nx->udp_sock, (CHAR *)(uintptr_t)uname, NX_IP_NORMAL, NX_FRAGMENT_OKAY, 128U,
                             16UL) != NX_SUCCESS) {
        return false;
    }
    nx->udp_sock.nx_udp_socket_reserved_ptr = nx;
    if (nx_udp_socket_bind(&nx->udp_sock, uport, NX_NO_WAIT) != NX_SUCCESS) {
        (void)nx_udp_socket_delete(&nx->udp_sock);
        return false;
    }
    (void)nx_udp_socket_receive_notify(&nx->udp_sock, odx_netxduo_udp_rx_notify_cb);
    nx->local_udp_port = nx->udp_sock.nx_udp_socket_port;
    nx->udp_created = true;
    return true;
}

static bool odx_netxduo_init_args_ok(const odx_netxduo_t *nx, const odx_netxduo_cfg_t *cfg) {
    if ((nx == NULL) || (cfg == NULL) || (cfg->ip == NULL) || (cfg->pool == NULL)) { return false; }
    return (cfg->role != ODX_NETXDUO_ROLE_CLIENT) || (cfg->remote_ip != 0UL);
}

odx_status_t odx_netxduo_init(odx_netxduo_t *nx, const odx_netxduo_cfg_t *cfg) {
    if (!odx_netxduo_init_args_ok(nx, cfg)) { return ODX_ERR_INVALID_ARG; }
    memset(nx, 0, sizeof(*nx));
    nx->cfg = *cfg;
    odx_netxduo_apply_role_ports(nx);
    if (!odx_netxduo_udp_setup(nx)) { return ODX_ERR_IO; }

    odx_status_t st = odx_netxduo_tcp_setup(nx);
    if (st != ODX_OK) {
        if (nx->udp_created) {
            (void)nx_udp_socket_unbind(&nx->udp_sock);
            (void)nx_udp_socket_delete(&nx->udp_sock);
            nx->udp_created = false;
        }
        memset(nx, 0, sizeof(*nx));
        return st;
    }

    nx->transport.send_fast = nx->cfg.enable_udp ? odx_netxduo_udp_send : NULL;
    nx->transport.send_reliable = odx_netxduo_tcp_send;
    nx->transport.poll = odx_netxduo_tr_poll;
    nx->transport.get_tick_ms = (nx->cfg.get_tick_ms != NULL) ? odx_netxduo_tr_now_ms : NULL;
    nx->transport.crc = nx->cfg.crc;
    nx->transport.is_ready = odx_netxduo_tr_is_ready;
    nx->transport.caps = ODX_TRANSPORT_CAP_RELIABLE_PIPE;
    nx->initialized = true;
    return ODX_OK;
}

void odx_netxduo_deinit(odx_netxduo_t *nx) {
    if ((nx == NULL) || !nx->initialized) { return; }
    odx_netxduo_tcp_teardown(nx);
    if (nx->udp_created) {
        (void)nx_udp_socket_unbind(&nx->udp_sock);
        (void)nx_udp_socket_delete(&nx->udp_sock);
        nx->udp_created = false;
    }
    memset(nx, 0, sizeof(*nx));
}

odx_status_t odx_netxduo_poll(odx_netxduo_t *nx, odx_link_t *link, uint32_t now_ms) {
    if ((nx == NULL) || !nx->initialized) { return ODX_ERR_INVALID_ARG; }
    odx_link_t *eff_link = (link != NULL) ? link : nx->bound_link;
    if ((eff_link == NULL) || (eff_link->active_transport != &nx->transport)) {
        odx_netxduo_step_io(nx, eff_link, now_ms);
    }
    return (eff_link != NULL) ? odx_link_poll(eff_link, now_ms) : ODX_OK;
}

const odx_transport_t *odx_netxduo_transport(const odx_netxduo_t *nx) {
    return ((nx != NULL) && nx->initialized) ? &nx->transport : NULL;
}

void odx_netxduo_set_wake(odx_netxduo_t *nx, void (*on_wake)(void *wake_ctx), void *wake_ctx) {
    if (nx == NULL) { return; }
    nx->cfg.on_wake = on_wake;
    nx->cfg.wake_ctx = wake_ctx;
}

odx_status_t odx_netxduo_get_stats(const odx_netxduo_t *nx, odx_netxduo_stats_t *out_stats) {
    if ((nx == NULL) || !nx->initialized || (out_stats == NULL)) { return ODX_ERR_INVALID_ARG; }
    *out_stats = nx->stats;
    return ODX_OK;
}
