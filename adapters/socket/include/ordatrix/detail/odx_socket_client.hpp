/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_socket_client.hpp
 * @brief Synchronous/callback host client helper (`HostClient`) built atop `SocketPeer`.
 */
#ifndef ORDATRIX_DETAIL_SOCKET_CLIENT_HPP
#define ORDATRIX_DETAIL_SOCKET_CLIENT_HPP

#include <cstdint>
#include <cstring>
#include <functional>
#include <span>
#include <utility>
#include <vector>

#ifndef ORDATRIX_SOCKET_HPP
#include "ordatrix/odx_socket.hpp"
#endif

namespace odx {
namespace sock_detail {

/** @cond INTERNAL */

struct TelemetrySub {
    uint16_t schema_id{0U};
    std::function<void(uint32_t, std::span<const uint8_t>)> dispatch{};
};

struct SchemaWait {
    bool active{false};
    uint32_t req_id{0U};
    uint16_t schema_id{0U};
    bool done{false};
    Status status{Status::Timeout};
    SchemaView *out_view{nullptr};
};

inline Status decode_nack_payload_status(std::span<const uint8_t> payload) noexcept {
    if (payload.size() != ODX_NACK_PAYLOAD_SIZE) { return Status::Rejected; }
    int32_t raw_st = odx_le_read_i32(payload.data() + 4U);
    if (raw_st > 0) { return Status::InvalidArg; }
    return (raw_st < 0) ? to_status(static_cast<odx_status_t>(raw_st)) : Status::Rejected;
}

struct ClientHandler {
    std::vector<TelemetrySub> telemetry_subs{};
    SchemaWait schema_wait{};

    void on_telemetry(const odx_hdr_t &hdr, std::span<const uint8_t> rec) {
        for (auto &sub : telemetry_subs) {
            if (sub.schema_id == hdr.schema_or_cmd) {
                sub.dispatch(hdr.tick_ms, rec);
                return;
            }
        }
    }

    void on_schema_resp(const odx_hdr_t &hdr, std::span<const uint8_t> payload) {
        if (schema_wait.active && (hdr.seq_or_req_id == schema_wait.req_id) &&
            (hdr.schema_or_cmd == schema_wait.schema_id) && (schema_wait.out_view != nullptr)) {
            schema_wait.status = schema_wait.out_view->decode(payload);
            schema_wait.done = true;
        }
    }

    void on_response(const odx_hdr_t &hdr, std::span<const uint8_t> payload) {
        if (schema_wait.active && (hdr.seq_or_req_id == schema_wait.req_id) && (hdr.msg_type == ODX_MSG_NACK)) {
            schema_wait.status = decode_nack_payload_status(payload);
            schema_wait.done = true;
        }
    }
};

/** @endcond */

} /* namespace sock_detail */

/** @brief High-level host client supporting telemetry subscriptions, schema fetch, and sync/async
 * commands. */
class HostClient {
public:
    /** @brief Construct a host client with local `host_node_id` and optional `boot_id`. */
    explicit HostClient(uint16_t host_node_id = 0x0100U, uint32_t boot_id = 0U) noexcept
        : peer_(host_node_id, boot_id, ODX_NODE_ID_ANY) {}

    HostClient(const HostClient &) = delete;
    HostClient &operator=(const HostClient &) = delete;
    ~HostClient() = default;

    /** @brief Connect TCP socket and bind UDP listener for receiving telemetry from
     * `host_ip:tcp_port`. */
    Status connect(const char *host_ip, uint16_t tcp_port, uint16_t udp_listen_port = 0U,
                   uint16_t expected_node_id = ODX_NODE_ID_ANY, uint32_t timeout_ms = 2000U) {
        if (host_ip == nullptr) { return Status::InvalidArg; }
        peer_.set_expected_node_id(expected_node_id);
        const char *udp_bind = (std::strcmp(host_ip, "127.0.0.1") == 0) ? "127.0.0.1" : "0.0.0.0";
        Status ust = peer_.open_udp(handler_, udp_bind, udp_listen_port);
        if (!ok(ust)) { return ust; }
        Status tst = peer_.connect_tcp(handler_, host_ip, tcp_port, timeout_ms, ODX_SBO_DEFAULT_TTL_MS, 0U);
        if (!ok(tst)) {
            peer_.close();
            return tst;
        }
        return Status::Ok;
    }

    /** @brief Register typed telemetry callback `fn(tick_ms, sample)` for reflected struct
     * `Sample`. */
    template <ReflectedStruct Sample, typename Fn> void on_telemetry(Fn &&fn) {
        uint16_t sid = schema_id_v<Sample>;
        auto disp = [f = std::forward<Fn>(fn)](uint32_t tick_ms, std::span<const uint8_t> rec) mutable {
            Sample sample{};
            if (ok(unpack_record<Sample>(rec, sample))) { f(tick_ms, sample); }
        };
        for (auto &sub : handler_.telemetry_subs) {
            if (sub.schema_id == sid) {
                sub.dispatch = std::move(disp);
                return;
            }
        }
        handler_.telemetry_subs.push_back(sock_detail::TelemetrySub{sid, std::move(disp)});
    }

    /** @brief Poll underlying sockets and protocol state machines up to `wait_ms`. */
    Status poll(uint32_t wait_ms = 0U) noexcept { return peer_.poll(wait_ms); }

    /** @brief Block and poll until schema `schema_id` manifest is fetched into `out_schema`. */
    Status fetch_schema_sync(uint16_t schema_id, SchemaView &out_schema, uint32_t timeout_ms = 2000U) {
        uint32_t req_id = 0U;
        handler_.schema_wait = sock_detail::SchemaWait{true, 0U, schema_id, false, Status::Timeout, &out_schema};
        Status st = peer_.tcp().send_schema_req(schema_id, &req_id);
        if (!ok(st)) {
            handler_.schema_wait.active = false;
            return st;
        }
        handler_.schema_wait.req_id = req_id;
        Status wst = wait_schema_poll(req_id, timeout_ms);
        handler_.schema_wait.active = false;
        return ok(wst) ? handler_.schema_wait.status : wst;
    }

    /** @brief Start asynchronous reflected parameter command `cmd_id`. */
    template <ReflectedStruct Params, typename Fn>
    Status exec(uint16_t cmd_id, const Params &params, Fn &&on_done, uint32_t timeout_ms = 2000U,
                uint32_t *req_id = nullptr) {
        return peer_.tcp().exec(cmd_id, params, std::forward<Fn>(on_done), timeout_ms, req_id);
    }

    /** @brief Start asynchronous reflected SBO critical command `cmd_id`. */
    template <ReflectedStruct Params, typename Fn>
    Status exec_critical(uint16_t cmd_id, const Params &params, Fn &&on_done, uint32_t timeout_ms = 2000U,
                         uint32_t *req_id = nullptr) {
        return peer_.tcp().exec_critical(cmd_id, params, std::forward<Fn>(on_done), timeout_ms, req_id);
    }

    /** @brief Synchronously execute reflected parameter command `cmd_id` while polling socket I/O.
     */
    template <ReflectedStruct Params>
    Status exec_sync(uint16_t cmd_id, const Params &params, uint32_t timeout_ms = 2000U, CmdResult *out_res = nullptr) {
        return run_sync_txn(cmd_id, timeout_ms, out_res,
                            [&](auto &&cb) { return peer_.tcp().exec(cmd_id, params, cb, timeout_ms); });
    }

    /** @brief Synchronously execute parameterless command `cmd_id` while polling socket I/O. */
    Status exec_sync(uint16_t cmd_id, uint32_t timeout_ms = 2000U, CmdResult *out_res = nullptr) {
        return run_sync_txn(cmd_id, timeout_ms, out_res,
                            [&](auto &&cb) { return peer_.tcp().exec(cmd_id, cb, timeout_ms); });
    }

    /** @brief Synchronously execute two-phase SBO command `cmd_id` with reflected `params`. */
    template <ReflectedStruct Params>
    Status exec_critical_sync(uint16_t cmd_id, const Params &params, uint32_t timeout_ms = 2000U,
                              CmdResult *out_res = nullptr) {
        return run_sync_txn(cmd_id, timeout_ms, out_res,
                            [&](auto &&cb) { return peer_.tcp().exec_critical(cmd_id, params, cb, timeout_ms); });
    }

    /** @brief Synchronously execute parameterless two-phase SBO command `cmd_id`. */
    Status exec_critical_sync(uint16_t cmd_id, uint32_t timeout_ms = 2000U, CmdResult *out_res = nullptr) {
        return run_sync_txn(cmd_id, timeout_ms, out_res,
                            [&](auto &&cb) { return peer_.tcp().exec_critical(cmd_id, cb, timeout_ms); });
    }

    /** @brief Return local bound UDP port. */
    uint16_t udp_local_port() const noexcept { return peer_.udp_local_port(); }
    /** @brief Return true when TCP transport is connected. */
    bool is_connected() const noexcept { return peer_.is_tcp_connected(); }
    /** @brief Close UDP and TCP sockets. */
    void close() noexcept { peer_.close(); }
    /** @brief Access underlying `SocketPeer` instance. */
    SocketPeer<16384U, 8192U, 8192U> &peer() noexcept { return peer_; }

private:
    void cancel_pending_schema_req(uint32_t req_id) noexcept {
        if (peer_.tcp().raw()->pending_req.active && (peer_.tcp().raw()->pending_req.req_id == req_id)) {
            peer_.tcp().raw()->pending_req.active = false;
        }
    }

    Status wait_schema_poll(uint32_t req_id, uint32_t timeout_ms) noexcept {
        uint32_t start = odx_sock_now_ms();
        for (;;) {
            Status pst = poll(5U);
            if (handler_.schema_wait.done) { return Status::Ok; }
            if (!ok(pst)) {
                cancel_pending_schema_req(req_id);
                return pst;
            }
            if ((timeout_ms > 0U) && ((odx_sock_now_ms() - start) >= timeout_ms)) {
                cancel_pending_schema_req(req_id);
                return Status::Timeout;
            }
        }
    }

    bool poll_sync_txn_wait(uint16_t cmd_id, uint32_t timeout_ms, const bool &done, CmdResult &local_res) noexcept {
        uint32_t start_ms = odx_sock_now_ms();
        for (;;) {
            Status pst = poll(5U);
            if (done) { return false; }
            if (!ok(pst) && (pst != Status::Timeout)) {
                local_res = CmdResult{pst, NackReason::None, cmd_id, 0U, false};
                return true;
            }
            if ((timeout_ms > 0U) && ((odx_sock_now_ms() - start_ms) >= (timeout_ms + 150U))) {
                local_res = CmdResult{Status::Timeout, NackReason::None, cmd_id, 0U, false};
                return true;
            }
        }
    }

    template <typename Starter>
    Status run_sync_txn(uint16_t cmd_id, uint32_t timeout_ms, CmdResult *out_res, Starter &&start) {
        bool done = false;
        CmdResult local_res{};
        Status st = start([&](const CmdResult &r) {
            local_res = r;
            done = true;
        });
        if (!ok(st)) {
            if (out_res != nullptr) { *out_res = CmdResult{st, NackReason::None, cmd_id, 0U, false}; }
            return st;
        }
        if (poll_sync_txn_wait(cmd_id, timeout_ms, done, local_res)) { peer_.tcp().cancel_txn(); }
        if (out_res != nullptr) { *out_res = local_res; }
        return local_res.status;
    }

    sock_detail::ClientHandler handler_{};
    SocketPeer<16384U, 8192U, 8192U> peer_;
};

} /* namespace odx */

#endif /* ORDATRIX_DETAIL_SOCKET_CLIENT_HPP */
