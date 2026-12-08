/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_amp_shm.hpp
 * @brief C++20 zero-heap RAII wrappers `AmpShmEndpoint` and `AmpShmLink` for inter-core shared-SRAM
 * links.
 */
#ifndef ODX_AMP_SHM_HPP
#define ODX_AMP_SHM_HPP

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

#include "ordatrix/odx_amp_shm.h"
#include "ordatrix/ordatrix.hpp"
#include "ordatrix/detail/odx_amp_shm_detail.hpp"

namespace odx {

/** @brief RAII wrapper owning an attached `odx_amp_shm_ep_t` inter-core ring endpoint. */
class AmpShmEndpoint {
public:
    AmpShmEndpoint() noexcept = default;
    AmpShmEndpoint(const AmpShmEndpoint &) = delete;
    AmpShmEndpoint &operator=(const AmpShmEndpoint &) = delete;
    AmpShmEndpoint(AmpShmEndpoint &&) = delete;
    AmpShmEndpoint &operator=(AmpShmEndpoint &&) = delete;
    ~AmpShmEndpoint() { detach(); }

    /** @brief Format a shared-SRAM dual ring buffer with optional cache-maintenance hooks. */
    static Status format(void *shm_base, uint32_t shm_bytes, const odx_amp_shm_ops_t *ops = nullptr) noexcept {
        return to_status(odx_amp_shm_format_ex(shm_base, shm_bytes, ops));
    }

    /** @brief Attach this endpoint as `role` to pre-formatted `shm_base`. */
    Status attach(void *shm_base, uint32_t shm_bytes, odx_amp_role_t role,
                  const odx_amp_shm_ops_t *ops = nullptr) noexcept {
        return to_status(odx_amp_shm_attach(&ep_, shm_base, shm_bytes, role, ops));
    }

    /** @brief Detach from the shared-memory region and clear ring pointers. */
    void detach() noexcept { odx_amp_shm_detach(&ep_); }

    /** @brief Return true while currently attached to valid TX/RX shared rings. */
    bool is_attached() const noexcept { return (ep_.tx_ring != nullptr) && (ep_.rx_ring != nullptr); }

    /** @brief Build a pipe I/O contract bound to this endpoint's clock and multi-profile CRC hooks.
     */
    odx_pipe_io_t pipe_io() const noexcept { return odx_amp_shm_make_pipe_io(&ep_); }
    /** @brief Build a unified `odx_transport_t` vtable bound to this endpoint. */
    odx_transport_t transport() const noexcept { return odx_amp_shm_transport(&ep_); }

    /** @brief Non-blocking write of byte span `data` into the TX shared ring. */
    int32_t write(std::span<const uint8_t> data) noexcept {
        if (data.size() > 65535U) { return static_cast<int32_t>(ODX_ERR_BAD_LENGTH); }
        return odx_amp_shm_write(&ep_, data.data(), static_cast<uint16_t>(data.size()));
    }

    /** @brief Non-blocking read from the RX shared ring into span `out`, reporting byte count
     * `out_len`. */
    Status read(std::span<uint8_t> out, size_t &out_len) noexcept {
        out_len = 0U;
        return to_status(odx_amp_shm_read(&ep_, out.data(), out.size(), &out_len));
    }

    /** @brief Drain RX ring bytes into `link` and advance `odx_link_poll` at timestamp `now_ms`. */
    Status step(odx_link_t &link, uint32_t now_ms) noexcept { return to_status(odx_amp_shm_step(&ep_, &link, now_ms)); }

    /** @brief Return mutable pointer to underlying `odx_amp_shm_ep_t`. */
    odx_amp_shm_ep_t *raw() noexcept { return &ep_; }
    /** @brief Return const pointer to underlying `odx_amp_shm_ep_t`. */
    const odx_amp_shm_ep_t *raw() const noexcept { return &ep_; }

private:
    odx_amp_shm_ep_t ep_{};
};

/**
 * @brief Zero-heap C++20 unified `Link` bound to an `AmpShmEndpoint` with direct API parity and
 * `0-RTT` cache.
 * @tparam MaxEntries Maximum local and cached remote catalog entry slots.
 * @tparam MaxRxCache Maximum inbound stream sample cache entries.
 * @tparam RxCap Session RX ring byte capacity (`>= 2 * ODX_MIN_FRAME_SIZE`).
 * @tparam TxCap Session TX ring byte capacity (`>= ODX_MIN_FRAME_SIZE`).
 */
template <size_t MaxEntries = 32U, size_t MaxRxCache = 32U, size_t RxCap = ODX_SESSION_MIN_RX_BUF,
          size_t TxCap = ODX_SESSION_MIN_TX_BUF>
class AmpShmLink : public detail::CompositeLinkForwardMixin<AmpShmLink<MaxEntries, MaxRxCache, RxCap, TxCap>> {
    friend class detail::CompositeLinkForwardMixin<AmpShmLink<MaxEntries, MaxRxCache, RxCap, TxCap>>;
    friend class detail::LinkOptMixin<AmpShmLink<MaxEntries, MaxRxCache, RxCap, TxCap>>;
    using FwdBase = detail::CompositeLinkForwardMixin<AmpShmLink<MaxEntries, MaxRxCache, RxCap, TxCap>>;

public:
    using FwdBase::cmd, FwdBase::param;

    /** @brief Underlying zero-heap `odx::Link` alias matching template bounds. */
    using LinkType = Link<MaxEntries, MaxRxCache, RxCap, TxCap>;

    /** @brief Construct an unattached AMP shared-memory link. */
    AmpShmLink() noexcept = default;
    AmpShmLink(const AmpShmLink &) = delete;
    AmpShmLink &operator=(const AmpShmLink &) = delete;
    AmpShmLink(AmpShmLink &&) = delete;
    AmpShmLink &operator=(AmpShmLink &&) = delete;
    /** @brief Detach shared-memory endpoint and cancel any pending discovery callback. */
    ~AmpShmLink() noexcept { detach(); }

    /** @brief Attach to `shm_base` and initialize an `ODX_CHANNEL_UNIFIED` link with `handler`. */
    template <typename Handler>
        requires std::is_class_v<std::remove_cvref_t<Handler>>
    Status init(void *shm_base, uint32_t shm_bytes, odx_amp_role_t role, Handler &handler, uint16_t node_id,
                uint32_t boot_id, const odx_amp_shm_ops_t *ops = nullptr,
                uint16_t expected_node_id = AmpShmLinkOptions{}.expected_node_id,
                uint16_t pipe_max_frame = AmpShmLinkOptions{}.max_frame_size,
                CrcProfile crc_profile = AmpShmLinkOptions{}.crc_profile,
                bool strict_hd6 = AmpShmLinkOptions{}.strict_hd6) noexcept {
        AmpShmLinkOptions opts{};
        opts.expected_node_id = expected_node_id;
        opts.max_frame_size = pipe_max_frame;
        opts.crc_profile = crc_profile;
        opts.strict_hd6 = strict_hd6;
        if (ops != nullptr) { opts.ops = *ops; }
        return init(shm_base, shm_bytes, role, handler, node_id, boot_id, opts);
    }

    /** @brief Attach to `shm_base` and initialize an `ODX_CHANNEL_UNIFIED` link without handler. */
    Status init(void *shm_base, uint32_t shm_bytes, odx_amp_role_t role, uint16_t node_id, uint32_t boot_id,
                const odx_amp_shm_ops_t *ops = nullptr,
                uint16_t expected_node_id = AmpShmLinkOptions{}.expected_node_id,
                uint16_t pipe_max_frame = AmpShmLinkOptions{}.max_frame_size,
                CrcProfile crc_profile = AmpShmLinkOptions{}.crc_profile,
                bool strict_hd6 = AmpShmLinkOptions{}.strict_hd6) noexcept {
        AmpShmLinkOptions opts{};
        opts.expected_node_id = expected_node_id;
        opts.max_frame_size = pipe_max_frame;
        opts.crc_profile = crc_profile;
        opts.strict_hd6 = strict_hd6;
        if (ops != nullptr) { opts.ops = *ops; }
        return init(shm_base, shm_bytes, role, node_id, boot_id, opts);
    }

    /** @brief Attach to `shm_base` and configure unified AMP link from `opts` with `handler`. */
    template <typename Handler>
        requires std::is_class_v<std::remove_cvref_t<Handler>>
    Status init(void *shm_base, uint32_t shm_bytes, odx_amp_role_t role, Handler &handler, uint16_t node_id,
                uint32_t boot_id, const AmpShmLinkOptions &opts) noexcept {
        disc_.reset_for_init(opts.expected_node_id);
        Status st = ep_.attach(shm_base, shm_bytes, role, &opts.ops);
        if (!ok(st)) { return st; }
        transport_ = ep_.transport();
        LinkOptions lo{};
        lo.node_id = node_id;
        lo.boot_id = boot_id;
        lo.expected_node_id = opts.expected_node_id;
        lo.dgram_ttl_ms = ODX_DEFAULT_DGRAM_TTL_MS;
        lo.pipe_sbo_ttl_ms = opts.sbo_ttl_ms;
        lo.pipe_req_timeout_ms = opts.req_timeout_ms;
        lo.pipe_hb_interval_ms = opts.hb_interval_ms;
        lo.pipe_hb_timeout_ms = opts.hb_timeout_ms;
        lo.dgram_max_frame = opts.max_frame_size;
        lo.pipe_max_frame = opts.max_frame_size;
        lo.crc_profile = opts.crc_profile;
        lo.strict_hd6 = opts.strict_hd6;
        st = link_.init(transport_, ep_.raw(), handler, lo);
        if (!ok(st)) { ep_.detach(); }
        return st;
    }

    /** @brief Attach to `shm_base` and configure unified AMP link from `opts` without handler. */
    Status init(void *shm_base, uint32_t shm_bytes, odx_amp_role_t role, uint16_t node_id, uint32_t boot_id,
                const AmpShmLinkOptions &opts) noexcept {
        return init(shm_base, shm_bytes, role, noop_, node_id, boot_id, opts);
    }

    /** @brief Initialize or start shared-memory link forwarding to matching `init(...)` overload. */
    template <typename... Args>
        requires(sizeof...(Args) >= 5U)
    Status start(Args &&...args) noexcept {
        return init(std::forward<Args>(args)...);
    }

    /** @brief Poll shared-ring RX/TX and execute link timers at `now_ms`. */
    Status step(uint32_t now_ms) noexcept { return ep_.step(*link_.raw(), now_ms); }
    /** @brief Symmetric polling alias invoking `step(now_ms)`. */
    Status poll(uint32_t now_ms) noexcept { return step(now_ms); }
    /** @brief Poll shared-ring RX/TX and link timers using configured clock callback. */
    Status poll() noexcept { return step(link_.current_clock_ms()); }
    /** @brief Detach shared-memory endpoint and cancel any pending discovery callback. */
    void detach() noexcept {
        this->clear_cmd_slots();
        disc_.cancel();
        ep_.detach();
    }

    /** @brief Bind a local pointer to a typed parameter without bounds. */
    template <LinkScalar T>
    Status param(uint16_t id, std::string_view name, T *ptr, Access access = Access::ReadWrite) noexcept {
        return link_.template param<T>(id, name, ptr, access);
    }
    /** @brief Bind a pointer-backed typed parameter with inclusive min/max bounds. */
    template <LinkScalar T>
    Status param(uint16_t id, std::string_view name, T *ptr, T min_v, T max_v,
                 Access access = Access::ReadWrite) noexcept {
        return link_.template param<T>(id, name, ptr, min_v, max_v, access);
    }
    /** @brief Bind an outbound/RW typed telemetry stream with min-period and access flags. */
    template <LinkScalar T>
    Status stream_bind_ex(uint16_t id, std::string_view name, T &ref, uint32_t init_period_ms, uint32_t min_period_ms,
                          uint8_t flags) noexcept {
        return link_.template stream_bind_ex<T>(id, name, ref, init_period_ms, min_period_ms, flags);
    }
    /** @brief Configure Send-on-Delta deadband threshold and heartbeat interval on a stream. */
    Status stream_set_deadband(uint16_t id, double delta, uint32_t heartbeat_ms) noexcept {
        return link_.stream_set_deadband(id, delta, heartbeat_ms);
    }
    /** @brief Register a callable command handler reference on the shared-memory link. */
    template <typename Fn>
    Status cmd(uint16_t id, std::string_view name, Fn &callable, Access access = Access::ReadWrite) noexcept {
        return link_.cmd(id, name, callable, access);
    }
    /** @brief Assign raw numeric unit and SI prefix scoped by entry kind. */
    Status set_kind_unit(uint16_t id, LinkKind kind, uint16_t unit_code, int8_t si_prefix = 0) noexcept {
        return link_.set_kind_unit(id, kind, unit_code, si_prefix);
    }
    /** @brief Assign typed `Unit` and `SiPrefix` metadata scoped by entry kind. */
    Status set_kind_unit(uint16_t id, LinkKind kind, Unit unit, SiPrefix prefix = SiPrefix::None) noexcept {
        return link_.set_kind_unit(id, kind, unit, prefix);
    }

    /** @brief Run non-blocking HELLO handshake + `0-RTT` hash-cached catalog discovery driven by
     * `step()`. */
    template <typename Fn> Status discover_async(uint32_t timeout_ms, Fn &&on_done) noexcept {
        return disc_.start(link_, timeout_ms, std::forward<Fn>(on_done));
    }
    /** @brief Return last negotiated peer HELLO info. */
    const LinkHelloInfo &remote_hello() const noexcept { return disc_.remote_hello; }
    /** @brief Return read-only span of cached remote catalog items from last successful discovery.
     */
    std::span<const odx_link_remote_item_t> remote_catalog() const noexcept { return disc_.live_span(); }
    /** @brief Return cached remote entry by exact name, or `nullptr` if absent. */
    const odx_link_remote_item_t *find_remote(std::string_view name) const noexcept { return disc_.find(name); }
    /** @brief Return cached remote entry by numeric catalog ID, or `nullptr` if absent. */
    const odx_link_remote_item_t *find_remote(uint16_t id) const noexcept { return disc_.find(id); }
    /** @brief Return cached remote entry matching `(kind, name)`, or `nullptr` if absent. */
    const odx_link_remote_item_t *find_remote(LinkKind kind, std::string_view name) const noexcept {
        return disc_.find(kind, name);
    }
    /** @brief Return cached remote entry matching `(name, kind)`, or `nullptr` if absent. */
    const odx_link_remote_item_t *find_remote(std::string_view name, LinkKind kind) const noexcept {
        return disc_.find(name, kind);
    }
    /** @brief Return number of `0-RTT` catalog cache hits across `discover_async` calls. */
    uint32_t catalog_cache_hits() const noexcept { return disc_.cache_hits; }
    /** @brief Clear remote catalog view and cached `0-RTT` schema hash state. */
    void clear_catalog_cache() noexcept {
        disc_.cancel();
        disc_.clear_cache();
    }

    /** @brief Return snapshot of underlying session runtime counters. */
    odx_session_stats_t session_stats() const noexcept {
        return link_.raw()->has_pipe ? link_.raw()->session.stats : odx_session_stats_t{};
    }
    /** @brief Access mutable `AmpShmEndpoint` handle. */
    AmpShmEndpoint &ep() noexcept { return ep_; }
    /** @brief Access const `AmpShmEndpoint` handle. */
    const AmpShmEndpoint &ep() const noexcept { return ep_; }

    /** @cond INTERNAL */
    LinkType &fwd_link() noexcept { return link_; }
    const LinkType &fwd_link() const noexcept { return link_; }
    uint32_t current_clock_ms() const noexcept { return link_.current_clock_ms(); }
    std::optional<bool> find_remote_sbo(std::string_view name, LinkKind kind) const noexcept {
        if (const auto *it = disc_.find(kind, name); it != nullptr) { return (it->flags & ODX_LINK_SBO) != 0U; }
        return std::nullopt;
    }
    std::optional<uint16_t> find_remote_id(std::string_view name, LinkKind kind) const noexcept {
        if (const auto *it = disc_.find(kind, name); it != nullptr) { return it->id; }
        return std::nullopt;
    }
    /** @endcond */

private:
    NoopLinkHandler noop_{};
    AmpShmEndpoint ep_{};
    odx_transport_t transport_{};
    LinkType link_{};
    amp_shm_detail::AmpShmDiscoveryCache<MaxEntries> disc_{};
};

} /* namespace odx */

#endif /* ODX_AMP_SHM_HPP */
