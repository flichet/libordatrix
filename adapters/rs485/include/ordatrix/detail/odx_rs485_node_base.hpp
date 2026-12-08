/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_rs485_node_base.hpp
 * @brief Options structs and shared `RsBusNodeBase` mixin for `odx::Rs422Node` and `odx::Rs485Node`.
 */
#ifndef ODX_RS485_NODE_BASE_HPP
#define ODX_RS485_NODE_BASE_HPP

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

#include "ordatrix/odx_rs485.hpp"
#include "ordatrix/ordatrix.hpp"
#if defined(ODX_RS485_HAS_ARQ) || defined(ODX_DOXYGEN)
#include "ordatrix/odx_arq.hpp"
#endif

namespace odx {

#if defined(ODX_RS485_HAS_ARQ) || defined(ODX_DOXYGEN)
/** @brief Configuration options for initializing a full-duplex mixed `OX` + `AQ` `odx::Rs422Node`. */
struct Rs422NodeOptions {
    uint16_t node_id = 0U;                       /**< Local node ID (`0` = default `1`, else `1..0xFFFE`). */
    uint32_t boot_id = 0U;                       /**< Local reboot epoch (`0` = auto-derive non-zero ID). */
    uint16_t expected_node_id = ODX_NODE_ID_ANY; /**< Expected peer node ID (`0` latches first). */
    uint16_t peer_node_id = ODX_NODE_ID_ANY;     /**< Optional peer target ID (`!= 0` selects peer). */
    const odx_rs485_hw_t *hw = nullptr;          /**< Optional UART/clock HAL for 1-arg constructor. */
    void *hw_ctx = nullptr;                      /**< Opaque HAL context passed to `hw` callbacks. */
    odx_rs485_text_fn on_text_line = nullptr;    /**< Optional sanitized UART RX debug text callback. */
    void *tap_ctx = nullptr;                     /**< Opaque context passed to `on_text_line`. */
    LinkOptions link{};                          /**< Core link timers, identity, and frame limits. */
    bool echo_suppress = false;                  /**< Strip half-duplex loopback echo on ingress. */
    uint32_t arq_initial_rto_ms = ODX_ARQ_DEFAULT_INIT_RTO_MS; /**< Initial ARQ retransmission timeout (ms). */
    uint32_t arq_min_rto_ms = ODX_ARQ_DEFAULT_MIN_RTO_MS;      /**< Minimum adaptive ARQ RTO clamp (ms). */
    uint32_t arq_max_rto_ms = ODX_ARQ_DEFAULT_MAX_RTO_MS;      /**< Maximum ARQ exponential-backoff RTO (ms). */
    uint32_t arq_ack_delay_ms = ODX_ARQ_DEFAULT_ACK_DELAY_MS;  /**< ARQ delayed-ACK holdoff (ms). */
    uint8_t arq_max_retries = ODX_ARQ_DEFAULT_MAX_RETRIES;     /**< Max ARQ retransmissions before abort. */
    uint16_t arq_epoch_id = 0U;           /**< Explicit non-zero ARQ epoch (`0` derives from boot). */
    uint16_t tx_tc_timeout_ms = 0U;       /**< Fail-safe UART TX `TC` watchdog (ms). */
    uint32_t rx_assembly_timeout_ms = 0U; /**< Stalled RX frame recovery timeout (ms). */
};
#endif

/** @brief Configuration options for initializing a half-duplex `odx::Rs485Node` (Master or Slave). */
struct Rs485NodeOptions {
    odx_rs485_mode_t mode = ODX_RS485_MODE_RS485_MASTER; /**< Half-duplex line role (`MASTER` or `SLAVE`). */
    uint16_t node_id = 0U;                               /**< Local node ID (`0` = default `1`, else `1..0xFFFE`). */
    uint32_t boot_id = 0U;                               /**< Local reboot epoch (`0` = auto-derive non-zero ID). */
    uint16_t expected_node_id = ODX_NODE_ID_ANY;         /**< Expected peer node ID (`0` latches first). */
    uint16_t peer_node_id = ODX_NODE_ID_ANY;             /**< Optional peer target ID (`!= 0` selects peer). */
    const odx_rs485_hw_t *hw = nullptr;                  /**< Optional UART/clock HAL for 1-arg constructor. */
    void *hw_ctx = nullptr;                              /**< Opaque HAL context passed to `hw` callbacks. */
    odx_rs485_text_fn on_text_line = nullptr;            /**< Optional sanitized UART RX debug text callback. */
    void *tap_ctx = nullptr;                             /**< Opaque context passed to `on_text_line`. */
    LinkOptions link{};                                  /**< Core link timers, identity, and frame limits. */
    bool echo_suppress = false;                          /**< Strip `/RE`-enabled local echo on ingress. */
    uint16_t slave_response_timeout_ms = 0U;             /**< Master wait window for slave reply (ms). */
    uint16_t inter_frame_guard_ms = 0U;                  /**< Quiet bus turnaround guard interval (ms). */
    uint16_t turnaround_delay_ms = 0U;                   /**< Slave delay before asserting `DE = 1` (ms). */
    uint16_t tx_tc_timeout_ms = 0U;                      /**< Fail-safe `DE = 1` TX watchdog (ms). */
    uint32_t rx_assembly_timeout_ms = 0U;                /**< Stalled RX frame recovery timeout (ms). */
    uint8_t max_piggyback_frames = 0U;                   /**< Max queued frames piggybacked per slave grant. */
    uint16_t max_grant_bytes = 0U;                       /**< Max slave grant burst byte budget. */
    uint32_t poll_interval_ms = 0U;                      /**< Master keepalive/grant interval (`0` defaults 20ms). */
};

namespace rs_detail {

/** @cond INTERNAL */
template <typename NodeOpts> inline void resolve_rs_peer_ids(const NodeOpts &opts, LinkOptions &lo) noexcept {
    if ((lo.expected_node_id == ODX_NODE_ID_ANY) && (opts.expected_node_id != ODX_NODE_ID_ANY)) {
        lo.expected_node_id = opts.expected_node_id;
    }
    if ((lo.peer_node_id == ODX_NODE_ID_ANY) && (opts.peer_node_id != ODX_NODE_ID_ANY)) {
        lo.peer_node_id = opts.peer_node_id;
    }
}

template <typename NodeOpts>
inline LinkOptions resolve_rs_link_opts(const NodeOpts &opts, uint32_t tick_hint = 0U) noexcept {
    LinkOptions lo = opts.link;
    if ((lo.node_id == 0U) && (opts.node_id != 0U)) { lo.node_id = opts.node_id; }
    if (lo.node_id == 0U) { lo.node_id = 1U; }
    if ((lo.boot_id == 0U) && (opts.boot_id != 0U)) { lo.boot_id = opts.boot_id; }
    if (lo.boot_id == 0U) { lo.boot_id = (tick_hint ^ (static_cast<uint32_t>(lo.node_id) * 0x9E3779B1U)) | 1U; }
    resolve_rs_peer_ids(opts, lo);
    return lo;
}
/** @endcond */

/** @brief Shared CRTP base implementing RS-485/RS-422 link binding, polling, and framing. */
template <typename Derived, size_t TxQueueCap, size_t RxRawCap, size_t TapLineCap, size_t MaxEntries, size_t MaxRxCache,
          size_t RxCap, size_t TxCap>
class RsBusNodeBase
    : public detail::CompositeLinkForwardMixin<
          RsBusNodeBase<Derived, TxQueueCap, RxRawCap, TapLineCap, MaxEntries, MaxRxCache, RxCap, TxCap>> {
    using SelfMixin = RsBusNodeBase<Derived, TxQueueCap, RxRawCap, TapLineCap, MaxEntries, MaxRxCache, RxCap, TxCap>;
    friend class detail::CompositeLinkForwardMixin<SelfMixin>;
    friend class detail::LinkOptMixin<SelfMixin>;
    using FwdBase = detail::CompositeLinkForwardMixin<SelfMixin>;

public:
    /** @brief Underlying RS transceiver port facade type alias. */
    using PortType = Rs485Port<TxQueueCap, RxRawCap, TapLineCap>;
    /** @brief Underlying symmetric Ordatrix link type alias. */
    using LinkType = Link<MaxEntries, MaxRxCache, RxCap, TxCap>;

    RsBusNodeBase(const RsBusNodeBase &) = delete;
    RsBusNodeBase &operator=(const RsBusNodeBase &) = delete;
    RsBusNodeBase(RsBusNodeBase &&) = delete;
    RsBusNodeBase &operator=(RsBusNodeBase &&) = delete;

    /** @brief Feed raw ingress UART RX bytes into the RS-422/RS-485 transceiver port. */
    [[nodiscard]] Status on_uart_rx(std::span<const uint8_t> data) noexcept { return port_.feed_rx(data); }
    /** @brief Ingest newly written circular UART RX DMA ring bytes up to `dma_write_pos`. */
    [[nodiscard]] Status ingest_dma_ring(std::span<const uint8_t> dma_ring, size_t dma_write_pos) noexcept {
        return port_.ingest_dma_ring(dma_ring, dma_write_pos);
    }
    /** @brief Notify transceiver that hardware UART Transmission-Complete (`TC == 1`) fired. */
    [[nodiscard]] Status on_uart_tc(uint32_t now_ms) noexcept { return port_.on_uart_tc(now_ms); }
    /** @brief Flush any buffered sanitized printable text line from the UART RX tap. */
    [[nodiscard]] Status tap_flush() noexcept { return port_.tap_flush(); }
    /** @brief Reset active SBO/TX state on transport disconnect. */
    void on_disconnect() noexcept { link_.on_disconnect(); }

    /** @brief Access mutable underlying `Rs485Port`. */
    PortType &port() noexcept { return port_; }
    /** @brief Access const underlying `Rs485Port`. */
    const PortType &port() const noexcept { return port_; }

    /** @cond INTERNAL */
    LinkType &fwd_link() noexcept { return link_; }
    const LinkType &fwd_link() const noexcept { return link_; }
    uint32_t current_clock_ms() const noexcept { return current_now_ms(); }

private:
    friend Derived;
    RsBusNodeBase() noexcept = default;

protected:
    ~RsBusNodeBase() noexcept { reset_node(); }

    void reset_node() noexcept {
        this->clear_cmd_slots();
        hw_ = nullptr;
        hw_ctx_ = nullptr;
        transport_ = {};
    }

    uint32_t current_now_ms() const noexcept {
        if ((hw_ != nullptr) && (hw_->get_tick_ms != nullptr)) { return hw_->get_tick_ms(hw_ctx_); }
        return port_.raw()->has_poll_clock ? port_.raw()->last_poll_ms : 0U;
    }

    static int32_t tr_send_dgram_port(void *ctx, const uint8_t *frame, uint16_t len) {
        auto *self = static_cast<RsBusNodeBase *>(ctx);
        if (self == nullptr) { return static_cast<int32_t>(ODX_ERR_INVALID_ARG); }
        odx_status_t st = odx_rs485_enqueue_frame(self->port_.raw(), frame, len, ODX_RS485_PRIO_TELEMETRY);
        return (st == ODX_OK) ? static_cast<int32_t>(len) : static_cast<int32_t>(st);
    }

    static uint32_t tr_get_tick_ms(void *ctx) {
        const auto *self = static_cast<const RsBusNodeBase *>(ctx);
        return (self != nullptr) ? self->current_now_ms() : 0U;
    }

    NoopLinkHandler noop_{};
    const odx_rs485_hw_t *hw_{nullptr};
    void *hw_ctx_{nullptr};
    odx_transport_t transport_{};
    PortType port_{};
    LinkType link_{};
    /** @endcond */
};

} /* namespace rs_detail */

} /* namespace odx */

#endif /* ODX_RS485_NODE_BASE_HPP */
