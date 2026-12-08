/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_rs485_node.hpp
 * @brief Symmetric zero-heap composite nodes `odx::Rs422Node` and `odx::Rs485Node`.
 */
#ifndef ODX_RS485_NODE_HPP
#define ODX_RS485_NODE_HPP

#include "ordatrix/detail/odx_rs485_node_base.hpp"

namespace odx {

#if defined(ODX_RS485_HAS_ARQ) || defined(ODX_DOXYGEN)
/**
 * @brief Full-duplex RS-422 composite node running mixed `"OX"` fast datagrams and `"AQ"` lossless ARQ pipe.
 */
template <size_t TxQueueCap = 2048U, size_t RxRawCap = 1024U, size_t TapLineCap = 256U, size_t MaxEntries = 32U,
          size_t MaxRxCache = 32U, size_t RxCap = ODX_SESSION_MIN_RX_BUF, size_t TxCap = ODX_SESSION_MIN_TX_BUF,
          size_t ArqWindow = ODX_ARQ_MAX_WINDOW, size_t ArqSlotMtu = 256U, size_t ArqRawRxCap = 1024U>
class Rs422Node
    : public rs_detail::RsBusNodeBase<Rs422Node<TxQueueCap, RxRawCap, TapLineCap, MaxEntries, MaxRxCache, RxCap, TxCap,
                                                ArqWindow, ArqSlotMtu, ArqRawRxCap>,
                                      TxQueueCap, RxRawCap, TapLineCap, MaxEntries, MaxRxCache, RxCap, TxCap> {
    using Base =
        rs_detail::RsBusNodeBase<Rs422Node, TxQueueCap, RxRawCap, TapLineCap, MaxEntries, MaxRxCache, RxCap, TxCap>;

public:
    /** @brief Underlying Micro-ARQ engine alias matching template capacities. */
    using ArqType = ArqPipe<ArqWindow, ArqSlotMtu, ArqRawRxCap>;

    /** @brief Construct an uninitialized zero-heap full-duplex RS-422 node. */
    Rs422Node() noexcept = default;
    /** @brief Construct and immediately initialize RS-422 node from `opts` when `opts.hw != nullptr`. */
    explicit Rs422Node(const Rs422NodeOptions &opts) noexcept {
        if (opts.hw != nullptr) { (void)init(*opts.hw, opts.hw_ctx, opts); }
    }
    Rs422Node(const Rs422Node &) = delete;
    Rs422Node &operator=(const Rs422Node &) = delete;
    Rs422Node(Rs422Node &&) = delete;
    Rs422Node &operator=(Rs422Node &&) = delete;
    /** @brief Destroy RS-422 node and clear bound callback slots. */
    ~Rs422Node() noexcept = default;

    /** @brief Initialize port, Micro-ARQ pipe (`AQ`), and `odx::Link` with event `handler` and `opts`. */
    template <typename Handler>
        requires std::is_class_v<std::remove_cvref_t<Handler>>
    [[nodiscard]] Status init(const odx_rs485_hw_t &hw, void *hw_ctx, Handler &handler,
                              const Rs422NodeOptions &opts = {}) noexcept {
        this->reset_node();
        this->hw_ = &hw;
        this->hw_ctx_ = hw_ctx;
        const uint32_t tick_hint = (hw.get_tick_ms != nullptr) ? hw.get_tick_ms(hw_ctx) : 0U;
        const LinkOptions lo = rs_detail::resolve_rs_link_opts(opts, tick_hint);
        const uint16_t dm = odx_channel_effective_max_frame(ODX_CHANNEL_DGRAM, lo.dgram_max_frame);
        const uint16_t pm = odx_channel_effective_max_frame(ODX_CHANNEL_PIPE, lo.pipe_max_frame);
        const size_t arq_wire = static_cast<size_t>(ODX_ARQ_HDR_SIZE) + ArqSlotMtu + static_cast<size_t>(ODX_CRC_SIZE);
        size_t port_mtu_sz = (dm > pm) ? dm : pm;
        if (arq_wire > port_mtu_sz) { port_mtu_sz = arq_wire; }
        if (port_mtu_sz > ODX_MAX_FRAME_SIZE) { port_mtu_sz = ODX_MAX_FRAME_SIZE; }
        Status st =
            this->port_.init(ODX_RS485_MODE_RS422_FULL_DUPLEX, hw, hw_ctx, lo.node_id, &Rs422Node::on_rs422_frame,
                             opts.on_text_line, (opts.on_text_line != nullptr) ? opts.tap_ctx : this,
                             static_cast<uint16_t>(port_mtu_sz), ODX_CHANNEL_UNIFIED, opts.echo_suppress, false,
                             &Rs422Node::on_rs422_raw, 0U, 0U, 0U, opts.tx_tc_timeout_ms, opts.rx_assembly_timeout_ms);
        if (!ok(st)) { return st; }
        st = arq_.init(*this->port_.upper_pipe_io(), this->port_.upper_io_ctx(), this->link_, lo.crc_profile,
                       lo.boot_id, opts.arq_epoch_id, opts.arq_initial_rto_ms, opts.arq_min_rto_ms, opts.arq_max_rto_ms,
                       opts.arq_ack_delay_ms, opts.arq_max_retries, opts.rx_assembly_timeout_ms);
        if (!ok(st)) { return st; }
        this->transport_.send_fast = &Base::tr_send_dgram_port;
        this->transport_.send_reliable = &Rs422Node::tr_send_arq;
        this->transport_.poll = nullptr;
        this->transport_.get_tick_ms = (hw.get_tick_ms != nullptr) ? &Base::tr_get_tick_ms : nullptr;
        this->transport_.crc = hw.crc;
        this->transport_.is_ready = nullptr;
        this->transport_.caps = ODX_TRANSPORT_CAP_RELIABLE_PIPE;
        return this->link_.init(this->transport_, this, handler, lo);
    }

    /** @brief Initialize RS-422 node with `opts` using a default no-op event handler. */
    [[nodiscard]] Status init(const odx_rs485_hw_t &hw, void *hw_ctx, const Rs422NodeOptions &opts = {}) noexcept {
        return init(hw, hw_ctx, this->noop_, opts);
    }

    /** @brief Start RS-422 node forwarding to matching `init(...)` overload. */
    template <typename... Args> [[nodiscard]] Status start(Args &&...args) noexcept {
        return init(std::forward<Args>(args)...);
    }

    /** @brief Drive RS-422 DMA/turnaround state, Micro-ARQ timers, and protocol link at `now_ms`. */
    [[nodiscard]] Status poll(uint32_t now_ms) noexcept {
        Status p1 = this->port_.poll(now_ms);
        Status a1 = arq_.poll(now_ms);
        Status l1 = this->link_.poll(now_ms);
        Status a2 = arq_.poll(now_ms);
        Status p2 = this->port_.poll(now_ms);
        if (!ok(p1)) { return p1; }
        if (!ok(a1)) { return a1; }
        if (!ok(l1)) { return l1; }
        if (!ok(a2)) { return a2; }
        return p2;
    }

    /** @brief Drive RS-422 node using configured HAL `get_tick_ms` clock. */
    [[nodiscard]] Status poll() noexcept { return poll(this->current_now_ms()); }

    /** @brief Access mutable underlying `ArqPipe` engine. */
    [[nodiscard]] ArqType &arq() noexcept { return arq_; }
    /** @brief Access const underlying `ArqPipe` engine. */
    [[nodiscard]] const ArqType &arq() const noexcept { return arq_; }

private:
    static int32_t tr_send_arq(void *ctx, const uint8_t *data, uint16_t len) {
        auto *self = static_cast<Rs422Node *>(ctx);
        if (self == nullptr) { return static_cast<int32_t>(ODX_ERR_INVALID_ARG); }
        return self->arq_.upper_pipe_io()->send_bytes(self->arq_.upper_io_ctx(), data, len);
    }

    static void on_rs422_frame(void *ctx, const uint8_t *frame, uint16_t len, const odx_hdr_t *hdr, uint16_t) {
        auto *self = static_cast<Rs422Node *>(ctx);
        if ((self == nullptr) || (hdr == nullptr)) { return; }
        if (odx_msg_type_is_dgram(hdr->msg_type)) {
            (void)self->link_.feed_dgram(std::span<const uint8_t>(frame, len), self->current_now_ms());
        } else {
            (void)self->link_.feed_bytes(std::span<const uint8_t>(frame, len));
        }
    }

    static void on_rs422_raw(void *ctx, const uint8_t *data, size_t len) {
        auto *self = static_cast<Rs422Node *>(ctx);
        if (self != nullptr) { (void)self->arq_.feed_raw(std::span<const uint8_t>(data, len)); }
    }

    ArqType arq_{};
};
#endif /* defined(ODX_RS485_HAS_ARQ) || defined(ODX_DOXYGEN) */

/**
 * @brief Half-duplex 2-wire RS-485 composite node with grant/piggyback arbitration and `EVENT_PUSH` reliability.
 */
template <size_t TxQueueCap = 2048U, size_t RxRawCap = 1024U, size_t TapLineCap = 256U, size_t MaxEntries = 32U,
          size_t MaxRxCache = 32U, size_t RxCap = ODX_SESSION_MIN_RX_BUF, size_t TxCap = ODX_SESSION_MIN_TX_BUF>
class Rs485Node
    : public rs_detail::RsBusNodeBase<Rs485Node<TxQueueCap, RxRawCap, TapLineCap, MaxEntries, MaxRxCache, RxCap, TxCap>,
                                      TxQueueCap, RxRawCap, TapLineCap, MaxEntries, MaxRxCache, RxCap, TxCap> {
    using Base =
        rs_detail::RsBusNodeBase<Rs485Node, TxQueueCap, RxRawCap, TapLineCap, MaxEntries, MaxRxCache, RxCap, TxCap>;

public:
    /** @brief Construct an uninitialized zero-heap half-duplex RS-485 node. */
    Rs485Node() noexcept = default;
    /** @brief Construct and immediately initialize RS-485 node from `opts` when `opts.hw != nullptr`. */
    explicit Rs485Node(const Rs485NodeOptions &opts) noexcept {
        if (opts.hw != nullptr) { (void)init(*opts.hw, opts.hw_ctx, opts); }
    }
    Rs485Node(const Rs485Node &) = delete;
    Rs485Node &operator=(const Rs485Node &) = delete;
    Rs485Node(Rs485Node &&) = delete;
    Rs485Node &operator=(Rs485Node &&) = delete;
    /** @brief Destroy RS-485 node and clear bound callback slots. */
    ~Rs485Node() noexcept = default;

    /** @brief Initialize half-duplex `Rs485Port` and unified `odx::Link` with event `handler` and `opts`. */
    template <typename Handler>
        requires std::is_class_v<std::remove_cvref_t<Handler>>
    [[nodiscard]] Status init(const odx_rs485_hw_t &hw, void *hw_ctx, Handler &handler,
                              const Rs485NodeOptions &opts = {}) noexcept {
        if ((opts.mode != ODX_RS485_MODE_RS485_MASTER) && (opts.mode != ODX_RS485_MODE_RS485_SLAVE)) {
            return Status::InvalidArg;
        }
        this->reset_node();
        this->hw_ = &hw;
        this->hw_ctx_ = hw_ctx;
        const uint32_t tick_hint = (hw.get_tick_ms != nullptr) ? hw.get_tick_ms(hw_ctx) : 0U;
        LinkOptions lo = rs_detail::resolve_rs_link_opts(opts, tick_hint);
        Status st =
            this->port_.init(opts.mode, hw, hw_ctx, lo.node_id, &Rs485Node::on_rs485_frame, opts.on_text_line,
                             (opts.on_text_line != nullptr) ? opts.tap_ctx : this, lo.pipe_max_frame,
                             ODX_CHANNEL_UNIFIED, opts.echo_suppress, false, nullptr, opts.slave_response_timeout_ms,
                             opts.inter_frame_guard_ms, opts.turnaround_delay_ms, opts.tx_tc_timeout_ms,
                             opts.rx_assembly_timeout_ms, opts.max_piggyback_frames, opts.max_grant_bytes);
        if (!ok(st)) { return st; }
        this->transport_.send_fast = nullptr;
        this->transport_.send_reliable = &Rs485Node::tr_send_pipe;
        this->transport_.poll = nullptr;
        this->transport_.get_tick_ms = (hw.get_tick_ms != nullptr) ? &Base::tr_get_tick_ms : nullptr;
        this->transport_.crc = hw.crc;
        this->transport_.is_ready = nullptr;
        this->transport_.caps = ODX_TRANSPORT_CAP_NONE;
        configure_master_poll(opts, lo);
        return this->link_.init(this->transport_, this, handler, lo);
    }

private:
    static void configure_master_poll(const Rs485NodeOptions &opts, LinkOptions &lo) noexcept {
        if (opts.mode != ODX_RS485_MODE_RS485_MASTER) { return; }
        uint32_t eff_poll = opts.poll_interval_ms;
        if ((eff_poll == 0U) && (lo.peer_node_id != 0U) && (lo.peer_node_id != ODX_NODE_ID_BROADCAST)) {
            eff_poll = 20U;
        }
        if ((eff_poll > 0U) && (lo.pipe_hb_interval_ms == 0U)) {
            lo.pipe_hb_interval_ms = eff_poll;
            if (lo.pipe_hb_timeout_ms == 0U) { lo.pipe_hb_timeout_ms = eff_poll * 4U; }
        }
    }

public:
    /** @brief Initialize half-duplex RS-485 node with `opts` using a default no-op event handler. */
    [[nodiscard]] Status init(const odx_rs485_hw_t &hw, void *hw_ctx, const Rs485NodeOptions &opts = {}) noexcept {
        return init(hw, hw_ctx, this->noop_, opts);
    }

    /** @brief Start RS-485 node forwarding to matching `init(...)` overload. */
    template <typename... Args> [[nodiscard]] Status start(Args &&...args) noexcept {
        return init(std::forward<Args>(args)...);
    }

    /** @brief Drive half-duplex transceiver arbitration, timers, and Ordatrix protocol link at `now_ms`. */
    [[nodiscard]] Status poll(uint32_t now_ms) noexcept {
        Status p1 = this->port_.poll(now_ms);
        Status l1 = this->link_.poll(now_ms);
        Status p2 = this->port_.poll(now_ms);
        if (!ok(p1)) { return p1; }
        if (!ok(l1)) { return l1; }
        return p2;
    }

    /** @brief Drive half-duplex RS-485 node using configured HAL `get_tick_ms` clock. */
    [[nodiscard]] Status poll() noexcept { return poll(this->current_now_ms()); }

private:
    static int32_t tr_send_pipe(void *ctx, const uint8_t *data, uint16_t len) {
        auto *self = static_cast<Rs485Node *>(ctx);
        if (self == nullptr) { return static_cast<int32_t>(ODX_ERR_INVALID_ARG); }
        return self->port_.upper_pipe_io()->send_bytes(self->port_.upper_io_ctx(), data, len);
    }

    static void on_rs485_frame(void *ctx, const uint8_t *frame, uint16_t len, const odx_hdr_t *hdr, uint16_t) {
        auto *self = static_cast<Rs485Node *>(ctx);
        if ((self == nullptr) || (hdr == nullptr)) { return; }
        const std::span<const uint8_t> sp(frame, len);
        Status st = self->link_.feed_bytes(sp);
        if ((st != Status::Ok) && odx_msg_type_is_dgram(hdr->msg_type)) {
            (void)self->link_.feed_dgram(sp, self->current_now_ms());
        }
    }
};

} // namespace odx

#endif /* ODX_RS485_NODE_HPP */
