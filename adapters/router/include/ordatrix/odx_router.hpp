/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_router.hpp
 * @brief Zero-allocation C++20 wrapper for the Ordatrix frame router.
 */
#ifndef ODX_ROUTER_HPP
#define ODX_ROUTER_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "ordatrix/detail/odx_cpp_core.hpp"
#include "ordatrix/odx_router.h"

namespace odx {

/**
 * @brief Fixed-capacity zero-heap C++20 wrapper over the C11 `odx_router_t` engine.
 *
 * @tparam MaxPorts     Number of switch ports (>= 2, <= 255).
 * @tparam MaxRoutes    Forwarding table capacity (>= 1).
 * @tparam RxCapPerPort Ingress Bip-Buffer capacity in bytes for each port.
 */
template <size_t MaxPorts, size_t MaxRoutes, size_t RxCapPerPort> class Router {
    static_assert((MaxPorts >= 2U) && (MaxPorts <= 255U), "Router requires 2..255 ports");
    static_assert(MaxRoutes >= 1U, "Router requires at least 1 route slot");
    static_assert(RxCapPerPort >= (ODX_HDR_SIZE + 1U), "RxCapPerPort must hold at least a header plus CRC");

public:
    /** @brief Construct an uninitialized fixed-capacity router with zero dynamic allocations. */
    Router() = default;

    Router(const Router &) = delete;
    Router &operator=(const Router &) = delete;
    Router(Router &&) = delete;
    Router &operator=(Router &&) = delete;

    /**
     * @brief Configures a single port before calling `init`.
     *
     * @param port_idx      Zero-based port index (< MaxPorts).
     * @param mode          Channel mode enforced on this port.
     * @param max_frame_sz  MTU limit in bytes (0 uses channel default; must fit in RxCapPerPort).
     * @param send_fn       All-or-nothing contiguous raw frame egress callback.
     * @param send_ctx      Opaque context forwarded to @p send_fn.
     * @param crc_fn        Optional custom CRC callback (nullptr for software CRC).
     * @return `Status::Ok` on success, or negative `Status` error code.
     */
    [[nodiscard]] Status configure_port(uint8_t port_idx, odx_channel_mode_t mode, uint16_t max_frame_sz,
                                        odx_router_port_send_fn send_fn, void *send_ctx,
                                        odx_crc_fn_t crc_fn = nullptr) noexcept {
        if ((port_idx >= MaxPorts) || (send_fn == nullptr)) { return Status::InvalidArg; }
        uint16_t eff = odx_channel_effective_max_frame(mode, max_frame_sz);
        if ((eff == 0U) || (static_cast<size_t>(eff) > RxCapPerPort)) { return Status::InvalidArg; }
        odx_router_port_cfg_t &cfg = port_cfgs_[port_idx];
        cfg.channel_mode = mode;
        cfg.max_frame_size = max_frame_sz;
        cfg.rx_buf = rx_bufs_[port_idx].data();
        cfg.rx_buf_cap = RxCapPerPort;
        cfg.send_bytes = send_fn;
        cfg.send_ctx = send_ctx;
        cfg.crc_fn = crc_fn;
        return Status::Ok;
    }

    /**
     * @brief Initializes the underlying C11 router engine using configured ports.
     *
     * @param local_node_id          Local gateway node ID (ODX_NODE_ID_ANY disables local match).
     * @param on_local_frame         Optional local delivery callback.
     * @param local_ctx              Opaque context passed to @p on_local_frame.
     * @param flood_unknown          True to flood unknown unicast frames to non-ingress ports.
     * @param now_fn                 Optional monotonic clock callback.
     * @param time_ctx               Opaque context passed to @p now_fn.
     * @param has_default_uplink     True to forward unaddressed frames toward @p default_uplink.
     * @param default_uplink         Uplink port index used for unaddressed forwarding.
     * @param dedup_window_ms        Loop-deduplication window in ms (0 matches full 16-slot ring).
     * @param rx_assembly_timeout_ms Stalled partial-frame timeout in ms (0 selects 500 ms default).
     * @return `Status::Ok` on success or negative `Status` on invalid configuration.
     */
    [[nodiscard]] Status init(uint16_t local_node_id = ODX_NODE_ID_ANY, odx_router_local_rx_fn on_local_frame = nullptr,
                              void *local_ctx = nullptr, bool flood_unknown = false,
                              odx_router_now_ms_fn now_fn = nullptr, void *time_ctx = nullptr,
                              bool has_default_uplink = false, uint8_t default_uplink = 0U,
                              uint32_t dedup_window_ms = 0U, uint32_t rx_assembly_timeout_ms = 0U) noexcept {
        odx_router_cfg_t cfg{};
        cfg.port_cfgs = port_cfgs_.data();
        cfg.ports = ports_.data();
        cfg.port_count = static_cast<uint8_t>(MaxPorts);
        cfg.routes = routes_.data();
        cfg.route_cap = MaxRoutes;
        cfg.local_node_id = local_node_id;
        cfg.on_local_frame = on_local_frame;
        cfg.local_ctx = local_ctx;
        cfg.now_ms = now_fn;
        cfg.time_ctx = time_ctx;
        cfg.flood_unknown = flood_unknown;
        cfg.has_default_uplink = has_default_uplink;
        cfg.default_uplink_port = default_uplink;
        cfg.dedup_window_ms = dedup_window_ms;
        cfg.rx_assembly_timeout_ms = rx_assembly_timeout_ms;
        return to_status(odx_router_init(&router_, &cfg));
    }

    /** @brief Pins a static route for @p node_id toward @p out_port. */
    [[nodiscard]] Status add_static_route(uint16_t node_id, uint8_t out_port) noexcept {
        return to_status(odx_router_add_static_route(&router_, node_id, out_port));
    }

    /** @brief Removes an active route for @p node_id. */
    [[nodiscard]] Status remove_route(uint16_t node_id) noexcept {
        return to_status(odx_router_remove_route(&router_, node_id));
    }

    /** @brief Clears dynamically learned routes while preserving static routes. */
    void clear_dynamic_routes() noexcept { odx_router_clear_dynamic_routes(&router_); }

    /** @brief Feeds ingress bytes from @p ingress_port and routes all complete frames. */
    [[nodiscard]] Status feed_bytes(uint8_t ingress_port, std::span<const uint8_t> data) noexcept {
        return to_status(odx_router_feed_bytes(&router_, ingress_port, data.data(), data.size()));
    }

    /** @brief Evaluates partial-frame stall timeouts across ports against @p now_ms. */
    [[nodiscard]] Status poll(uint32_t now_ms) noexcept { return to_status(odx_router_poll(&router_, now_ms)); }

    /** @brief Looks up the egress port for @p node_id. */
    [[nodiscard]] Status lookup(uint16_t node_id, uint8_t *out_port, bool *out_is_static = nullptr) const noexcept {
        return to_status(odx_router_lookup(&router_, node_id, out_port, out_is_static));
    }

    /** @brief Returns a snapshot of forwarding and error statistics. */
    [[nodiscard]] odx_router_stats_t stats() const noexcept {
        odx_router_stats_t st{};
        (void)odx_router_get_stats(&router_, &st);
        return st;
    }

    /** @brief Accesses the underlying C11 router state pointer. */
    [[nodiscard]] odx_router_t *raw() noexcept { return &router_; }

    /** @brief Accesses the underlying const C11 router state pointer. */
    [[nodiscard]] const odx_router_t *raw() const noexcept { return &router_; }

    /** @brief Accesses the underlying C11 router state pointer (`raw()` alias). */
    [[nodiscard]] odx_router_t *c_router() noexcept { return &router_; }

    /** @brief Accesses the underlying const C11 router state pointer (`raw()` alias). */
    [[nodiscard]] const odx_router_t *c_router() const noexcept { return &router_; }

private:
    std::array<std::array<uint8_t, RxCapPerPort>, MaxPorts> rx_bufs_{};
    std::array<odx_router_port_cfg_t, MaxPorts> port_cfgs_{};
    std::array<odx_router_port_t, MaxPorts> ports_{};
    std::array<odx_router_route_t, MaxRoutes> routes_{};
    odx_router_t router_{};
};

} // namespace odx

#endif /* ODX_ROUTER_HPP */
