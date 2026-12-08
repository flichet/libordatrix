/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_cpp_link.hpp
 * @brief Statically sized C++20 `Link` class owning entry, RX cache, and pipe buffers.
 */
#ifndef ORDATRIX_DETAIL_CPP_LINK_HPP
#define ORDATRIX_DETAIL_CPP_LINK_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "ordatrix/detail/odx_cpp_core.hpp"
#include "ordatrix/detail/odx_cpp_link_base.hpp"
#include "ordatrix/detail/odx_cpp_link_traits.hpp"

namespace odx {

/** @brief Zero-allocation C++20 high-level Ordatrix link owning all fixed-capacity backing arrays.
 */
template <size_t MaxEntries = 32U, size_t MaxRxCache = 32U, size_t RxCap = ODX_SESSION_MIN_RX_BUF,
          size_t TxCap = ODX_SESSION_MIN_TX_BUF>
class Link : public LinkBase {
    static_assert(MaxEntries <= 65535U, "MaxEntries must fit in uint16_t");
    static_assert(MaxRxCache <= 65535U, "MaxRxCache must fit in uint16_t");
    static_assert(RxCap >= (2U * static_cast<size_t>(ODX_MIN_FRAME_SIZE)), "RxCap too small");
    static_assert(TxCap >= ODX_MIN_FRAME_SIZE, "TxCap too small");

public:
    Link() noexcept = default;
    Link(const Link &) = delete;
    Link &operator=(const Link &) = delete;
    ~Link() noexcept { clear_all_cbs(); }

    /** @brief Initialize link in dual datagram + reliable pipe mode with `handler`. */
    template <typename Handler>
        requires std::is_class_v<std::remove_cvref_t<Handler>>
    Status init(const odx_dgram_io_t &dgram_io, void *dgram_ctx, const odx_pipe_io_t &pipe_io, void *pipe_ctx,
                Handler &handler, uint16_t node_id, uint32_t boot_id, uint16_t expected_node_id = ODX_NODE_ID_ANY,
                uint16_t local_dgram_ep = 0U, uint16_t dgram_ttl_ms = ODX_DEFAULT_DGRAM_TTL_MS,
                uint32_t dgram_flush_interval_ms = 0U, uint32_t dgram_watchdog_ms = 0U,
                uint32_t pipe_sbo_ttl_ms = ODX_SBO_DEFAULT_TTL_MS,
                uint32_t pipe_req_timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS, uint32_t pipe_hb_interval_ms = 0U,
                uint32_t pipe_hb_timeout_ms = 0U, uint16_t dgram_max_frame = 0U, uint16_t pipe_max_frame = 0U,
                CrcProfile crc_profile = CrcProfile::Crc32c, bool strict_hd6 = false) noexcept {
        detail::LinkCfgParams p{};
        p.dgram_io = &dgram_io;
        p.dgram_ctx = dgram_ctx;
        p.pipe_io = &pipe_io;
        p.pipe_ctx = pipe_ctx;
        p.node_id = node_id;
        p.boot_id = boot_id;
        p.expected_node_id = expected_node_id;
        p.local_dgram_ep = local_dgram_ep;
        p.dgram_ttl_ms = dgram_ttl_ms;
        p.dgram_flush_interval_ms = dgram_flush_interval_ms;
        p.dgram_watchdog_ms = dgram_watchdog_ms;
        p.pipe_sbo_ttl_ms = pipe_sbo_ttl_ms;
        p.pipe_req_timeout_ms = pipe_req_timeout_ms;
        p.pipe_hb_interval_ms = pipe_hb_interval_ms;
        p.pipe_hb_timeout_ms = pipe_hb_timeout_ms;
        p.dgram_max_frame = dgram_max_frame;
        p.pipe_max_frame = pipe_max_frame;
        p.crc_profile = static_cast<odx_crc_profile_t>(crc_profile);
        p.strict_hd6 = strict_hd6;
        return init_impl(true, handler, p);
    }

    /** @brief Initialize link in datagram-only mode with `handler`. */
    template <typename Handler>
        requires std::is_class_v<std::remove_cvref_t<Handler>>
    Status init_dgram(const odx_dgram_io_t &dgram_io, void *dgram_ctx, Handler &handler, uint16_t node_id,
                      uint32_t boot_id, uint16_t expected_node_id = ODX_NODE_ID_ANY, uint16_t local_dgram_ep = 0U,
                      uint16_t dgram_ttl_ms = ODX_DEFAULT_DGRAM_TTL_MS, uint32_t dgram_flush_interval_ms = 0U,
                      uint32_t dgram_watchdog_ms = 0U, uint16_t dgram_max_frame = 0U,
                      CrcProfile crc_profile = CrcProfile::Crc32c, bool strict_hd6 = false) noexcept {
        detail::LinkCfgParams p{};
        p.dgram_io = &dgram_io;
        p.dgram_ctx = dgram_ctx;
        p.node_id = node_id;
        p.boot_id = boot_id;
        p.expected_node_id = expected_node_id;
        p.local_dgram_ep = local_dgram_ep;
        p.dgram_ttl_ms = dgram_ttl_ms;
        p.dgram_flush_interval_ms = dgram_flush_interval_ms;
        p.dgram_watchdog_ms = dgram_watchdog_ms;
        p.dgram_max_frame = dgram_max_frame;
        p.crc_profile = static_cast<odx_crc_profile_t>(crc_profile);
        p.strict_hd6 = strict_hd6;
        return init_impl(true, handler, p);
    }

    /** @brief Initialize link in pipe-only mode without datagram telemetry TX/RX. */
    template <typename Handler>
        requires std::is_class_v<std::remove_cvref_t<Handler>>
    Status init_pipe(const odx_pipe_io_t &pipe_io, void *pipe_ctx, Handler &handler, uint16_t node_id, uint32_t boot_id,
                     uint16_t expected_node_id = ODX_NODE_ID_ANY, uint32_t pipe_sbo_ttl_ms = ODX_SBO_DEFAULT_TTL_MS,
                     uint32_t pipe_req_timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS, uint32_t pipe_hb_interval_ms = 0U,
                     uint32_t pipe_hb_timeout_ms = 0U, uint16_t pipe_max_frame = 0U,
                     CrcProfile crc_profile = CrcProfile::Crc32c, bool strict_hd6 = false) noexcept {
        detail::LinkCfgParams p{};
        p.pipe_io = &pipe_io;
        p.pipe_ctx = pipe_ctx;
        p.node_id = node_id;
        p.boot_id = boot_id;
        p.expected_node_id = expected_node_id;
        p.pipe_sbo_ttl_ms = pipe_sbo_ttl_ms;
        p.pipe_req_timeout_ms = pipe_req_timeout_ms;
        p.pipe_hb_interval_ms = pipe_hb_interval_ms;
        p.pipe_hb_timeout_ms = pipe_hb_timeout_ms;
        p.pipe_max_frame = pipe_max_frame;
        p.crc_profile = static_cast<odx_crc_profile_t>(crc_profile);
        p.strict_hd6 = strict_hd6;
        return init_impl(false, handler, p);
    }

    /**
     * @brief Initialize link in unified multiplexed single-pipe mode (`ODX_CHANNEL_UNIFIED`).
     * @tparam Handler Application event handler type.
     * @param pipe_io Reliable byte-stream I/O contract.
     * @param pipe_ctx Caller context pointer passed to `pipe_io` callbacks.
     * @param handler Application event handler object.
     * @param node_id Local node identifier (`!= ODX_NODE_ID_ANY`).
     * @param boot_id Non-zero local boot epoch identifier.
     * @param expected_node_id Peer node ID filter (`ODX_NODE_ID_ANY` latches first valid peer).
     * @param dgram_ttl_ms Telemetry batch/fragment time-to-live in milliseconds.
     * @param dgram_flush_interval_ms Periodic telemetry flush interval in milliseconds.
     * @param dgram_watchdog_ms Datagram RX watchdog timeout in milliseconds (`0` disables).
     * @param pipe_sbo_ttl_ms SBO prepare-to-commit expiration window in milliseconds.
     * @param pipe_req_timeout_ms Default reliable request timeout in milliseconds.
     * @param pipe_hb_interval_ms Periodic heartbeat interval in milliseconds (`0` disables).
     * @param pipe_hb_timeout_ms Heartbeat acknowledgment timeout in milliseconds (`0` disables).
     * @param pipe_max_frame Unified channel max frame size (`0` uses `ODX_DEFAULT_FRAME_SIZE`).
     * @param crc_profile Initial wire CRC integrity profile across all 4 `CrcProfile` options.
     * @param strict_hd6 Enforce strict HD=6 length ceilings when supported by `crc_profile`.
     * @return `Status::Ok` on success or negative `Status` error code.
     */
    template <typename Handler>
        requires std::is_class_v<std::remove_cvref_t<Handler>>
    Status init_unified(const odx_pipe_io_t &pipe_io, void *pipe_ctx, Handler &handler, uint16_t node_id,
                        uint32_t boot_id, uint16_t expected_node_id = ODX_NODE_ID_ANY,
                        uint16_t dgram_ttl_ms = ODX_DEFAULT_DGRAM_TTL_MS, uint32_t dgram_flush_interval_ms = 0U,
                        uint32_t dgram_watchdog_ms = 0U, uint32_t pipe_sbo_ttl_ms = ODX_SBO_DEFAULT_TTL_MS,
                        uint32_t pipe_req_timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS, uint32_t pipe_hb_interval_ms = 0U,
                        uint32_t pipe_hb_timeout_ms = 0U, uint16_t pipe_max_frame = 0U,
                        CrcProfile crc_profile = CrcProfile::Crc32c, bool strict_hd6 = false) noexcept {
        detail::LinkCfgParams p{};
        p.pipe_io = &pipe_io;
        p.pipe_ctx = pipe_ctx;
        p.node_id = node_id;
        p.boot_id = boot_id;
        p.expected_node_id = expected_node_id;
        p.dgram_ttl_ms = dgram_ttl_ms;
        p.dgram_flush_interval_ms = dgram_flush_interval_ms;
        p.dgram_watchdog_ms = dgram_watchdog_ms;
        p.pipe_sbo_ttl_ms = pipe_sbo_ttl_ms;
        p.pipe_req_timeout_ms = pipe_req_timeout_ms;
        p.pipe_hb_interval_ms = pipe_hb_interval_ms;
        p.pipe_hb_timeout_ms = pipe_hb_timeout_ms;
        p.pipe_max_frame = pipe_max_frame;
        p.crc_profile = static_cast<odx_crc_profile_t>(crc_profile);
        p.strict_hd6 = strict_hd6;
        return init_impl(true, handler, p);
    }

    /** @brief Initialize link in unified multiplexed single-pipe mode (convenience overload for
     * `init_unified`). */
    template <typename Handler>
        requires std::is_class_v<std::remove_cvref_t<Handler>>
    Status init(const odx_pipe_io_t &pipe_io, void *pipe_ctx, Handler &handler, uint16_t node_id, uint32_t boot_id,
                uint16_t expected_node_id = ODX_NODE_ID_ANY, uint16_t dgram_ttl_ms = ODX_DEFAULT_DGRAM_TTL_MS,
                uint32_t dgram_flush_interval_ms = 0U, uint32_t dgram_watchdog_ms = 0U,
                uint32_t pipe_sbo_ttl_ms = ODX_SBO_DEFAULT_TTL_MS,
                uint32_t pipe_req_timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS, uint32_t pipe_hb_interval_ms = 0U,
                uint32_t pipe_hb_timeout_ms = 0U, uint16_t pipe_max_frame = 0U,
                CrcProfile crc_profile = CrcProfile::Crc32c, bool strict_hd6 = false) noexcept {
        return init_unified(pipe_io, pipe_ctx, handler, node_id, boot_id, expected_node_id, dgram_ttl_ms,
                            dgram_flush_interval_ms, dgram_watchdog_ms, pipe_sbo_ttl_ms, pipe_req_timeout_ms,
                            pipe_hb_interval_ms, pipe_hb_timeout_ms, pipe_max_frame, crc_profile, strict_hd6);
    }

    /** @brief Initialize unified single-pipe link without an application event handler. */
    Status init_unified(const odx_pipe_io_t &pipe_io, void *pipe_ctx, uint16_t node_id, uint32_t boot_id,
                        uint16_t expected_node_id = ODX_NODE_ID_ANY, uint16_t pipe_max_frame = 0U,
                        CrcProfile crc_profile = CrcProfile::Crc32c, bool strict_hd6 = false) noexcept {
        return init_unified(pipe_io, pipe_ctx, noop_, node_id, boot_id, expected_node_id, ODX_DEFAULT_DGRAM_TTL_MS, 0U,
                            0U, ODX_SBO_DEFAULT_TTL_MS, ODX_DEFAULT_REQ_TIMEOUT_MS, 0U, 0U, pipe_max_frame, crc_profile,
                            strict_hd6);
    }

    /** @brief Initialize unified single-pipe link without handler (`init_unified` alias). */
    Status init(const odx_pipe_io_t &pipe_io, void *pipe_ctx, uint16_t node_id, uint32_t boot_id,
                uint16_t expected_node_id = ODX_NODE_ID_ANY, uint16_t pipe_max_frame = 0U,
                CrcProfile crc_profile = CrcProfile::Crc32c, bool strict_hd6 = false) noexcept {
        return init_unified(pipe_io, pipe_ctx, node_id, boot_id, expected_node_id, pipe_max_frame, crc_profile,
                            strict_hd6);
    }

    /** @brief Initialize dual datagram + pipe link without an application event handler. */
    Status init(const odx_dgram_io_t &dgram_io, void *dgram_ctx, const odx_pipe_io_t &pipe_io, void *pipe_ctx,
                uint16_t node_id, uint32_t boot_id, uint16_t expected_node_id = ODX_NODE_ID_ANY,
                uint16_t local_dgram_ep = 0U, uint16_t dgram_max_frame = 0U, uint16_t pipe_max_frame = 0U,
                CrcProfile crc_profile = CrcProfile::Crc32c, bool strict_hd6 = false) noexcept {
        detail::LinkCfgParams p{};
        p.dgram_io = &dgram_io;
        p.dgram_ctx = dgram_ctx;
        p.pipe_io = &pipe_io;
        p.pipe_ctx = pipe_ctx;
        p.node_id = node_id;
        p.boot_id = boot_id;
        p.expected_node_id = expected_node_id;
        p.local_dgram_ep = local_dgram_ep;
        p.dgram_max_frame = dgram_max_frame;
        p.pipe_max_frame = pipe_max_frame;
        p.crc_profile = static_cast<odx_crc_profile_t>(crc_profile);
        p.strict_hd6 = strict_hd6;
        return init_impl(true, noop_, p);
    }

    /** @brief Initialize link backed by a unified `odx_transport_t` vtable with `handler`. */
    template <typename Handler>
        requires std::is_class_v<std::remove_cvref_t<Handler>>
    Status init(const odx_transport_t &transport, void *transport_ctx, Handler &handler, uint16_t node_id,
                uint32_t boot_id, uint16_t expected_node_id = ODX_NODE_ID_ANY, uint16_t local_dgram_ep = 0U,
                uint16_t dgram_max_frame = 0U, uint16_t pipe_max_frame = 0U,
                CrcProfile crc_profile = CrcProfile::Crc32c, bool strict_hd6 = false) noexcept {
        const bool has_d = (transport.send_fast != nullptr);
        const bool has_p = (transport.send_reliable != nullptr);
        detail::LinkCfgParams p{};
        detail::assign_link_bufs(p, all_bufs(), has_d || has_p, has_p);
        p.node_id = node_id;
        p.boot_id = boot_id;
        p.expected_node_id = expected_node_id;
        p.local_dgram_ep = local_dgram_ep;
        p.dgram_max_frame = dgram_max_frame;
        p.pipe_max_frame = pipe_max_frame;
        p.transport = &transport;
        p.transport_ctx = transport_ctx;
        p.crc_profile = static_cast<odx_crc_profile_t>(crc_profile);
        p.strict_hd6 = strict_hd6;
        return init_buffers_impl(handler, p);
    }

    /** @brief Overload accepting C `odx_crc_profile_t` for C interoperability. */
    template <typename Handler>
        requires std::is_class_v<std::remove_cvref_t<Handler>>
    Status init(const odx_transport_t &transport, void *transport_ctx, Handler &handler, uint16_t node_id,
                uint32_t boot_id, uint16_t expected_node_id, uint16_t local_dgram_ep, uint16_t dgram_max_frame,
                uint16_t pipe_max_frame, odx_crc_profile_t crc_profile, bool strict_hd6 = false) noexcept {
        return init(transport, transport_ctx, handler, node_id, boot_id, expected_node_id, local_dgram_ep,
                    dgram_max_frame, pipe_max_frame, static_cast<CrcProfile>(crc_profile), strict_hd6);
    }

    /** @brief Initialize link backed by `odx_transport_t` without an event handler. */
    Status init(const odx_transport_t &transport, void *transport_ctx, uint16_t node_id, uint32_t boot_id,
                uint16_t expected_node_id = ODX_NODE_ID_ANY, uint16_t local_dgram_ep = 0U,
                uint16_t dgram_max_frame = 0U, uint16_t pipe_max_frame = 0U,
                CrcProfile crc_profile = CrcProfile::Crc32c, bool strict_hd6 = false) noexcept {
        return init(transport, transport_ctx, noop_, node_id, boot_id, expected_node_id, local_dgram_ep,
                    dgram_max_frame, pipe_max_frame, crc_profile, strict_hd6);
    }

    /** @brief Handlerless overload accepting C `odx_crc_profile_t`. */
    Status init(const odx_transport_t &transport, void *transport_ctx, uint16_t node_id, uint32_t boot_id,
                uint16_t expected_node_id, uint16_t local_dgram_ep, uint16_t dgram_max_frame, uint16_t pipe_max_frame,
                odx_crc_profile_t crc_profile, bool strict_hd6 = false) noexcept {
        return init(transport, transport_ctx, node_id, boot_id, expected_node_id, local_dgram_ep, dgram_max_frame,
                    pipe_max_frame, static_cast<CrcProfile>(crc_profile), strict_hd6);
    }

    /** @brief Initialize link backed by `odx_transport_t` from `LinkOptions` and `handler`. */
    template <typename Handler>
        requires std::is_class_v<std::remove_cvref_t<Handler>>
    Status init(const odx_transport_t &transport, void *transport_ctx, Handler &handler,
                const LinkOptions &opts = {}) noexcept {
        const detail::LinkCfgParams p = detail::make_transport_cfg_params(transport, transport_ctx, opts, all_bufs());
        Status st = init_buffers_impl(handler, p);
        if (ok(st) && (opts.peer_node_id != ODX_NODE_ID_ANY)) { select_peer(opts.peer_node_id); }
        return st;
    }

    /** @brief Initialize link backed by `odx_transport_t` from `LinkOptions` without handler. */
    Status init(const odx_transport_t &transport, void *transport_ctx, const LinkOptions &opts = {}) noexcept {
        return init(transport, transport_ctx, noop_, opts);
    }

    /** @brief Start link backed by `odx_transport_t` with `handler` and optional `LinkOptions`. */
    template <typename Handler>
        requires std::is_class_v<std::remove_cvref_t<Handler>>
    Status start(const odx_transport_t &transport, void *transport_ctx, Handler &handler,
                 const LinkOptions &opts = {}) noexcept {
        return init(transport, transport_ctx, handler, opts);
    }

    /** @brief Start link backed by `odx_transport_t` without handler (`LinkOptions` defaults). */
    Status start(const odx_transport_t &transport, void *transport_ctx, const LinkOptions &opts = {}) noexcept {
        return init(transport, transport_ctx, opts);
    }

    /** @brief Forward unified `start(...)` call to matching `init(...)` overload. */
    template <typename... Args>
        requires(sizeof...(Args) >= 5U)
    Status start(Args &&...args) noexcept {
        return init(std::forward<Args>(args)...);
    }

private:
    detail::LinkBufDesc all_bufs() noexcept {
        return {dgram_tx_buf_.data(), static_cast<uint16_t>(dgram_tx_buf_.size()),
                pipe_rx_buf_.data(),  pipe_rx_buf_.size(),
                pipe_tx_buf_.data(),  pipe_tx_buf_.size(),
                entries_.data(),      static_cast<uint16_t>(MaxEntries),
                rx_cache_.data(),     static_cast<uint16_t>(MaxRxCache)};
    }

    template <typename Handler>
    Status init_impl(bool with_dgram_tx, Handler &handler, detail::LinkCfgParams p) noexcept {
        detail::assign_link_bufs(p, all_bufs(), with_dgram_tx, p.pipe_io != nullptr);
        return init_buffers_impl(handler, p);
    }

    static constexpr size_t kDgramTxCap = (TxCap > ODX_MAX_FRAME_SIZE)
                                              ? ODX_MAX_FRAME_SIZE
                                              : ((TxCap > ODX_DEFAULT_FRAME_SIZE) ? TxCap : ODX_DEFAULT_FRAME_SIZE);
    std::array<uint8_t, kDgramTxCap> dgram_tx_buf_{};
    std::array<uint8_t, RxCap> pipe_rx_buf_{};
    std::array<uint8_t, TxCap> pipe_tx_buf_{};
    std::array<odx_link_entry_t, (MaxEntries > 0U ? MaxEntries : 1U)> entries_{};
    std::array<odx_link_rx_sample_t, (MaxRxCache > 0U ? MaxRxCache : 1U)> rx_cache_{};
};

} /* namespace odx */

#endif /* ORDATRIX_DETAIL_CPP_LINK_HPP */
