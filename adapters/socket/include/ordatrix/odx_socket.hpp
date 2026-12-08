/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_socket.hpp
 * @brief Umbrella C++20 OS socket adapter providing `TcpListener`, `SocketPeer`, `HostClient`, and
 * `SocketLink`.
 */
#ifndef ORDATRIX_SOCKET_HPP
#define ORDATRIX_SOCKET_HPP

#include <array>
#include <cstdint>
#include <cstring>
#include <functional>
#include <span>
#include <utility>
#include <vector>

#include "ordatrix/odx_socket.h"
#include "ordatrix/ordatrix.hpp"
#include "ordatrix/detail/odx_socket_link_types.hpp"

namespace odx {

/** @brief Non-blocking RAII TCP server listener accepting client connections. */
class TcpListener {
public:
    TcpListener() noexcept {
        lst_.fd = -1;
        lst_.is_open = false;
    }
    TcpListener(const TcpListener &) = delete;
    TcpListener &operator=(const TcpListener &) = delete;
    ~TcpListener() { close(); }

    /** @brief Bind and start listening on IPv4 `bind_ip:port`. */
    Status listen(const char *bind_ip = "127.0.0.1", uint16_t port = 0U, int32_t backlog = 4) noexcept {
        close();
        return to_status(odx_sock_tcp_listen(&lst_, bind_ip, port, backlog));
    }

    /** @brief Return bound local TCP listening port (0 when closed). */
    uint16_t port() const noexcept { return odx_sock_tcp_listener_port(&lst_); }

    /** @brief Wait up to `timeout_ms` for an incoming TCP connection. */
    Status wait(uint32_t timeout_ms = 0U) const noexcept {
        return to_status(odx_sock_tcp_listener_wait(&lst_, timeout_ms));
    }

    /** @brief Accept a pending TCP connection into `out_conn`. */
    Status accept(odx_sock_tcp_t &out_conn) noexcept { return to_status(odx_sock_tcp_accept(&lst_, &out_conn)); }

    /** @brief Close listening socket handle. */
    void close() noexcept { odx_sock_tcp_listener_close(&lst_); }

private:
    SocketRuntime rt_{};
    odx_sock_tcp_listener_t lst_{};
};

namespace sock_detail {

/** @cond INTERNAL */

template <typename UdpTx, typename UdpRx>
inline void poll_udp_peer(odx_sock_udp_t &udp, UdpTx &udp_tx, UdpRx &udp_rx, uint32_t now_ms, Status &res) noexcept {
    std::array<uint8_t, ODX_MAX_FRAME_SIZE> dgram{};
    for (;;) {
        uint16_t dlen = 0U;
        odx_status_t rst = odx_sock_udp_recv(&udp, dgram.data(), static_cast<uint16_t>(dgram.size()), &dlen);
        if (rst == ODX_ERR_INCOMPLETE) { break; }
        if (rst != ODX_OK) {
            res = to_status(rst);
            break;
        }
        if (dlen > 0U) { (void)udp_rx.feed(std::span<const uint8_t>(dgram.data(), dlen), now_ms); }
    }
    Status ust = udp_tx.poll(now_ms);
    if (!ok(ust) && ok(res)) { res = ust; }
    Status wst = udp_rx.poll(now_ms);
    if (!ok(wst) && ok(res)) { res = wst; }
}

template <typename TcpSess>
inline void poll_tcp_peer(odx_sock_tcp_t &tcp, bool &tcp_open, TcpSess &tcp_sess, uint32_t now_ms,
                          Status &res) noexcept {
    std::array<uint8_t, 4096U> buf{};
    for (;;) {
        size_t n = 0U;
        odx_status_t rst = odx_sock_tcp_recv(&tcp, buf.data(), buf.size(), &n);
        if (rst != ODX_OK) {
            odx_sock_tcp_close(&tcp);
            tcp_open = false;
            tcp_sess.abort_txn(to_status(rst));
            res = to_status(rst);
            return;
        }
        if (n == 0U) { break; }
        Status fst = tcp_sess.feed(std::span<const uint8_t>(buf.data(), n));
        if (!ok(fst) && ok(res)) { res = fst; }
    }
    Status pst = tcp_sess.poll(now_ms);
    if (!ok(pst)) {
        if (pst == Status::Io) {
            odx_sock_tcp_close(&tcp);
            tcp_open = false;
            tcp_sess.abort_txn(pst);
        }
        res = pst;
    }
}

/** @endcond */

} /* namespace sock_detail */

/** @brief Low-level non-blocking dual UDP/TCP Ordatrix endpoint owning protocol TX/RX buffers. */
template <size_t RxCap = 8192U, size_t TxCap = 8192U, size_t ReasmCap = 4096U> class SocketPeer {
public:
    /** @brief Construct an endpoint with `node_id`, optional non-zero `boot_id`, and
     * `expected_node_id`. */
    explicit SocketPeer(uint16_t node_id, uint32_t boot_id = 0U, uint16_t expected_node_id = ODX_NODE_ID_ANY) noexcept
        : node_id_(node_id), boot_id_(boot_id != 0U ? boot_id : odx_sock_generate_boot_id()),
          expected_node_id_(expected_node_id) {
        udp_.fd = -1;
        udp_.is_open = false;
        tcp_.fd = -1;
        tcp_.is_open = false;
    }

    SocketPeer(const SocketPeer &) = delete;
    SocketPeer &operator=(const SocketPeer &) = delete;
    ~SocketPeer() { close(); }

    /** @brief Update allowed peer `expected_node_id` on both UDP and TCP receivers. */
    void set_expected_node_id(uint16_t expected_node_id) noexcept {
        expected_node_id_ = expected_node_id;
        if (udp_open_) { udp_rx_.raw()->cfg.expected_node_id = expected_node_id; }
        if (tcp_open_) { tcp_sess_.raw()->cfg.expected_node_id = expected_node_id; }
    }

    /** @brief Bind UDP socket on `bind_ip:bind_port` and configure `DgramTx` / `DgramRx` with
     * `handler`. */
    template <typename Handler>
    Status open_udp(Handler &handler, const char *bind_ip = "0.0.0.0", uint16_t bind_port = 0U, uint16_t ttl_ms = 0U,
                    uint32_t flush_interval_ms = 0U, uint32_t watchdog_timeout_ms = 0U) noexcept {
        odx_sock_udp_close(&udp_);
        udp_open_ = false;
        odx_status_t st = odx_sock_udp_open(&udp_, bind_ip, bind_port);
        if (st != ODX_OK) { return to_status(st); }
        Status tx_st =
            udp_tx_.init(udp_io_, &udp_, node_id_, boot_id_, ttl_ms, flush_interval_ms, ODX_SOCK_DEFAULT_UDP_FRAME);
        if (!ok(tx_st)) {
            odx_sock_udp_close(&udp_);
            return tx_st;
        }
        Status rx_st =
            udp_rx_.init(udp_io_, handler, expected_node_id_, watchdog_timeout_ms, ODX_SOCK_DEFAULT_UDP_FRAME);
        if (!ok(rx_st)) {
            odx_sock_udp_close(&udp_);
            return rx_st;
        }
        udp_open_ = true;
        return Status::Ok;
    }

    /** @brief Set peer IPv4 address and UDP port for outgoing datagrams. */
    Status set_udp_peer(const char *peer_ip, uint16_t peer_port) noexcept {
        return to_status(odx_sock_udp_set_peer(&udp_, peer_ip, peer_port));
    }

    /** @brief Return local bound UDP port (0 if closed). */
    uint16_t udp_local_port() const noexcept { return odx_sock_udp_local_port(&udp_); }

    /** @brief Connect TCP session to remote `host_ip:port` and initialize `handler`. */
    template <typename Handler>
    Status connect_tcp(Handler &handler, const char *host_ip, uint16_t port, uint32_t timeout_ms = 2000U,
                       uint32_t sbo_ttl_ms = ODX_SBO_DEFAULT_TTL_MS,
                       uint32_t req_timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS, uint32_t hb_interval_ms = 0U,
                       uint32_t hb_timeout_ms = 0U) noexcept {
        odx_sock_tcp_close(&tcp_);
        tcp_open_ = false;
        tcp_sess_.abort_txn(Status::Io);
        odx_status_t st = odx_sock_tcp_connect(&tcp_, host_ip, port, timeout_ms);
        if (st != ODX_OK) { return to_status(st); }
        static constexpr uint16_t kDefaultTcpFrame =
            ((TxCap >= ODX_SOCK_DEFAULT_TCP_FRAME) && (RxCap >= (2U * static_cast<size_t>(ODX_SOCK_DEFAULT_TCP_FRAME))))
                ? ODX_SOCK_DEFAULT_TCP_FRAME
                : 0U;
        Status sst = tcp_sess_.init(tcp_io_, &tcp_, handler, node_id_, boot_id_, expected_node_id_, sbo_ttl_ms,
                                    req_timeout_ms, hb_interval_ms, hb_timeout_ms, kDefaultTcpFrame);
        if (!ok(sst)) {
            odx_sock_tcp_close(&tcp_);
            return sst;
        }
        tcp_open_ = true;
        return Status::Ok;
    }

    /** @brief Attach an already-accepted TCP connection into the session wrapper. */
    template <typename Handler>
    Status attach_tcp(Handler &handler, odx_sock_tcp_t &accepted_conn, uint32_t sbo_ttl_ms = ODX_SBO_DEFAULT_TTL_MS,
                      uint32_t req_timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS, uint32_t hb_interval_ms = 0U,
                      uint32_t hb_timeout_ms = 0U) noexcept {
        odx_sock_tcp_close(&tcp_);
        tcp_open_ = false;
        tcp_sess_.abort_txn(Status::Io);
        if (!odx_sock_tcp_is_connected(&accepted_conn)) {
            odx_sock_tcp_close(&accepted_conn);
            return Status::InvalidArg;
        }
        tcp_ = accepted_conn;
        accepted_conn = odx_sock_tcp_t{};
        accepted_conn.fd = -1;
        static constexpr uint16_t kDefaultTcpFrame =
            ((TxCap >= ODX_SOCK_DEFAULT_TCP_FRAME) && (RxCap >= (2U * static_cast<size_t>(ODX_SOCK_DEFAULT_TCP_FRAME))))
                ? ODX_SOCK_DEFAULT_TCP_FRAME
                : 0U;
        Status sst = tcp_sess_.init(tcp_io_, &tcp_, handler, node_id_, boot_id_, expected_node_id_, sbo_ttl_ms,
                                    req_timeout_ms, hb_interval_ms, hb_timeout_ms, kDefaultTcpFrame);
        if (!ok(sst)) {
            odx_sock_tcp_close(&tcp_);
            return sst;
        }
        tcp_open_ = true;
        return Status::Ok;
    }

    /** @brief Wait up to `wait_ms` for I/O readiness, drain UDP/TCP sockets, and poll protocol timers. */
    Status poll(uint32_t wait_ms = 0U) noexcept {
        if (!udp_open_ && !tcp_open_) { return Status::Io; }
        const bool tcp_ready = tcp_open_ && tcp_.connected;
        if (wait_ms > 0U) {
            (void)odx_sock_wait_io(udp_open_ ? &udp_ : nullptr, tcp_ready ? &tcp_ : nullptr,
                                   tcp_ready && (tcp_sess_.tx_queued() > 0U), wait_ms);
        }
        uint32_t now_ms = odx_sock_now_ms();
        Status res = Status::Ok;
        if (udp_open_) { sock_detail::poll_udp_peer(udp_, udp_tx_, udp_rx_, now_ms, res); }
        if (tcp_open_) { sock_detail::poll_tcp_peer(tcp_, tcp_open_, tcp_sess_, now_ms, res); }
        return res;
    }

    /** @brief Close UDP and TCP sockets and abort any active command transaction. */
    void close() noexcept {
        odx_sock_udp_close(&udp_);
        odx_sock_tcp_close(&tcp_);
        udp_open_ = false;
        tcp_open_ = false;
        tcp_sess_.abort_txn(Status::Io);
    }

    /** @brief Access underlying datagram TX wrapper. */
    DgramTx<ODX_MAX_FRAME_SIZE> &udp_tx() noexcept { return udp_tx_; }
    /** @brief Access underlying datagram RX wrapper. */
    DgramRx<ReasmCap> &udp_rx() noexcept { return udp_rx_; }
    /** @brief Access underlying reliable TCP session wrapper. */
    Session<RxCap, TxCap> &tcp() noexcept { return tcp_sess_; }
    /** @brief Return true when TCP transport is currently connected. */
    bool is_tcp_connected() const noexcept { return tcp_open_ && odx_sock_tcp_is_connected(&tcp_); }
    /** @brief Return true when UDP socket is currently open. */
    bool is_udp_open() const noexcept { return udp_open_; }
    /** @brief Return local node identifier. */
    uint16_t node_id() const noexcept { return node_id_; }
    /** @brief Return local session boot epoch identifier. */
    uint32_t boot_id() const noexcept { return boot_id_; }

private:
    SocketRuntime rt_{};
    uint16_t node_id_;
    uint32_t boot_id_;
    uint16_t expected_node_id_;
    odx_sock_udp_t udp_{};
    odx_sock_tcp_t tcp_{};
    odx_dgram_io_t udp_io_{odx_sock_dgram_io()};
    odx_pipe_io_t tcp_io_{odx_sock_pipe_io()};
    bool udp_open_{false};
    bool tcp_open_{false};
    DgramTx<ODX_MAX_FRAME_SIZE> udp_tx_{};
    DgramRx<ReasmCap> udp_rx_{};
    Session<RxCap, TxCap> tcp_sess_{};
};

} /* namespace odx */

#include "ordatrix/detail/odx_socket_client.hpp"
#include "ordatrix/detail/odx_socket_link.hpp"

#endif /* ORDATRIX_SOCKET_HPP */
