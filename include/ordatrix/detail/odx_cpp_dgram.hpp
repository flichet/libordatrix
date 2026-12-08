/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_cpp_dgram.hpp
 * @brief Zero-allocation C++20 wrappers `DgramTx`, `DgramRx`, and `DgramStream`.
 */
#ifndef ORDATRIX_DETAIL_CPP_DGRAM_HPP
#define ORDATRIX_DETAIL_CPP_DGRAM_HPP

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <type_traits>

#include "ordatrix/detail/odx_cpp_core.hpp"
#include "ordatrix/detail/odx_reflect.hpp"
#include "ordatrix/ordatrix.h"

namespace odx {

/** @brief Zero-allocation C++20 datagram telemetry transmitter wrapping `odx_dgram_tx_t`. */
template <size_t BufCap = ODX_DEFAULT_FRAME_SIZE> class DgramTx {
public:
    static_assert((BufCap >= ODX_MIN_FRAME_SIZE) && (BufCap <= ODX_MAX_FRAME_SIZE),
                  "BufCap must be in [ODX_MIN_FRAME_SIZE .. ODX_MAX_FRAME_SIZE]");
    DgramTx() = default;
    DgramTx(const DgramTx &) = delete;
    DgramTx &operator=(const DgramTx &) = delete;
    ~DgramTx() { std::memset(&raw_, 0, sizeof(raw_)); }

    /** @brief Configure datagram transmission I/O, node/boot identity, batching TTL, and MTU
     * ceiling. */
    Status init(const odx_dgram_io_t &io, void *io_ctx, uint16_t node_id, uint32_t boot_id, uint16_t ttl_ms = 0U,
                uint32_t flush_interval_ms = 0U, uint16_t max_frame_size = 0U) noexcept {
        odx_dgram_tx_cfg_t cfg{&io,           io_ctx,  buf_.data(), static_cast<uint16_t>(buf_.size()),
                               node_id,       boot_id, ttl_ms,      flush_interval_ms,
                               max_frame_size};
        return to_status(odx_dgram_tx_init(&raw_, &cfg));
    }

    /** @brief Enqueue or transmit raw telemetry record bytes under `schema_id` at `tick_ms`. */
    Status push(uint16_t schema_id, uint32_t tick_ms, std::span<const uint8_t> rec) noexcept {
        if (rec.size() > 0xFFFFU) { return Status::MtuExceeded; }
        return to_status(
            odx_dgram_push_record(&raw_, schema_id, tick_ms, rec.data(), static_cast<uint16_t>(rec.size())));
    }

    /** @brief Pack reflected telemetry struct `sample` and push under explicit `schema_id`. */
    template <ReflectedStruct T> Status push(uint16_t schema_id, uint32_t tick_ms, const T &sample) noexcept {
        std::array<uint8_t, wire_size_v<T>> wire{};
        Status st = pack_record(sample, wire);
        if (!ok(st)) { return st; }
        return push(schema_id, tick_ms, wire);
    }

    /** @brief Pack and push reflected telemetry struct `sample` using its compile-time
     * `schema_id_v<T>`. */
    template <ReflectedStruct T> Status push(uint32_t tick_ms, const T &sample) noexcept {
        return push(schema_id_v<T>, tick_ms, sample);
    }

    /** @brief Set outbound multi-drop `dst_node_id` (`0` disables addressing, `0xFFFF` broadcasts).
     */
    void set_dst_node_id(uint16_t id) noexcept { odx_dgram_tx_set_dst_node_id(&raw_, id); }
    /** @brief Return current configured outbound `dst_node_id` (`0` = unaddressed). */
    uint16_t dst_node_id() const noexcept { return odx_dgram_tx_get_dst_node_id(&raw_); }
    /** @brief Flush any buffered telemetry records immediately. */
    Status flush() noexcept { return to_status(odx_dgram_flush(&raw_)); }
    /** @brief Poll automatic batch flush timer against current clock `now_ms`. */
    Status poll(uint32_t now_ms) noexcept { return to_status(odx_dgram_tx_poll(&raw_, now_ms)); }
    /** @brief Return mutable pointer to underlying `odx_dgram_tx_t`. */
    odx_dgram_tx_t *raw() noexcept { return &raw_; }
    /** @brief Return const pointer to underlying `odx_dgram_tx_t`. */
    const odx_dgram_tx_t *raw() const noexcept { return &raw_; }

private:
    std::array<uint8_t, BufCap> buf_{};
    odx_dgram_tx_t raw_{};
};

/** @brief Zero-allocation C++20 datagram telemetry receiver with optional `ReasmCap` byte buffer.
 */
template <size_t ReasmCap = 0U> class DgramRx {
public:
    static_assert(ReasmCap <= 0xFFFFU, "ReasmCap must be <= 65535 bytes");
    DgramRx() = default;
    DgramRx(const DgramRx &) = delete;
    DgramRx &operator=(const DgramRx &) = delete;
    ~DgramRx() { std::memset(&raw_, 0, sizeof(raw_)); }

    /** @brief Initialize receiver with optional custom I/O (`crc`), handler object, and watchdog
     * config. */
    template <typename Handler>
        requires std::is_class_v<std::remove_cvref_t<Handler>>
    Status init(const odx_dgram_io_t *io, Handler &handler, uint16_t expected_node_id = ODX_NODE_ID_ANY,
                uint32_t watchdog_timeout_ms = 0U, uint16_t max_frame_size = 0U) noexcept {
        cbs_ = make_callbacks<Handler>();
        odx_dgram_rx_cfg_t cfg{};
        cfg.io = io;
        cfg.callbacks = &cbs_;
        cfg.app_ctx = &handler;
        cfg.expected_node_id = expected_node_id;
        cfg.watchdog_timeout_ms = watchdog_timeout_ms;
        cfg.max_frame_size = max_frame_size;
        if constexpr (ReasmCap > 0U) {
            cfg.reasm_buf = reasm_.data();
            cfg.reasm_buf_cap = static_cast<uint16_t>(reasm_.size());
        }
        return to_status(odx_dgram_rx_init(&raw_, &cfg));
    }

    /** @brief Initialize receiver using reference `io` contract and `handler`. */
    template <typename Handler>
        requires std::is_class_v<std::remove_cvref_t<Handler>>
    Status init(const odx_dgram_io_t &io, Handler &handler, uint16_t expected_node_id = ODX_NODE_ID_ANY,
                uint32_t watchdog_timeout_ms = 0U, uint16_t max_frame_size = 0U) noexcept {
        return init(&io, handler, expected_node_id, watchdog_timeout_ms, max_frame_size);
    }

    /** @brief Initialize receiver using built-in software CRC across all 4 profiles (`io ==
     * nullptr`) and `handler`. */
    template <typename Handler>
        requires(std::is_class_v<std::remove_cvref_t<Handler>> &&
                 !std::same_as<std::remove_cvref_t<Handler>, odx_dgram_io_t> &&
                 !std::is_pointer_v<std::remove_cvref_t<Handler>>)
    Status init(Handler &handler, uint16_t expected_node_id = ODX_NODE_ID_ANY, uint32_t watchdog_timeout_ms = 0U,
                uint16_t max_frame_size = 0U) noexcept {
        return init(nullptr, handler, expected_node_id, watchdog_timeout_ms, max_frame_size);
    }

    /** @brief Set local `node_id` to silently drop addressed datagrams destined for other nodes. */
    void set_local_node_id(uint16_t id) noexcept { odx_dgram_rx_set_local_node_id(&raw_, id); }
    /** @brief Validate and dispatch one received datagram frame at clock timestamp `rx_now_ms`. */
    Status feed(std::span<const uint8_t> datagram, uint32_t rx_now_ms) noexcept {
        if (datagram.size() > 0xFFFFU) { return Status::MtuExceeded; }
        return to_status(odx_dgram_feed(&raw_, datagram.data(), static_cast<uint16_t>(datagram.size()), rx_now_ms));
    }
    /** @brief Advance watchdog timeout evaluation against `now_ms`. */
    Status poll(uint32_t now_ms) noexcept { return to_status(odx_dgram_rx_poll(&raw_, now_ms)); }
    /** @brief Return read-only reference to accumulated datagram RX statistics. */
    const odx_dgram_rx_stats_t &stats() const noexcept { return *odx_dgram_rx_stats(&raw_); }
    /** @brief Return mutable pointer to underlying `odx_dgram_rx_t`. */
    odx_dgram_rx_t *raw() noexcept { return &raw_; }
    /** @brief Return const pointer to underlying `odx_dgram_rx_t`. */
    const odx_dgram_rx_t *raw() const noexcept { return &raw_; }

private:
    std::array<uint8_t, (ReasmCap > 0U ? ReasmCap : 1U)> reasm_{};
    odx_app_callbacks_t cbs_{};
    odx_dgram_rx_t raw_{};
};

/** @brief Paired `DgramTx` transmitter and `DgramRx` receiver instance. */
template <size_t ReasmCap = 0U, size_t TxCap = ODX_DEFAULT_FRAME_SIZE> struct DgramStream {
    DgramTx<TxCap> tx{};    /**< Bound datagram transmitter. */
    DgramRx<ReasmCap> rx{}; /**< Bound datagram receiver and fragment reassembler. */
};

} /* namespace odx */

#endif /* ORDATRIX_DETAIL_CPP_DGRAM_HPP */
