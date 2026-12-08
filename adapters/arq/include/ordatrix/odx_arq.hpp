/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_arq.hpp
 * @brief Zero-allocation C++20 Selective-Repeat Micro-ARQ wrapper (`odx::ArqPipe`).
 */
#ifndef ODX_ARQ_HPP
#define ODX_ARQ_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

#include "ordatrix/detail/odx_cpp_link_base.hpp"
#include "ordatrix/odx_arq.h"

namespace odx {

/**
 * @brief Fixed-capacity zero-heap C++20 Selective-Repeat Micro-ARQ stream shim (`odx_arq_t`).
 *
 * @tparam Window   Sliding window size in `[1 .. ODX_ARQ_MAX_WINDOW]`.
 * @tparam SlotMtu  Maximum payload bytes per ARQ DATA segment.
 * @tparam RawRxCap Ingress wire Bip-Buffer capacity (`>= 2 * (ODX_ARQ_HDR_SIZE + SlotMtu + 4)`).
 */
template <size_t Window = ODX_ARQ_MAX_WINDOW, size_t SlotMtu = 256U, size_t RawRxCap = 1024U> class ArqPipe {
    static_assert((Window >= 1U) && (Window <= ODX_ARQ_MAX_WINDOW), "ARQ Window must be in [1 .. ODX_ARQ_MAX_WINDOW]");
    static_assert(SlotMtu >= 1U, "SlotMtu must be >= 1 byte");
    static_assert((ODX_ARQ_HDR_SIZE + SlotMtu + ODX_CRC_SIZE) <= ODX_MAX_FRAME_SIZE,
                  "Wire packet exceeds ODX_MAX_FRAME_SIZE");
    static_assert(RawRxCap >= (2U * (ODX_ARQ_HDR_SIZE + SlotMtu + ODX_CRC_SIZE)),
                  "RawRxCap must fit at least 2 max wire packets");

public:
    /** @brief Callback signature delivering lossless decoded stream bytes upward. */
    using DeliverFn = void (*)(void *, const uint8_t *, size_t);
    /** @brief Optional callback invoked when `max_retries` window abort occurs. */
    using ErrorFn = void (*)(void *, odx_status_t);

    /** @brief Construct an uninitialized fixed-capacity ARQ pipe with zero heap allocations. */
    ArqPipe() = default;

    ArqPipe(const ArqPipe &) = delete;
    ArqPipe &operator=(const ArqPipe &) = delete;
    ArqPipe(ArqPipe &&) = delete;
    ArqPipe &operator=(ArqPipe &&) = delete;
    ~ArqPipe() noexcept {
        std::memset(&raw_, 0, sizeof(raw_));
        bound_link_ = nullptr;
    }

    /**
     * @brief Initializes the underlying C11 ARQ engine using custom delivery/error callbacks.
     *
     * @param raw_io                 Noisy byte-stream contract beneath ARQ.
     * @param raw_ctx                Opaque context passed to @p raw_io.
     * @param on_deliver             Callback receiving strictly in-order decoded stream bytes.
     * @param app_ctx                Opaque context forwarded to @p on_deliver and @p on_error.
     * @param crc_profile            CRC integrity profile appended to ARQ wire frames.
     * @param boot_id                Non-zero boot epoch folded into `epoch_id` if `epoch_id == 0`.
     * @param epoch_id               Explicit non-zero epoch ID (`0` folds @p boot_id).
     * @param initial_rto_ms         Initial retransmission timeout in ms before first RTT sample.
     * @param min_rto_ms             Minimum adaptive RTO clamp in ms.
     * @param max_rto_ms             Maximum exponential-backoff RTO clamp in ms.
     * @param ack_delay_ms           Standalone ACK holdoff delay in ms (`0` = immediate).
     * @param max_retries            Maximum RTO retries per segment before abort.
     * @param rx_assembly_timeout_ms Stalled partial raw-frame timeout in ms.
     * @param on_error               Optional error callback on timeout abort.
     * @return `Status::Ok` on success, or negative `Status` on invalid configuration.
     */
    [[nodiscard]] Status
    init(const odx_pipe_io_t &raw_io, void *raw_ctx, DeliverFn on_deliver, void *app_ctx = nullptr,
         CrcProfile crc_profile = CrcProfile::Crc32c, uint32_t boot_id = 1U, uint16_t epoch_id = 0U,
         uint32_t initial_rto_ms = ODX_ARQ_DEFAULT_INIT_RTO_MS, uint32_t min_rto_ms = ODX_ARQ_DEFAULT_MIN_RTO_MS,
         uint32_t max_rto_ms = ODX_ARQ_DEFAULT_MAX_RTO_MS, uint32_t ack_delay_ms = ODX_ARQ_DEFAULT_ACK_DELAY_MS,
         uint8_t max_retries = ODX_ARQ_DEFAULT_MAX_RETRIES,
         uint32_t rx_assembly_timeout_ms = ODX_ARQ_DEFAULT_RX_TIMEOUT_MS, ErrorFn on_error = nullptr) noexcept {
        odx_arq_cfg_t cfg{};
        odx_arq_cfg_init(&cfg);
        cfg.raw_io = &raw_io;
        cfg.raw_io_ctx = raw_ctx;
        cfg.on_deliver_bytes = on_deliver;
        cfg.on_error = on_error;
        cfg.app_ctx = app_ctx;
        cfg.tx_slots_buf = tx_slots_.data();
        cfg.tx_slots_cap = tx_slots_.size();
        cfg.rx_slots_buf = rx_slots_.data();
        cfg.rx_slots_cap = rx_slots_.size();
        cfg.raw_rx_buf = raw_rx_buf_.data();
        cfg.raw_rx_cap = raw_rx_buf_.size();
        cfg.raw_tx_buf = raw_tx_buf_.data();
        cfg.raw_tx_cap = raw_tx_buf_.size();
        cfg.window_size = static_cast<uint8_t>(Window);
        cfg.slot_mtu = static_cast<uint16_t>(SlotMtu);
        cfg.crc_profile = static_cast<odx_crc_profile_t>(crc_profile);
        cfg.epoch_id = epoch_id;
        cfg.boot_id = boot_id;
        cfg.initial_rto_ms = initial_rto_ms;
        cfg.min_rto_ms = min_rto_ms;
        cfg.max_rto_ms = max_rto_ms;
        cfg.ack_delay_ms = ack_delay_ms;
        cfg.max_retries = max_retries;
        cfg.rx_assembly_timeout_ms = rx_assembly_timeout_ms;
        return to_status(odx_arq_init(&raw_, &cfg));
    }

    /** @brief Overload accepting C `odx_crc_profile_t` for C interoperability. */
    [[nodiscard]] Status
    init(const odx_pipe_io_t &raw_io, void *raw_ctx, DeliverFn on_deliver, void *app_ctx, odx_crc_profile_t crc_profile,
         uint32_t boot_id = 1U, uint16_t epoch_id = 0U, uint32_t initial_rto_ms = ODX_ARQ_DEFAULT_INIT_RTO_MS,
         uint32_t min_rto_ms = ODX_ARQ_DEFAULT_MIN_RTO_MS, uint32_t max_rto_ms = ODX_ARQ_DEFAULT_MAX_RTO_MS,
         uint32_t ack_delay_ms = ODX_ARQ_DEFAULT_ACK_DELAY_MS, uint8_t max_retries = ODX_ARQ_DEFAULT_MAX_RETRIES,
         uint32_t rx_assembly_timeout_ms = ODX_ARQ_DEFAULT_RX_TIMEOUT_MS, ErrorFn on_error = nullptr) noexcept {
        return init(raw_io, raw_ctx, on_deliver, app_ctx, static_cast<CrcProfile>(crc_profile), boot_id, epoch_id,
                    initial_rto_ms, min_rto_ms, max_rto_ms, ack_delay_ms, max_retries, rx_assembly_timeout_ms,
                    on_error);
    }

    /**
     * @brief Initializes ARQ and binds lossless upward byte delivery directly to @p link.
     */
    [[nodiscard]] Status
    init(const odx_pipe_io_t &raw_io, void *raw_ctx, LinkBase &link, CrcProfile crc_profile = CrcProfile::Crc32c,
         uint32_t boot_id = 1U, uint16_t epoch_id = 0U, uint32_t initial_rto_ms = ODX_ARQ_DEFAULT_INIT_RTO_MS,
         uint32_t min_rto_ms = ODX_ARQ_DEFAULT_MIN_RTO_MS, uint32_t max_rto_ms = ODX_ARQ_DEFAULT_MAX_RTO_MS,
         uint32_t ack_delay_ms = ODX_ARQ_DEFAULT_ACK_DELAY_MS, uint8_t max_retries = ODX_ARQ_DEFAULT_MAX_RETRIES,
         uint32_t rx_assembly_timeout_ms = ODX_ARQ_DEFAULT_RX_TIMEOUT_MS, ErrorFn on_error = nullptr) noexcept {
        bound_link_ = &link;
        return init(raw_io, raw_ctx, &ArqPipe::deliver_to_link, this, crc_profile, boot_id, epoch_id, initial_rto_ms,
                    min_rto_ms, max_rto_ms, ack_delay_ms, max_retries, rx_assembly_timeout_ms, on_error);
    }

    /** @brief Overload binding to @p link while accepting C `odx_crc_profile_t`. */
    [[nodiscard]] Status
    init(const odx_pipe_io_t &raw_io, void *raw_ctx, LinkBase &link, odx_crc_profile_t crc_profile,
         uint32_t boot_id = 1U, uint16_t epoch_id = 0U, uint32_t initial_rto_ms = ODX_ARQ_DEFAULT_INIT_RTO_MS,
         uint32_t min_rto_ms = ODX_ARQ_DEFAULT_MIN_RTO_MS, uint32_t max_rto_ms = ODX_ARQ_DEFAULT_MAX_RTO_MS,
         uint32_t ack_delay_ms = ODX_ARQ_DEFAULT_ACK_DELAY_MS, uint8_t max_retries = ODX_ARQ_DEFAULT_MAX_RETRIES,
         uint32_t rx_assembly_timeout_ms = ODX_ARQ_DEFAULT_RX_TIMEOUT_MS, ErrorFn on_error = nullptr) noexcept {
        return init(raw_io, raw_ctx, link, static_cast<CrcProfile>(crc_profile), boot_id, epoch_id, initial_rto_ms,
                    min_rto_ms, max_rto_ms, ack_delay_ms, max_retries, rx_assembly_timeout_ms, on_error);
    }

    /** @brief Binds upward byte delivery to `link.feed_bytes(...)` after or before `init`. */
    void bind_to_link(LinkBase &link) noexcept {
        bound_link_ = &link;
        if (raw_.initialized) {
            raw_.cfg.on_deliver_bytes = &ArqPipe::deliver_to_link;
            raw_.cfg.app_ctx = this;
        }
    }

    /** @brief Upper `odx_pipe_io_t` vtable bridging `odx::Link` or `odx::Session` TX to ARQ. */
    [[nodiscard]] const odx_pipe_io_t *upper_pipe_io() const noexcept { return odx_arq_upper_pipe_io(); }

    /** @brief Build an `odx_transport_t` vtable advertising `ODX_TRANSPORT_CAP_RELIABLE_PIPE`. */
    [[nodiscard]] odx_transport_t transport() const noexcept { return odx_arq_transport(); }

    /** @brief Context pointer paired with @ref upper_pipe_io. */
    [[nodiscard]] void *upper_io_ctx() noexcept { return &raw_; }

    /** @brief Ingests noisy raw wire bytes into ARQ for verification and in-order delivery. */
    [[nodiscard]] Status feed_raw(std::span<const uint8_t> data) noexcept {
        return to_status(odx_arq_feed_raw(&raw_, data.data(), data.size()));
    }

    /** @brief Advances RTO retransmission, delayed ACK, and stall recovery timers at @p now_ms. */
    [[nodiscard]] Status poll(uint32_t now_ms) noexcept { return to_status(odx_arq_poll(&raw_, now_ms)); }

    /** @brief Drains queued wire TX bytes and pending DATA segments immediately. */
    [[nodiscard]] Status flush() noexcept { return to_status(odx_arq_feed_raw(&raw_, nullptr, 0U)); }

    /** @brief Sends an explicit `RST_SYN` epoch synchronization reset to the peer. */
    [[nodiscard]] Status send_reset() noexcept { return to_status(odx_arq_send_reset(&raw_)); }

    /** @brief Returns a snapshot of ARQ packet, retransmission, SACK, and RTT metrics. */
    [[nodiscard]] odx_arq_stats_t stats() const noexcept {
        odx_arq_stats_t st{};
        (void)odx_arq_get_stats(&raw_, &st);
        return st;
    }

    /** @brief Returns mutable pointer to the underlying C11 `odx_arq_t`. */
    [[nodiscard]] odx_arq_t *raw() noexcept { return &raw_; }

    /** @brief Returns const pointer to the underlying C11 `odx_arq_t`. */
    [[nodiscard]] const odx_arq_t *raw() const noexcept { return &raw_; }

    /** @brief Returns mutable pointer to the underlying C11 `odx_arq_t` (`raw()` alias). */
    [[nodiscard]] odx_arq_t *c_arq() noexcept { return &raw_; }

    /** @brief Returns const pointer to the underlying C11 `odx_arq_t` (`raw()` alias). */
    [[nodiscard]] const odx_arq_t *c_arq() const noexcept { return &raw_; }

private:
    static void deliver_to_link(void *ctx, const uint8_t *data, size_t len) {
        auto *self = static_cast<ArqPipe *>(ctx);
        if ((self->bound_link_ != nullptr) && (len > 0U)) {
            (void)self->bound_link_->feed_bytes(std::span<const uint8_t>(data, len));
        }
    }

    std::array<uint8_t, Window * SlotMtu> tx_slots_{};
    std::array<uint8_t, Window * SlotMtu> rx_slots_{};
    std::array<uint8_t, RawRxCap> raw_rx_buf_{};
    std::array<uint8_t, ODX_ARQ_HDR_SIZE + SlotMtu + ODX_CRC_SIZE> raw_tx_buf_{};
    LinkBase *bound_link_{nullptr};
    odx_arq_t raw_{};
};

} // namespace odx

#endif /* ODX_ARQ_HPP */
