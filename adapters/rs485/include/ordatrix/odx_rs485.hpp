/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_rs485.hpp
 * @brief Zero-allocation C++20 wrapper for `odx_rs485_t` (`odx::Rs485Port`).
 */
#ifndef ODX_RS485_HPP
#define ODX_RS485_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

#include "ordatrix/detail/odx_cpp_link_base.hpp"
#include "ordatrix/odx_rs485.h"

namespace odx {

/**
 * @brief Fixed-capacity zero-heap C++20 RS-422/RS-485 transceiver port with sanitized text tap.
 *
 * @tparam TxQueueCap Outbound priority TX + active burst buffer capacity in bytes.
 * @tparam RxRawCap   Ingress Bip-Buffer capacity in bytes for frame/text demux.
 * @tparam TapLineCap Sanitized diagnostic text line buffer capacity in bytes (`>= 2`).
 */
template <size_t TxQueueCap = 2048U, size_t RxRawCap = 1024U, size_t TapLineCap = 256U> class Rs485Port {
    static_assert(TxQueueCap >= (ODX_MIN_FRAME_SIZE + 4U), "TxQueueCap must hold at least one frame and record header");
    static_assert(RxRawCap >= ODX_MIN_FRAME_SIZE, "RxRawCap must hold at least ODX_MIN_FRAME_SIZE");
    static_assert(TapLineCap >= 2U, "TapLineCap must hold at least 1 character + NUL");

public:
    /** @brief Construct an uninitialized zero-heap RS-422/RS-485 port. */
    Rs485Port() = default;

    Rs485Port(const Rs485Port &) = delete;
    Rs485Port &operator=(const Rs485Port &) = delete;
    Rs485Port(Rs485Port &&) = delete;
    Rs485Port &operator=(Rs485Port &&) = delete;

    /** @brief Scrub internal transceiver state upon destruction. */
    ~Rs485Port() noexcept {
        std::memset(&raw_, 0, sizeof(raw_));
        bound_link_ = nullptr;
    }

    /**
     * @brief Initialize the RS-422/RS-485 port using explicit frame, text, and raw RX callbacks.
     *
     * @param mode                      Bus mode (RS-422 full-duplex, RS-485 master, or slave).
     * @param hw                        Hardware vtable for `DE`, UART DMA TX, clock, and CRC.
     * @param hw_ctx                    Opaque context pointer passed to @p hw callbacks.
     * @param local_node_id             Local Ordatrix node ID (`1..0xFFFE` required for slave).
     * @param on_frame                  Validated frame callback (optional).
     * @param on_text_line              Sanitized text tap line callback (optional).
     * @param app_ctx                   Opaque context forwarded to application callbacks.
     * @param max_frame_size            Wire MTU ceiling (`0` = 512 B default).
     * @param channel_mode              Channel framing filter (`0` = `ODX_CHANNEL_UNIFIED`).
     * @param echo_suppress             True when `/RE` is tied low and TX echoes on RX.
     * @param raw_stream_mode           True for RS-422 pass-through beneath ARQ.
     * @param on_raw_rx                 Raw RX callback used when @p raw_stream_mode is true.
     * @param slave_response_timeout_ms Master slave-reply timeout in ms (`0` = 10 ms).
     * @param inter_frame_guard_ms      Inter-frame turnaround guard in ms.
     * @param turnaround_delay_ms       Slave `DE` assertion turnaround delay in ms.
     * @param tx_tc_timeout_ms          Fail-safe `DE = 1` watchdog timeout in ms (`0` = 100 ms).
     * @param rx_assembly_timeout_ms    Partial frame stall recovery timeout in ms (`0` = 500 ms).
     * @param max_piggyback_frames      Max extra frames per slave grant burst (`0` = 4).
     * @param max_grant_bytes           Max byte budget per slave grant burst (`0` = 512 B).
     * @return `Status::Ok` on success or negative `Status`.
     */
    [[nodiscard]] Status init(odx_rs485_mode_t mode, const odx_rs485_hw_t &hw, void *hw_ctx,
                              uint16_t local_node_id = ODX_NODE_ID_ANY, odx_rs485_frame_fn on_frame = nullptr,
                              odx_rs485_text_fn on_text_line = nullptr, void *app_ctx = nullptr,
                              uint16_t max_frame_size = 0U, odx_channel_mode_t channel_mode = ODX_CHANNEL_UNIFIED,
                              bool echo_suppress = false, bool raw_stream_mode = false,
                              odx_rs485_raw_rx_fn on_raw_rx = nullptr, uint16_t slave_response_timeout_ms = 0U,
                              uint16_t inter_frame_guard_ms = 0U, uint16_t turnaround_delay_ms = 0U,
                              uint16_t tx_tc_timeout_ms = 0U, uint32_t rx_assembly_timeout_ms = 0U,
                              uint8_t max_piggyback_frames = 0U, uint16_t max_grant_bytes = 0U) noexcept {
        bound_link_ = nullptr;
        odx_rs485_cfg_t cfg{};
        odx_rs485_cfg_init(&cfg);
        cfg.mode = mode;
        cfg.channel_mode = channel_mode;
        cfg.local_node_id = local_node_id;
        cfg.max_frame_size = max_frame_size;
        cfg.hw = &hw;
        cfg.hw_ctx = hw_ctx;
        cfg.on_frame = on_frame;
        cfg.on_text_line = on_text_line;
        cfg.on_raw_rx = on_raw_rx;
        cfg.app_ctx = app_ctx;
        cfg.tx_queue_buf = tx_queue_buf_.data();
        cfg.tx_queue_cap = tx_queue_buf_.size();
        cfg.rx_raw_buf = rx_raw_buf_.data();
        cfg.rx_raw_cap = rx_raw_buf_.size();
        cfg.tap_line_buf = tap_line_buf_.data();
        cfg.tap_line_cap = tap_line_buf_.size();
        cfg.echo_suppress = echo_suppress;
        cfg.raw_stream_mode = raw_stream_mode;
        cfg.slave_response_timeout_ms = slave_response_timeout_ms;
        cfg.inter_frame_guard_ms = inter_frame_guard_ms;
        cfg.turnaround_delay_ms = turnaround_delay_ms;
        cfg.tx_tc_timeout_ms = tx_tc_timeout_ms;
        cfg.rx_assembly_timeout_ms = rx_assembly_timeout_ms;
        cfg.max_piggyback_frames = max_piggyback_frames;
        cfg.max_grant_bytes = max_grant_bytes;
        return to_status(odx_rs485_init(&raw_, &cfg));
    }

    /**
     * @brief Initialize RS-422/RS-485 port and dispatch validated frames directly into @p link.
     *
     * @param mode                      Bus mode (RS-422, RS-485 master, or slave).
     * @param hw                        Hardware vtable for `DE`, UART DMA TX, clock, and CRC.
     * @param hw_ctx                    Opaque context pointer passed to @p hw callbacks.
     * @param link                      Upper `odx::LinkBase` destination for received frames.
     * @param on_text_line              Optional sanitized text tap callback.
     * @param tap_ctx                   Context pointer passed alongside @p on_text_line.
     * @param local_node_id             Local Ordatrix node ID (`1..0xFFFE` required for slave).
     * @param max_frame_size            Wire MTU ceiling (`0` = 512 B default).
     * @param channel_mode              Channel framing filter (`0` = `ODX_CHANNEL_UNIFIED`).
     * @param echo_suppress             True when local TX echoes into RX.
     * @param slave_response_timeout_ms Master slave-reply timeout in ms (`0` = 10 ms).
     * @param inter_frame_guard_ms      Inter-frame turnaround guard in ms.
     * @param turnaround_delay_ms       Slave `DE` assertion turnaround delay in ms.
     * @param tx_tc_timeout_ms          Fail-safe `DE = 1` watchdog timeout in ms (`0` = 100 ms).
     * @param max_piggyback_frames      Max extra frames per slave grant burst (`0` = 4).
     * @param max_grant_bytes           Max byte budget per slave grant burst (`0` = 512 B).
     * @param rx_assembly_timeout_ms    Partial frame stall recovery timeout in ms (`0` = 500 ms).
     * @return `Status::Ok` on success or negative `Status`.
     */
    [[nodiscard]] Status init_link(odx_rs485_mode_t mode, const odx_rs485_hw_t &hw, void *hw_ctx, LinkBase &link,
                                   odx_rs485_text_fn on_text_line = nullptr, void *tap_ctx = nullptr,
                                   uint16_t local_node_id = ODX_NODE_ID_ANY, uint16_t max_frame_size = 0U,
                                   odx_channel_mode_t channel_mode = ODX_CHANNEL_UNIFIED, bool echo_suppress = false,
                                   uint16_t slave_response_timeout_ms = 0U, uint16_t inter_frame_guard_ms = 0U,
                                   uint16_t turnaround_delay_ms = 0U, uint16_t tx_tc_timeout_ms = 0U,
                                   uint8_t max_piggyback_frames = 0U, uint16_t max_grant_bytes = 0U,
                                   uint32_t rx_assembly_timeout_ms = 0U) noexcept {
        text_cb_ = on_text_line;
        text_ctx_ = tap_ctx;
        Status st =
            init(mode, hw, hw_ctx, local_node_id, &Rs485Port::deliver_to_link,
                 (on_text_line != nullptr) ? &Rs485Port::forward_text_line : nullptr, this, max_frame_size,
                 channel_mode, echo_suppress, false, nullptr, slave_response_timeout_ms, inter_frame_guard_ms,
                 turnaround_delay_ms, tx_tc_timeout_ms, rx_assembly_timeout_ms, max_piggyback_frames, max_grant_bytes);
        if (ok(st)) { bound_link_ = &link; }
        return st;
    }

    /** @brief Enqueue one Ordatrix wire frame into the 2-tier priority queue. */
    [[nodiscard]] Status enqueue_frame(std::span<const uint8_t> frame,
                                       odx_rs485_prio_t prio = ODX_RS485_PRIO_AUTO) noexcept {
        if (frame.size() > 65535U) { return Status::TooLarge; }
        return to_status(odx_rs485_enqueue_frame(&raw_, frame.data(), static_cast<uint16_t>(frame.size()), prio));
    }

    /** @brief Enqueue an atomic raw packet (such as an `"AQ"` segment) without mid-packet interleaving. */
    [[nodiscard]] Status enqueue_raw(std::span<const uint8_t> pkt,
                                     odx_rs485_prio_t prio = ODX_RS485_PRIO_AUTO) noexcept {
        if (pkt.size() > 65535U) { return Status::TooLarge; }
        return to_status(odx_rs485_enqueue_raw(&raw_, pkt.data(), static_cast<uint16_t>(pkt.size()), prio));
    }

    /** @brief Notify port that hardware UART Transmission-Complete (`TC == 1`) ISR fired. */
    [[nodiscard]] Status on_uart_tc(uint32_t now_ms) noexcept { return to_status(odx_rs485_on_uart_tc(&raw_, now_ms)); }

    /** @brief Ingest newly written circular UART DMA RX ring bytes up to @p dma_write_pos. */
    [[nodiscard]] Status ingest_dma_ring(std::span<const uint8_t> dma_ring, size_t dma_write_pos) noexcept {
        return to_status(odx_rs485_ingest_dma_ring(&raw_, dma_ring.data(), dma_ring.size(), dma_write_pos));
    }

    /** @brief Feed raw ingress UART bytes directly into echo suppression, frame demux, and text
     * tap. */
    [[nodiscard]] Status feed_rx(std::span<const uint8_t> data) noexcept {
        return to_status(odx_rs485_feed_rx(&raw_, data.data(), data.size()));
    }

    /** @brief Flush any buffered sanitized printable text line lacking a trailing newline. */
    [[nodiscard]] Status tap_flush() noexcept { return to_status(odx_rs485_tap_flush(&raw_)); }

    /** @brief Advance turnaround timers, master slave-reply wait, `DE` fail-safe, and stall
     * recovery. */
    [[nodiscard]] Status poll(uint32_t now_ms) noexcept { return to_status(odx_rs485_poll(&raw_, now_ms)); }

    /** @brief Return snapshot of transceiver and text tap telemetry counters. */
    [[nodiscard]] odx_rs485_stats_t stats() const noexcept { return raw_.stats; }
    /** @brief Return current transceiver state machine phase. */
    [[nodiscard]] odx_rs485_state_t state() const noexcept { return raw_.state; }
    /** @brief Return shared upper `odx_pipe_io_t` adapter table for `odx::Link` or `odx::ArqPipe`.
     */
    [[nodiscard]] const odx_pipe_io_t *upper_pipe_io() const noexcept { return odx_rs485_upper_pipe_io(); }
    /** @brief Return shared upper `odx_dgram_io_t` adapter table for `odx::Link` datagrams. */
    [[nodiscard]] const odx_dgram_io_t *upper_dgram_io() const noexcept { return odx_rs485_upper_dgram_io(); }
    /** @brief Return opaque context pointer to pass to `upper_pipe_io()` / `upper_dgram_io()`. */
    [[nodiscard]] void *upper_io_ctx() noexcept { return &raw_; }
    /** @brief Return mutable pointer to underlying C11 `odx_rs485_t` handle. */
    [[nodiscard]] odx_rs485_t *raw() noexcept { return &raw_; }
    /** @brief Return const pointer to underlying C11 `odx_rs485_t` handle. */
    [[nodiscard]] const odx_rs485_t *raw() const noexcept { return &raw_; }
    /** @brief Return mutable pointer to underlying C11 `odx_rs485_t` handle (`raw()` alias). */
    [[nodiscard]] odx_rs485_t *c_port() noexcept { return &raw_; }
    /** @brief Return const pointer to underlying C11 `odx_rs485_t` handle (`raw()` alias). */
    [[nodiscard]] const odx_rs485_t *c_port() const noexcept { return &raw_; }

private:
    static void deliver_to_link(void *ctx, const uint8_t *frame, uint16_t len, const odx_hdr_t *hdr, uint16_t) {
        auto *self = static_cast<Rs485Port *>(ctx);
        if ((self == nullptr) || (self->bound_link_ == nullptr) || (hdr == nullptr)) { return; }
        const std::span<const uint8_t> sp(frame, len);
        Status st = self->bound_link_->feed_bytes(sp);
        if ((st != Status::Ok) && odx_msg_type_is_dgram(hdr->msg_type)) {
            uint32_t now_ms = self->raw_.has_poll_clock ? self->raw_.last_poll_ms : 0U;
            if ((self->raw_.cfg.hw != nullptr) && (self->raw_.cfg.hw->get_tick_ms != nullptr)) {
                now_ms = self->raw_.cfg.hw->get_tick_ms(self->raw_.cfg.hw_ctx);
            }
            (void)self->bound_link_->feed_dgram(sp, now_ms);
        }
    }

    static void forward_text_line(void *ctx, const char *line, size_t len) {
        auto *self = static_cast<Rs485Port *>(ctx);
        self->text_cb_(self->text_ctx_, line, len);
    }

    odx_rs485_t raw_{};
    std::array<uint8_t, TxQueueCap> tx_queue_buf_{};
    std::array<uint8_t, RxRawCap> rx_raw_buf_{};
    std::array<char, TapLineCap> tap_line_buf_{};
    LinkBase *bound_link_ = nullptr;
    odx_rs485_text_fn text_cb_ = nullptr;
    void *text_ctx_ = nullptr;
};

} // namespace odx

#include "ordatrix/odx_rs485_node.hpp"

#endif /* ODX_RS485_HPP */
