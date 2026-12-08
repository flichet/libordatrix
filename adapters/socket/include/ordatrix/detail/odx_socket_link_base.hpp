/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_socket_link_base.hpp
 * @brief Internal OS socket transport hooks for `SocketLink`.
 */
#ifndef ORDATRIX_DETAIL_SOCKET_LINK_BASE_HPP
#define ORDATRIX_DETAIL_SOCKET_LINK_BASE_HPP

#include <mutex>

#include "ordatrix/detail/odx_socket_link_types.hpp"
#include "ordatrix/detail/odx_threaded_link_core.hpp"

namespace odx {
/** @cond INTERNAL */
namespace socket_detail {

inline host_detail::ThreadedLinkCfg to_threaded_cfg(const SocketLinkOptions &opts) noexcept {
    host_detail::ThreadedLinkCfg cfg{};
    cfg.sbo_ttl_ms = opts.sbo_ttl_ms;
    cfg.req_timeout_ms = opts.req_timeout_ms;
    cfg.dgram_ttl_ms = opts.udp_ttl_ms;
    cfg.dgram_flush_interval_ms = opts.udp_flush_interval_ms;
    cfg.dgram_watchdog_ms = opts.udp_watchdog_ms;
    cfg.hb_interval_ms = opts.hb_interval_ms;
    cfg.hb_timeout_ms = opts.hb_timeout_ms;
    cfg.expected_node_id = opts.expected_node_id;
    cfg.peer_node_id = opts.peer_node_id;
    cfg.dgram_max_frame =
        opts.enable_udp ? ((opts.max_frame_size != 0U) ? opts.max_frame_size : ODX_SOCK_DEFAULT_UDP_FRAME) : 0U;
    cfg.pipe_max_frame = (opts.max_frame_size != 0U) ? opts.max_frame_size : ODX_SOCK_DEFAULT_TCP_FRAME;
    cfg.transport_caps = ODX_TRANSPORT_CAP_RELIABLE_PIPE;
    cfg.crc_profile = opts.crc_profile;
    cfg.strict_hd6 = opts.strict_hd6;
    return cfg;
}

inline void disconnect_socket_link(odx_sock_tcp_t &tcp, bool &tcp_open, odx_sock_udp_t &udp, bool udp_open,
                                   odx_link_t &link) noexcept {
    odx_sock_tcp_close(&tcp);
    tcp_open = false;
    if (udp_open) {
        udp.has_peer = false;
        udp.peer_addr_be = 0U;
        udp.peer_port_host = 0U;
    }
    odx_link_on_disconnect(&link);
    odx_session_abort_txn(&link.session, ODX_ERR_IO);
    odx_link_cancel_pending_schema(&link, ODX_ERR_IO);
    link.has_pipe = false;
    link.has_dgram_tx = false;
}

inline void drain_udp_sock_rx(odx_sock_udp_t &udp, bool udp_open, bool tcp_open, odx_link_t &link, uint8_t *rx_buf,
                              uint16_t cap) noexcept {
    for (int iter = 0; udp_open && (iter < 64); ++iter) {
        uint16_t ulen = 0U;
        odx_status_t ust = odx_sock_udp_recv(&udp, rx_buf, cap, &ulen);
        if ((ust != ODX_OK) || (ulen == 0U)) { break; }
        if (tcp_open) { (void)odx_link_feed_dgram(&link, rx_buf, ulen, odx_sock_now_ms()); }
    }
}

inline void drain_tcp_sock_rx(odx_sock_tcp_t &tcp, bool &tcp_open, odx_sock_udp_t &udp, bool udp_open, odx_link_t &link,
                              uint8_t *rx_buf, size_t cap) noexcept {
    for (int iter = 0; tcp_open && (iter < 64); ++iter) {
        size_t got = 0U;
        odx_status_t tst = odx_sock_tcp_recv(&tcp, rx_buf, cap, &got);
        if (tst != ODX_OK) {
            if (tst == ODX_ERR_IO) { disconnect_socket_link(tcp, tcp_open, udp, udp_open, link); }
            break;
        }
        if (got == 0U) { break; }
        (void)odx_link_feed_bytes(&link, rx_buf, got);
    }
}

class SocketLinkCore : public host_detail::ThreadedLinkCoreBase {
protected:
    explicit SocketLinkCore(uint16_t node_id, uint32_t boot_id, const SocketLinkOptions &opts)
        : ThreadedLinkCoreBase(node_id, to_threaded_cfg(opts)), opts_(opts) {
        udp_.fd = -1;
        tcp_.fd = -1;
        listener_.fd = -1;
        if (!rt_.ok()) {
            init_st_ = Status::Io;
            return;
        }
        init_core_buffers(boot_id, odx_sock_generate_boot_id(), opts_.enable_udp ? &udp_io_ : nullptr,
                          opts_.enable_udp ? &udp_ : nullptr, &tcp_io_, &tcp_, &SocketLinkCore::cb_hello_ep);
    }

    ~SocketLinkCore() = default;

    bool stream_ready_locked() const noexcept { return link_.has_dgram_tx && (opts_.enable_udp || tcp_open_); }
    bool is_io_active_locked() const noexcept { return udp_open_ || tcp_open_ || listener_open_; }
    bool is_pipe_open_locked() const noexcept { return tcp_open_; }
    static uint32_t transport_now_ms() noexcept { return odx_sock_now_ms(); }

    Status reinit_tcp_locked() noexcept {
        uint32_t prev_seq = 0U;
        uint32_t prev_frag_gid = 0U;
        odx_status_t st = reinit_pipe_begin_locked(&tcp_io_, &tcp_, prev_seq, prev_frag_gid);
        if (st == ODX_OK) {
            if (!link_.unified_mode) {
                if (udp_open_) {
                    uint8_t discard[ODX_MAX_FRAME_SIZE];
                    uint16_t dlen = 0U;
                    for (int iter = 0; iter < 512; ++iter) {
                        if (odx_sock_udp_recv(&udp_, discard, sizeof(discard), &dlen) != ODX_OK) { break; }
                    }
                    udp_.has_peer = false;
                    udp_.peer_addr_be = 0U;
                    udp_.peer_port_host = 0U;
                }
                link_.has_dgram_tx = false;
            }
            const uint16_t d_mtu = link_.unified_mode ? link_.session.effective_max_frame : link_.cfg.dgram_max_frame;
            reinit_dgram_finish_locked(st, d_mtu, false, prev_seq, prev_frag_gid);
        } else {
            cv_.notify_all();
        }
        return to_status(st);
    }

    void close_all_locked() noexcept {
        if (tcp_open_) {
            odx_sock_tcp_close(&tcp_);
            tcp_open_ = false;
        }
        if (udp_open_) {
            odx_sock_udp_close(&udp_);
            udp_open_ = false;
        }
        if (listener_open_) {
            odx_sock_tcp_listener_close(&listener_);
            listener_open_ = false;
        }
        close_link_state_locked();
    }

    void wait_io_under_lock(std::unique_lock<std::recursive_mutex> &lk, uint32_t wait_ms) noexcept {
        if (listener_open_ && !tcp_open_) {
            odx_sock_tcp_listener_t lst_snap = listener_;
            lk.unlock();
            (void)odx_sock_tcp_listener_wait(&lst_snap, wait_ms);
            lk.lock();
            return;
        }
        const bool has_u = udp_open_;
        const bool has_t = tcp_open_ && tcp_.connected;
        if (!has_u && !has_t) { return; }
        odx_sock_udp_t udp_snap = udp_;
        odx_sock_tcp_t tcp_snap = tcp_;
        const bool wait_w = has_t && link_.has_pipe && (link_.session.tx_count > 0U);
        lk.unlock();
        (void)odx_sock_wait_io(has_u ? &udp_snap : nullptr, has_t ? &tcp_snap : nullptr, wait_w, wait_ms);
        lk.lock();
    }

    void poll_accept_locked() noexcept {
        if (listener_open_ && !tcp_open_) {
            odx_sock_tcp_t conn{};
            conn.fd = -1;
            if (odx_sock_tcp_accept(&listener_, &conn) == ODX_OK) {
                tcp_ = conn;
                tcp_open_ = true;
                rx_map_.clear();
                (void)reinit_tcp_locked();
            }
        }
    }

    void drain_rx_locked() noexcept {
        uint8_t rx_buf[ODX_MAX_FRAME_SIZE];
        drain_udp_sock_rx(udp_, udp_open_, tcp_open_, link_, rx_buf, static_cast<uint16_t>(sizeof(rx_buf)));
        drain_tcp_sock_rx(tcp_, tcp_open_, udp_, udp_open_, link_, rx_buf, sizeof(rx_buf));
    }

    Status after_hello_under_op_locked(const LinkHelloInfo &out_info) noexcept {
        if (opts_.enable_udp && (out_info.dgram_ep != 0U) && (tcp_.peer_ip[0] != '\0')) {
            odx_status_t pst = odx_sock_udp_set_peer(&udp_, tcp_.peer_ip, out_info.dgram_ep);
            if (pst != ODX_OK) { return to_status(pst); }
            odx_dgram_tx_set_dst_node_id(&link_.dgram_tx, link_.dst_node_id);
            link_.has_dgram_tx = true;
        }
        return Status::Ok;
    }

    static void cb_hello_ep(void *ctx, uint16_t remote_dgram_ep) {
        auto *self = static_cast<SocketLinkCore *>(ctx);
        if (self->udp_open_ && (self->tcp_.peer_ip[0] != '\0') && (remote_dgram_ep != 0U)) {
            if (odx_sock_udp_set_peer(&self->udp_, self->tcp_.peer_ip, remote_dgram_ep) == ODX_OK) {
                odx_dgram_tx_set_dst_node_id(&self->link_.dgram_tx, self->link_.dst_node_id);
                self->link_.has_dgram_tx = true;
            }
        }
        self->cv_.notify_all();
    }

    SocketRuntime rt_{};
    SocketLinkOptions opts_{};
    odx_sock_udp_t udp_{};
    odx_sock_tcp_t tcp_{};
    odx_sock_tcp_listener_t listener_{};
    odx_dgram_io_t udp_io_{odx_sock_dgram_io()};
    odx_pipe_io_t tcp_io_{odx_sock_pipe_io()};
    bool udp_open_{false};
    bool tcp_open_{false};
    bool listener_open_{false};
};

} /* namespace socket_detail */
/** @endcond */
} /* namespace odx */

#endif /* ORDATRIX_DETAIL_SOCKET_LINK_BASE_HPP */
