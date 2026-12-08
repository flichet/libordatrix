/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_netxduo_node.hpp
 * @brief `NetxDuoOptions` declarative configuration and zero-heap `odx::NetxDuoNode` C++20 facade.
 */
#ifndef ODX_NETXDUO_NODE_HPP
#define ODX_NETXDUO_NODE_HPP

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

#include "ordatrix/odx_netxduo.h"
#include "ordatrix/ordatrix.hpp"

namespace odx {

/** @brief Declarative single-call configuration options for `odx::NetxDuoNode`. */
struct NetxDuoOptions {
    NX_IP *ip = nullptr;            /**< Required NetX Duo IPv4 stack handle. */
    NX_PACKET_POOL *pool = nullptr; /**< Required NetX Duo TX packet pool. */
    UINT tcp_port =
        ODX_NETXDUO_DEFAULT_PORT; /**< Local TCP listen/bind port (`0` selects default `19500` on server). */
    UINT udp_port = 0U;           /**< Local UDP bind port (`0` matches TCP on server, ephemeral on client). */
    ULONG remote_ip = 0U;         /**< Peer IPv4 (`0` -> Server listener, `!= 0` -> Client connector). */
    UINT remote_tcp_port = ODX_NETXDUO_DEFAULT_PORT; /**< Remote TCP port for Client role. */
    UINT remote_udp_port = 0U; /**< Remote UDP port (`0` tracks `remote_tcp_port` or peer `HELLO`). */
    uint32_t connect_timeout_ms =
        2000U;              /**< Client non-blocking TCP connect retry timeout (`0` defaults to `2000 ms`). */
    bool enable_udp = true; /**< Enable dual `NX_UDP_SOCKET` best-effort channel alongside TCP. */
    odx_netxduo_xfer_mode_t xfer_mode =
        ODX_NETXDUO_MODE_ZEROCOPY;                     /**< Zero-copy DMA vs buffered packet extraction mode. */
    uint16_t node_id = 0U;                             /**< Local node ID (`0` = default `1`, else `1..0xFFFE`). */
    uint32_t boot_id = 0U;                             /**< Local reboot epoch (`0` = auto-derive non-zero ID). */
    uint16_t expected_node_id = ODX_NODE_ID_ANY;       /**< Expected peer node ID filter (`0` latches first peer). */
    uint16_t peer_node_id = ODX_NODE_ID_ANY;           /**< Optional multi-drop peer target (`!= 0` selects peer). */
    odx_crc_fn_t crc = nullptr;                        /**< Optional hardware CRC acceleration hook. */
    uint32_t (*get_tick_ms)(void *tick_ctx) = nullptr; /**< Optional monotonic ms clock override. */
    void *tick_ctx = nullptr;                          /**< Opaque caller context passed to `get_tick_ms`. */
    void (*dcache_clean)(void *ctx, const void *addr,
                         size_t len) = nullptr; /**< Optional D-Cache clean hook before TX DMA. */
    void (*dcache_invalidate)(void *ctx, void *addr,
                              size_t len) = nullptr; /**< Optional D-Cache invalidate hook before RX. */
    void *cache_ctx = nullptr;                       /**< Opaque caller context for D-Cache hooks. */
    void (*on_wake)(void *wake_ctx) = nullptr; /**< Optional decoupled wakeup callback invoked by NetX notifies. */
    void *wake_ctx = nullptr;                  /**< Opaque context forwarded to `on_wake`. */
    LinkOptions link{};                        /**< Core Ordatrix timers, identity, and frame limits. */
};

/**
 * @brief Symmetric zero-heap NetX Duo TCP+UDP node composing `odx_netxduo_t` and `odx::Link`.
 *
 * Exposes identical single-call declarative API (`param`, `param_val`, `stream`, `stream_rx`,
 * `cmd`, `push`, `log`, `param_set`, `param_get`, `cmd_send`, `poll`, `next_wait`, `set_wake`)
 * across MCU Ethernet RTOS deployments without ThreadX coupling.
 */
template <size_t MaxEntries = 32U, size_t MaxRxCache = 32U, size_t RxCap = 4096U, size_t TxCap = 2048U>
class NetxDuoNode : public detail::CompositeLinkForwardMixin<NetxDuoNode<MaxEntries, MaxRxCache, RxCap, TxCap>> {
    friend class detail::CompositeLinkForwardMixin<NetxDuoNode>;
    friend class detail::LinkOptMixin<NetxDuoNode>;

public:
    /** @brief Underlying fixed-capacity `odx::Link` alias. */
    using LinkType = Link<MaxEntries, MaxRxCache, RxCap, TxCap>;

    /** @brief Construct an uninitialized zero-heap NetX Duo node. */
    NetxDuoNode() noexcept = default;
    /** @brief Construct and immediately initialize node from `opts` when `ip` and `pool` are valid. */
    explicit NetxDuoNode(const NetxDuoOptions &opts) noexcept {
        if ((opts.ip != nullptr) && (opts.pool != nullptr)) { (void)init(opts); }
    }
    NetxDuoNode(const NetxDuoNode &) = delete;
    NetxDuoNode &operator=(const NetxDuoNode &) = delete;
    NetxDuoNode(NetxDuoNode &&) = delete;
    NetxDuoNode &operator=(NetxDuoNode &&) = delete;
    /** @brief Tear down NetX Duo sockets cleanly upon destruction. */
    ~NetxDuoNode() noexcept { deinit(); }

    /** @brief Initialize NetX Duo sockets and `odx::Link` with event `handler` and `opts`. */
    template <typename Handler>
        requires std::is_class_v<std::remove_cvref_t<Handler>>
    [[nodiscard]] Status init(Handler &handler, const NetxDuoOptions &opts) noexcept {
        deinit();
        odx_netxduo_cfg_t cfg =
            build_netxduo_cfg(opts, udp_scratch_.data(), static_cast<uint16_t>(udp_scratch_.size()));
        Status st = to_status(odx_netxduo_init(&nx_, &cfg));
        if (!ok(st)) { return st; }

        LinkOptions lo = resolve_netxduo_link_opts(opts, static_cast<uint16_t>(nx_.local_udp_port));
        st = link_.init(nx_.transport, &nx_, handler, lo);
        if (!ok(st)) {
            odx_netxduo_deinit(&nx_);
            return st;
        }
        nx_.bound_link = link_.raw();
        return Status::Ok;
    }

private:
    static odx_netxduo_cfg_t build_netxduo_cfg(const NetxDuoOptions &opts, uint8_t *scratch,
                                               uint16_t scratch_cap) noexcept {
        odx_netxduo_cfg_t cfg{};
        odx_netxduo_cfg_init(&cfg);
        cfg.ip = opts.ip;
        cfg.pool = opts.pool;
        cfg.role = (opts.remote_ip == 0U) ? ODX_NETXDUO_ROLE_SERVER : ODX_NETXDUO_ROLE_CLIENT;
        cfg.xfer_mode = opts.xfer_mode;
        cfg.enable_udp = opts.enable_udp;
        cfg.tcp_port = opts.tcp_port;
        cfg.udp_port = opts.udp_port;
        cfg.remote_ip = opts.remote_ip;
        cfg.remote_tcp_port = opts.remote_tcp_port;
        cfg.remote_udp_port = opts.remote_udp_port;
        cfg.connect_timeout_ms = opts.connect_timeout_ms;
        cfg.udp_rx_scratch = scratch;
        cfg.udp_rx_scratch_cap = scratch_cap;
        cfg.dcache_clean = opts.dcache_clean;
        cfg.dcache_invalidate = opts.dcache_invalidate;
        cfg.cache_ctx = opts.cache_ctx;
        cfg.get_tick_ms = opts.get_tick_ms;
        cfg.tick_ctx = opts.tick_ctx;
        cfg.crc = opts.crc;
        cfg.on_wake = opts.on_wake;
        cfg.wake_ctx = opts.wake_ctx;
        return cfg;
    }

    static uint32_t resolve_netxduo_boot_id(const NetxDuoOptions &opts, uint16_t node_id, uint32_t cur_boot) noexcept {
        uint32_t boot_id = (cur_boot != 0U) ? cur_boot : opts.boot_id;
        if (boot_id == 0U) {
            const uint32_t tick_hint = (opts.get_tick_ms != nullptr) ? opts.get_tick_ms(opts.tick_ctx) : 0U;
            boot_id = (tick_hint ^ (static_cast<uint32_t>(node_id) * 0x9E3779B1U)) | 1U;
        }
        return boot_id;
    }

    static uint16_t resolve_netxduo_node_id(const NetxDuoOptions &opts, uint16_t cur_id) noexcept {
        uint16_t id = (cur_id != 0U) ? cur_id : opts.node_id;
        return (id != 0U) ? id : 1U;
    }

    static LinkOptions resolve_netxduo_link_opts(const NetxDuoOptions &opts, uint16_t local_udp_port) noexcept {
        LinkOptions lo = opts.link;
        lo.node_id = resolve_netxduo_node_id(opts, lo.node_id);
        lo.boot_id = resolve_netxduo_boot_id(opts, lo.node_id, lo.boot_id);
        if ((lo.expected_node_id == ODX_NODE_ID_ANY) && (opts.expected_node_id != ODX_NODE_ID_ANY)) {
            lo.expected_node_id = opts.expected_node_id;
        }
        if ((lo.peer_node_id == ODX_NODE_ID_ANY) && (opts.peer_node_id != ODX_NODE_ID_ANY)) {
            lo.peer_node_id = opts.peer_node_id;
        }
        if (lo.dgram_max_frame == 0U) { lo.dgram_max_frame = ODX_NETXDUO_DEFAULT_UDP_FRAME; }
        if (lo.pipe_max_frame == 0U) { lo.pipe_max_frame = ODX_NETXDUO_DEFAULT_TCP_FRAME; }
        if ((lo.local_dgram_ep == 0U) && opts.enable_udp) { lo.local_dgram_ep = local_udp_port; }
        return lo;
    }

public:
    /** @brief Initialize NetX Duo node from `opts` using a default no-op event handler. */
    [[nodiscard]] Status init(const NetxDuoOptions &opts) noexcept { return init(noop_, opts); }
    /** @brief Start NetX Duo node forwarding to matching `init(...)` overload. */
    template <typename... Args> [[nodiscard]] Status start(Args &&...args) noexcept {
        return init(std::forward<Args>(args)...);
    }
    /** @brief Close sockets and scrub NetX Duo transport state. */
    void deinit() noexcept {
        this->clear_cmd_slots_impl();
        odx_netxduo_deinit(&nx_);
    }

    /** @brief Drive NetX Duo TCP accept/connect, drain UDP/TCP RX packets, and poll `link` at `now_ms`. */
    [[nodiscard]] Status poll(uint32_t now_ms) noexcept {
        return to_status(odx_netxduo_poll(&nx_, link_.raw(), now_ms));
    }
    /** @brief Drive NetX Duo state and protocol link using configured clock (`get_tick_ms`). */
    [[nodiscard]] Status poll() noexcept { return poll(current_clock_ms()); }
    /** @brief Attach or replace decoupled wakeup callback triggered by NetX Duo receive/disconnect ISRs. */
    void set_wake(void (*on_wake)(void *wake_ctx), void *wake_ctx) noexcept {
        odx_netxduo_set_wake(&nx_, on_wake, wake_ctx);
    }
    /** @brief Return true while TCP connection is established. */
    bool is_connected() const noexcept { return nx_.tcp_connected; }
    /** @brief Return bound local UDP port number (`0` when disabled). */
    UINT local_udp_port() const noexcept { return nx_.local_udp_port; }
    /** @brief Return packet/connection telemetry counters snapshot. */
    odx_netxduo_stats_t stats() const noexcept { return nx_.stats; }
    /** @brief Access mutable underlying `odx_netxduo_t` transport state. */
    odx_netxduo_t *netx() noexcept { return &nx_; }
    /** @brief Access const underlying `odx_netxduo_t` transport state. */
    const odx_netxduo_t *netx() const noexcept { return &nx_; }

    /** @cond INTERNAL */
    LinkType &fwd_link() noexcept { return link_; }
    const LinkType &fwd_link() const noexcept { return link_; }
    uint32_t current_clock_ms() const noexcept {
        if (nx_.cfg.get_tick_ms != nullptr) { return nx_.cfg.get_tick_ms(nx_.cfg.tick_ctx); }
        return link_.raw()->has_poll_clock ? link_.raw()->last_now_ms : 0U;
    }
    /** @endcond */

private:
    NoopLinkHandler noop_{};
    odx_netxduo_t nx_{};
    LinkType link_{};
    std::array<uint8_t, ODX_MAX_FRAME_SIZE> udp_scratch_{};
};

} /* namespace odx */

#endif /* ODX_NETXDUO_NODE_HPP */
