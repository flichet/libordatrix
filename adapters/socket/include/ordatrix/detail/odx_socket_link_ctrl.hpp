/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_socket_link_ctrl.hpp
 * @brief Socket connection lifecycle and status accessors built on `ThreadedLinkCommonControl`.
 */
#ifndef ORDATRIX_DETAIL_SOCKET_LINK_CTRL_HPP
#define ORDATRIX_DETAIL_SOCKET_LINK_CTRL_HPP

#include <cstring>
#include <mutex>
#include <string>

#include "ordatrix/detail/odx_socket_link_base.hpp"
#include "ordatrix/detail/odx_threaded_link_ctrl.hpp"

namespace odx {
namespace socket_detail {

/** @brief Socket-specific connection, listener, and endpoint accessors for `SocketLink`. */
class SocketLinkControl : public host_detail::ThreadedLinkCommonControl<SocketLinkCore> {
public:
    SocketLinkControl(const SocketLinkControl &) = delete;
    SocketLinkControl &operator=(const SocketLinkControl &) = delete;

    /** @brief Bind non-blocking TCP/UDP listener endpoints on `bind_ip` (spawns worker if `auto_worker`). */
    Status listen(const char *bind_ip, uint16_t tcp_port = 0U, uint16_t udp_port = 0U, int32_t backlog = 4) {
        if (in_sync_cb() || in_worker_thread()) { return Status::TxBusy; }
        std::lock_guard<std::mutex> life_lk(life_mtx_);
        Status st = listen_under_life_locked(bind_ip, tcp_port, udp_port, backlog);
        if (ok(st) && opts_.auto_worker) {
            std::lock_guard<std::recursive_mutex> lk(mtx_);
            start_worker_locked();
        }
        return st;
    }

    /** @brief Bind listener endpoints and start background I/O worker thread. */
    Status listen_and_start(const char *bind_ip, uint16_t tcp_port = 0U, uint16_t udp_port = 0U, int32_t backlog = 4) {
        if (in_sync_cb() || in_worker_thread()) { return Status::TxBusy; }
        std::lock_guard<std::mutex> life_lk(life_mtx_);
        Status st = listen_under_life_locked(bind_ip, tcp_port, udp_port, backlog);
        if (!ok(st)) { return st; }
        std::lock_guard<std::recursive_mutex> lk(mtx_);
        start_worker_locked();
        return Status::Ok;
    }

    /** @brief Connect TCP/UDP sockets to remote `host_ip:tcp_port` synchronously up to
     * `timeout_ms` (spawns worker if `auto_worker`). */
    Status connect(const char *host_ip, uint16_t tcp_port, uint16_t udp_port = 0U, uint32_t timeout_ms = 2000U,
                   bool auto_discover = true) {
        if (in_sync_cb() || in_worker_thread()) { return Status::TxBusy; }
        if ((host_ip == nullptr) || (host_ip[0] == '\0') || (tcp_port == 0U)) { return Status::InvalidArg; }
        std::lock_guard<std::mutex> life_lk(life_mtx_);
        Status st = connect_under_life_locked(host_ip, tcp_port, udp_port, timeout_ms, auto_discover);
        if (ok(st) && opts_.auto_worker) {
            std::lock_guard<std::recursive_mutex> lk(mtx_);
            start_worker_locked();
        }
        return st;
    }

    /** @brief Connect to remote `host_ip:tcp_port` and start background I/O worker thread. */
    Status connect_and_start(const char *host_ip, uint16_t tcp_port, uint16_t udp_port = 0U,
                             uint32_t timeout_ms = 2000U, bool auto_discover = true) {
        if (in_sync_cb() || in_worker_thread()) { return Status::TxBusy; }
        if ((host_ip == nullptr) || (host_ip[0] == '\0') || (tcp_port == 0U)) { return Status::InvalidArg; }
        std::lock_guard<std::mutex> life_lk(life_mtx_);
        Status st = connect_under_life_locked(host_ip, tcp_port, udp_port, timeout_ms, auto_discover);
        if (!ok(st)) { return st; }
        std::lock_guard<std::recursive_mutex> lk(mtx_);
        start_worker_locked();
        return Status::Ok;
    }

    /** @brief Return bound TCP listener port (0 if closed). */
    uint16_t tcp_port() const noexcept {
        std::lock_guard<std::recursive_mutex> lk(mtx_);
        return listener_open_ ? odx_sock_tcp_listener_port(&listener_) : 0U;
    }

    /** @brief Return bound local UDP port (0 if closed). */
    uint16_t udp_port() const noexcept {
        std::lock_guard<std::recursive_mutex> lk(mtx_);
        return udp_open_ ? odx_sock_udp_local_port(&udp_) : 0U;
    }

    /** @brief Return true while TCP session channel is open and connected. */
    bool is_tcp_connected() const noexcept {
        std::lock_guard<std::recursive_mutex> lk(mtx_);
        return tcp_open_ && odx_sock_tcp_is_connected(&tcp_);
    }

    /** @brief Return true when a valid UDP peer endpoint has been configured or discovered. */
    bool has_udp_peer() const noexcept {
        std::lock_guard<std::recursive_mutex> lk(mtx_);
        return udp_open_ && udp_.has_peer;
    }

    /** @brief Return remote peer IPv4 address string (`""` if disconnected). */
    std::string peer_ip() const {
        std::lock_guard<std::recursive_mutex> lk(mtx_);
        return std::string(odx_sock_tcp_peer_ip(&tcp_));
    }

    /** @brief Return accumulated lost datagram telemetry packet count. */
    uint64_t udp_packets_lost() const noexcept { return dgram_packets_lost(); }

protected:
    using host_detail::ThreadedLinkCommonControl<SocketLinkCore>::ThreadedLinkCommonControl;
    ~SocketLinkControl() = default;

private:
    Status listen_under_life_locked(const char *bind_ip, uint16_t tcp_port_arg, uint16_t udp_port_arg,
                                    int32_t backlog) {
        stop_for_lifecycle_locked();
        std::lock_guard<std::recursive_mutex> lk(mtx_);
        if (!ok(init_st_)) { return init_st_; }
        if (bind_ip == nullptr) { return Status::InvalidArg; }
        odx_status_t lst = odx_sock_tcp_listen(&listener_, bind_ip, tcp_port_arg, backlog);
        if (lst != ODX_OK) { return to_status(lst); }
        listener_open_ = true;
        if (opts_.enable_udp) {
            odx_status_t ust = odx_sock_udp_open(&udp_, bind_ip, udp_port_arg);
            if (ust != ODX_OK) {
                close_all_locked();
                return to_status(ust);
            }
            udp_open_ = true;
            odx_link_set_local_dgram_ep(&link_, odx_sock_udp_local_port(&udp_));
            link_.has_dgram_tx = false;
        } else {
            odx_link_set_local_dgram_ep(&link_, 0U);
        }
        stop_requested_.store(false, std::memory_order_release);
        clear_remote_state_locked();
        return Status::Ok;
    }

    Status connect_under_life_locked(const char *host_ip, uint16_t tcp_port_arg, uint16_t udp_port_arg,
                                     uint32_t timeout_ms, bool auto_discover) {
        stop_for_lifecycle_locked();
        if (!ok(init_st_)) { return init_st_; }
        std::unique_lock<std::mutex> op_lk(op_mtx_);
        {
            std::lock_guard<std::recursive_mutex> lk(mtx_);
            clear_live_rx_locked();
            if (opts_.enable_udp) {
                const char *udp_bind = (std::strcmp(host_ip, "127.0.0.1") == 0) ? "127.0.0.1" : "0.0.0.0";
                odx_status_t ust = odx_sock_udp_open(&udp_, udp_bind, udp_port_arg);
                if (ust != ODX_OK) {
                    clear_catalog_cache_locked();
                    return to_status(ust);
                }
                udp_open_ = true;
                odx_link_set_local_dgram_ep(&link_, odx_sock_udp_local_port(&udp_));
            } else {
                odx_link_set_local_dgram_ep(&link_, 0U);
            }
            odx_status_t tst = odx_sock_tcp_connect(&tcp_, host_ip, tcp_port_arg, timeout_ms);
            if (tst != ODX_OK) {
                close_all_locked();
                clear_catalog_cache_locked();
                return to_status(tst);
            }
            tcp_open_ = true;
            stop_requested_.store(false, std::memory_order_release);
            Status rst = reinit_tcp_locked();
            if (!ok(rst)) {
                close_all_locked();
                clear_catalog_cache_locked();
                return rst;
            }
            if (!link_.unified_mode) { link_.has_dgram_tx = false; }
        }
        LinkHelloInfo hello{};
        Status hst = hello_handshake_under_op(timeout_ms, hello);
        if (!ok(hst)) { return abort_connect_locked(op_lk, hst); }
        Status dst = finish_discovery_under_op(hello, timeout_ms, auto_discover);
        if (!ok(dst)) { return abort_connect_locked(op_lk, dst); }
        return Status::Ok;
    }
};

} /* namespace socket_detail */
} /* namespace odx */

#endif /* ORDATRIX_DETAIL_SOCKET_LINK_CTRL_HPP */
