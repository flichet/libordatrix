/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_stm32f7_node.hpp
 * @brief Declarative `Stm32f7Rs485Options`/`Stm32f7Rs422Options` and zero-heap composite STM32F7 nodes.
 */
#ifndef ODX_STM32F7_NODE_HPP
#define ODX_STM32F7_NODE_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

#include "ordatrix/odx_rs485_node.hpp"
#include "ordatrix/odx_stm32f7.h"

namespace odx {

/** @brief Declarative configuration options for `odx::Stm32f7Rs485Node`. */
struct Stm32f7Rs485Options {
    UART_HandleTypeDef *huart = nullptr;                           /**< Required initialized STM32F7 HAL UART handle. */
    odx_stm32f7_xfer_mode_t xfer_mode = ODX_STM32F7_UART_MODE_DMA; /**< `DMA` (cache-safe) or non-DMA `IT` mode. */
    std::optional<odx_stm32f7_de_mode_t> de_mode =
        std::nullopt;                /**< Explicit `DE` mode (`nullopt` -> `GPIO` if `de_port != nullptr`). */
    GPIO_TypeDef *de_port = nullptr; /**< Optional GPIO port driving `DE` pin. */
    uint16_t de_pin = 0U;            /**< Optional GPIO pin mask driving `DE`. */
    bool de_active_high = true;      /**< Polarity of GPIO `DE` assertion. */
    odx_rs485_mode_t mode = ODX_RS485_MODE_RS485_SLAVE; /**< Half-duplex `MASTER` or `SLAVE` role. */
    uint16_t node_id = 0U;                              /**< Local node ID (`0` = default `1`, else `1..0xFFFE`). */
    uint32_t boot_id = 0U;                              /**< Local reboot epoch (`0` = auto-derive non-zero ID). */
    uint16_t expected_node_id = ODX_NODE_ID_ANY;        /**< Expected peer node ID (`0` latches first peer). */
    uint16_t peer_node_id = ODX_NODE_ID_ANY;            /**< Optional target peer node ID (`!= 0` selects peer). */
    odx_crc_fn_t crc = nullptr;                         /**< Optional CRC hook (`odx_stm32_crc` etc.). */
    uint32_t (*get_tick_ms)(void *tick_ctx) = nullptr;  /**< Optional clock override (`nullptr` -> `HAL_GetTick()`). */
    void *tick_ctx = nullptr;                           /**< Opaque context passed to `get_tick_ms`. */
    void (*on_wake)(void *wake_ctx) = nullptr;          /**< Optional decoupled ISR wakeup callback. */
    void *wake_ctx = nullptr;                           /**< Opaque caller context passed to `on_wake`. */
    Rs485NodeOptions bus{};                             /**< Underlying RS-485 bus and `LinkOptions` parameters. */
};

#if defined(ODX_RS485_HAS_ARQ) || defined(ODX_DOXYGEN)
/** @brief Declarative configuration options for full-duplex `odx::Stm32f7Rs422Node`. */
struct Stm32f7Rs422Options {
    UART_HandleTypeDef *huart = nullptr;                           /**< Required initialized STM32F7 HAL UART handle. */
    odx_stm32f7_xfer_mode_t xfer_mode = ODX_STM32F7_UART_MODE_DMA; /**< `DMA` (cache-safe) or non-DMA `IT` mode. */
    std::optional<odx_stm32f7_de_mode_t> de_mode =
        std::nullopt;                /**< Explicit `DE` mode (`nullopt` -> `GPIO` if `de_port != nullptr`). */
    GPIO_TypeDef *de_port = nullptr; /**< Optional GPIO port driving `DE` pin. */
    uint16_t de_pin = 0U;            /**< Optional GPIO pin mask driving `DE`. */
    bool de_active_high = true;      /**< Polarity of GPIO `DE` assertion. */
    uint16_t node_id = 0U;           /**< Local node ID (`0` = default `1`, else `1..0xFFFE`). */
    uint32_t boot_id = 0U;           /**< Local reboot epoch (`0` = auto-derive non-zero ID). */
    uint16_t expected_node_id = ODX_NODE_ID_ANY;       /**< Expected peer node ID (`0` latches first peer). */
    uint16_t peer_node_id = ODX_NODE_ID_ANY;           /**< Optional target peer node ID (`!= 0` selects peer). */
    odx_crc_fn_t crc = nullptr;                        /**< Optional CRC hook (`odx_stm32_crc` etc.). */
    uint32_t (*get_tick_ms)(void *tick_ctx) = nullptr; /**< Optional clock override (`nullptr` -> `HAL_GetTick()`). */
    void *tick_ctx = nullptr;                          /**< Opaque context passed to `get_tick_ms`. */
    void (*on_wake)(void *wake_ctx) = nullptr;         /**< Optional decoupled ISR wakeup callback. */
    void *wake_ctx = nullptr;                          /**< Opaque caller context passed to `on_wake`. */
    Rs422NodeOptions bus{}; /**< Underlying RS-422 bus, Micro-ARQ, and `LinkOptions` parameters. */
};
#endif

namespace f7_detail {

/** @cond INTERNAL */
template <typename F7Opts, typename BusOpts> inline BusOpts build_bus_opts(const F7Opts &opts) noexcept {
    BusOpts bo = opts.bus;
    if ((bo.node_id == 0U) && (opts.node_id != 0U)) { bo.node_id = opts.node_id; }
    if ((bo.boot_id == 0U) && (opts.boot_id != 0U)) { bo.boot_id = opts.boot_id; }
    if ((bo.expected_node_id == ODX_NODE_ID_ANY) && (opts.expected_node_id != ODX_NODE_ID_ANY)) {
        bo.expected_node_id = opts.expected_node_id;
    }
    if ((bo.peer_node_id == ODX_NODE_ID_ANY) && (opts.peer_node_id != ODX_NODE_ID_ANY)) {
        bo.peer_node_id = opts.peer_node_id;
    }
    return bo;
}

template <typename F7Opts>
inline odx_stm32f7_uart_cfg_t build_uart_cfg(const F7Opts &opts, uint8_t *rx_buf, size_t rx_cap, uint8_t *tx_buf,
                                             size_t tx_cap, odx_rs485_t *port) noexcept {
    odx_stm32f7_uart_cfg_t ucfg{};
    odx_stm32f7_uart_cfg_init(&ucfg);
    ucfg.huart = opts.huart;
    ucfg.xfer_mode = opts.xfer_mode;
    ucfg.de_mode = opts.de_mode.has_value() ? *opts.de_mode
                                            : ((opts.de_port != nullptr) ? ODX_STM32F7_DE_GPIO : ODX_STM32F7_DE_HW_DEM);
    ucfg.de_port = opts.de_port;
    ucfg.de_pin = opts.de_pin;
    ucfg.de_active_high = opts.de_active_high;
    ucfg.defer_rx_start = true;
    ucfg.rx_buf = rx_buf;
    ucfg.rx_buf_cap = rx_cap;
    ucfg.tx_buf = tx_buf;
    ucfg.tx_buf_cap = tx_cap;
    ucfg.port = port;
    ucfg.get_tick_ms = opts.get_tick_ms;
    ucfg.tick_ctx = opts.tick_ctx;
    ucfg.crc = opts.crc;
    ucfg.on_wake = opts.on_wake;
    ucfg.wake_ctx = opts.wake_ctx;
    return ucfg;
}
/** @endcond */

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4324)
#endif

/** @brief Shared CRTP base binding STM32F7 HAL UART/D-Cache drivers to RS-485/RS-422 nodes. */
template <typename Derived, typename NodeType, size_t RxBufCap, size_t TxBufCap>
class Stm32f7NodeMixin
    : public detail::CompositeLinkForwardMixin<Stm32f7NodeMixin<Derived, NodeType, RxBufCap, TxBufCap>> {
    using SelfMixin = Stm32f7NodeMixin<Derived, NodeType, RxBufCap, TxBufCap>;
    friend class detail::CompositeLinkForwardMixin<SelfMixin>;
    friend class detail::LinkOptMixin<SelfMixin>;

public:
    static_assert((RxBufCap % ODX_STM32F7_DCACHE_LINE_SIZE) == 0U, "RxBufCap must be a multiple of 32 bytes");
    static_assert((TxBufCap % ODX_STM32F7_DCACHE_LINE_SIZE) == 0U, "TxBufCap must be a multiple of 32 bytes");

    /** @brief Deinitialize STM32F7 UART adapter, abort pending HAL RX/TX, and clear callback slots. */
    void deinit() noexcept {
        this->clear_cmd_slots_impl();
        odx_stm32f7_uart_deinit(&drv_);
    }

    /** @brief Configure USART hardware `DEM` mode via `HAL_RS485Ex_Init`. */
    Status enable_hw_dem(uint32_t assertion_time, uint32_t deassertion_time,
                         uint32_t polarity = UART_ADVFEATURE_DE_POLARITY_HIGH) noexcept {
        return to_status(odx_stm32f7_uart_enable_hw_dem(drv_.cfg.huart, assertion_time, deassertion_time, polarity));
    }

    /** @brief Forward `HAL_UARTEx_RxEventCallback(huart, size)` from HAL ISR. */
    void on_hal_rx_event(uint16_t size) noexcept { odx_stm32f7_uart_on_rx_event(&drv_, size); }
    /** @brief Forward `HAL_UART_TxCpltCallback(huart)` (`UART_IT_TC`) from HAL ISR. */
    void on_hal_tx_cplt() noexcept { odx_stm32f7_uart_on_tx_cplt(&drv_); }
    /** @brief Forward `HAL_UART_ErrorCallback(huart)` from HAL ISR. */
    void on_hal_error() noexcept { odx_stm32f7_uart_on_error(&drv_); }
    /** @brief Attach or replace decoupled ISR wakeup callback. */
    void set_wake(void (*on_wake)(void *wake_ctx), void *wake_ctx) noexcept {
        odx_stm32f7_uart_set_wake(&drv_, on_wake, wake_ctx);
    }

    /** @brief Poll circular DMA RX cursor if enabled and drive transceiver + link state at `now_ms`. */
    [[nodiscard]] Status poll(uint32_t now_ms) noexcept {
        (void)odx_stm32f7_uart_poll_dma_rx(&drv_);
        return node_.poll(now_ms);
    }
    /** @brief Drive transceiver and link state using the configured HAL millisecond clock. */
    [[nodiscard]] Status poll() noexcept { return poll(current_clock_ms()); }

    /** @brief Access mutable underlying `odx_stm32f7_uart_t` HAL driver. */
    odx_stm32f7_uart_t *uart() noexcept { return &drv_; }
    /** @brief Access const underlying `odx_stm32f7_uart_t` HAL driver. */
    const odx_stm32f7_uart_t *uart() const noexcept { return &drv_; }
    /** @brief Access STM32F7 UART and D-Cache statistics snapshot. */
    odx_stm32f7_uart_stats_t uart_stats() const noexcept { return drv_.stats; }
    /** @brief Access mutable underlying composite bus node. */
    NodeType &node() noexcept { return node_; }
    /** @brief Access const underlying composite bus node. */
    const NodeType &node() const noexcept { return node_; }

    /** @cond INTERNAL */
    auto &fwd_link() noexcept { return node_.link(); }
    const auto &fwd_link() const noexcept { return node_.link(); }
    uint32_t current_clock_ms() const noexcept {
        return (drv_.cfg.get_tick_ms != nullptr) ? drv_.cfg.get_tick_ms(drv_.cfg.tick_ctx) : HAL_GetTick();
    }

private:
    friend Derived;
    Stm32f7NodeMixin() noexcept = default;

protected:
    ~Stm32f7NodeMixin() noexcept { deinit(); }

    alignas(32) std::array<uint8_t, RxBufCap> rx_buf_{};
    alignas(32) std::array<uint8_t, TxBufCap> tx_buf_{};
    alignas(ODX_STM32F7_DCACHE_LINE_SIZE) odx_stm32f7_uart_t drv_{};
    NodeType node_{};
    /** @endcond */
};

} /* namespace f7_detail */

/** @brief Zero-heap STM32F7 half-duplex RS-485 composite node over DMA or non-DMA IT UART. */
template <size_t RxBufCap = 512U, size_t TxBufCap = 512U, size_t TxQueueCap = 2048U, size_t RxRawCap = 1024U,
          size_t TapLineCap = 256U, size_t MaxEntries = 32U, size_t MaxRxCache = 32U,
          size_t RxCap = ODX_SESSION_MIN_RX_BUF, size_t TxCap = ODX_SESSION_MIN_TX_BUF>
class Stm32f7Rs485Node
    : public f7_detail::Stm32f7NodeMixin<
          Stm32f7Rs485Node<RxBufCap, TxBufCap, TxQueueCap, RxRawCap, TapLineCap, MaxEntries, MaxRxCache, RxCap, TxCap>,
          Rs485Node<TxQueueCap, RxRawCap, TapLineCap, MaxEntries, MaxRxCache, RxCap, TxCap>, RxBufCap, TxBufCap> {

public:
    /** @brief Construct an uninitialized zero-heap STM32F7 RS-485 node. */
    Stm32f7Rs485Node() noexcept = default;
    /** @brief Construct and immediately initialize from `opts` when `opts.huart != nullptr`. */
    explicit Stm32f7Rs485Node(const Stm32f7Rs485Options &opts) noexcept {
        if (opts.huart != nullptr) { (void)init(opts); }
    }
    Stm32f7Rs485Node(const Stm32f7Rs485Node &) = delete;
    Stm32f7Rs485Node &operator=(const Stm32f7Rs485Node &) = delete;
    Stm32f7Rs485Node(Stm32f7Rs485Node &&) = delete;
    Stm32f7Rs485Node &operator=(Stm32f7Rs485Node &&) = delete;
    ~Stm32f7Rs485Node() noexcept = default;

    /** @brief Initialize STM32F7 HAL UART driver, RS-485 transceiver, `odx::Link`, and arm RX. */
    template <typename Handler>
        requires std::is_class_v<std::remove_cvref_t<Handler>>
    [[nodiscard]] Status init(Handler &handler, const Stm32f7Rs485Options &opts) noexcept {
        this->deinit();
        const odx_stm32f7_uart_cfg_t ucfg =
            f7_detail::build_uart_cfg(opts, this->rx_buf_.data(), this->rx_buf_.size(), this->tx_buf_.data(),
                                      this->tx_buf_.size(), this->node_.port().raw());
        Status st = to_status(odx_stm32f7_uart_init(&this->drv_, &ucfg));
        if (!ok(st)) { return st; }
        Rs485NodeOptions bo = f7_detail::build_bus_opts<Stm32f7Rs485Options, Rs485NodeOptions>(opts);
        bo.mode = opts.mode;
        st = this->node_.init(*odx_stm32f7_uart_hw(&this->drv_), &this->drv_, handler, bo);
        if (!ok(st)) {
            this->deinit();
            return st;
        }
        st = to_status(odx_stm32f7_uart_start_rx(&this->drv_));
        if (!ok(st)) { this->deinit(); }
        return st;
    }

    /** @brief Initialize STM32F7 RS-485 node with `opts` using default no-op handler. */
    [[nodiscard]] Status init(const Stm32f7Rs485Options &opts) noexcept { return init(noop_, opts); }
    /** @brief Start STM32F7 RS-485 node forwarding to matching `init(...)` overload. */
    template <typename... Args> [[nodiscard]] Status start(Args &&...args) noexcept {
        return init(std::forward<Args>(args)...);
    }

private:
    NoopLinkHandler noop_{};
};

#if defined(ODX_RS485_HAS_ARQ) || defined(ODX_DOXYGEN)
/** @brief Zero-heap STM32F7 full-duplex RS-422 composite node (`OX` + `AQ` Micro-ARQ) over DMA or IT UART. */
template <size_t RxBufCap = 512U, size_t TxBufCap = 512U, size_t TxQueueCap = 2048U, size_t RxRawCap = 1024U,
          size_t TapLineCap = 256U, size_t MaxEntries = 32U, size_t MaxRxCache = 32U,
          size_t RxCap = ODX_SESSION_MIN_RX_BUF, size_t TxCap = ODX_SESSION_MIN_TX_BUF,
          size_t ArqWindow = ODX_ARQ_MAX_WINDOW, size_t ArqSlotMtu = 256U, size_t ArqRawRxCap = 1024U>
class Stm32f7Rs422Node : public f7_detail::Stm32f7NodeMixin<
                             Stm32f7Rs422Node<RxBufCap, TxBufCap, TxQueueCap, RxRawCap, TapLineCap, MaxEntries,
                                              MaxRxCache, RxCap, TxCap, ArqWindow, ArqSlotMtu, ArqRawRxCap>,
                             Rs422Node<TxQueueCap, RxRawCap, TapLineCap, MaxEntries, MaxRxCache, RxCap, TxCap,
                                       ArqWindow, ArqSlotMtu, ArqRawRxCap>,
                             RxBufCap, TxBufCap> {
public:
    /** @brief Construct an uninitialized zero-heap STM32F7 RS-422 node. */
    Stm32f7Rs422Node() noexcept = default;
    /** @brief Construct and immediately initialize from `opts` when `opts.huart != nullptr`. */
    explicit Stm32f7Rs422Node(const Stm32f7Rs422Options &opts) noexcept {
        if (opts.huart != nullptr) { (void)init(opts); }
    }
    Stm32f7Rs422Node(const Stm32f7Rs422Node &) = delete;
    Stm32f7Rs422Node &operator=(const Stm32f7Rs422Node &) = delete;
    Stm32f7Rs422Node(Stm32f7Rs422Node &&) = delete;
    Stm32f7Rs422Node &operator=(Stm32f7Rs422Node &&) = delete;
    ~Stm32f7Rs422Node() noexcept = default;

    /** @brief Initialize STM32F7 HAL UART driver, RS-422/Micro-ARQ port, `odx::Link`, and arm RX. */
    template <typename Handler>
        requires std::is_class_v<std::remove_cvref_t<Handler>>
    [[nodiscard]] Status init(Handler &handler, const Stm32f7Rs422Options &opts) noexcept {
        this->deinit();
        const odx_stm32f7_uart_cfg_t ucfg =
            f7_detail::build_uart_cfg(opts, this->rx_buf_.data(), this->rx_buf_.size(), this->tx_buf_.data(),
                                      this->tx_buf_.size(), this->node_.port().raw());
        Status st = to_status(odx_stm32f7_uart_init(&this->drv_, &ucfg));
        if (!ok(st)) { return st; }
        const Rs422NodeOptions bo = f7_detail::build_bus_opts<Stm32f7Rs422Options, Rs422NodeOptions>(opts);
        st = this->node_.init(*odx_stm32f7_uart_hw(&this->drv_), &this->drv_, handler, bo);
        if (!ok(st)) {
            this->deinit();
            return st;
        }
        st = to_status(odx_stm32f7_uart_start_rx(&this->drv_));
        if (!ok(st)) { this->deinit(); }
        return st;
    }

    /** @brief Initialize STM32F7 RS-422 node with `opts` using default no-op handler. */
    [[nodiscard]] Status init(const Stm32f7Rs422Options &opts) noexcept { return init(noop_, opts); }
    /** @brief Start STM32F7 RS-422 node forwarding to matching `init(...)` overload. */
    template <typename... Args> [[nodiscard]] Status start(Args &&...args) noexcept {
        return init(std::forward<Args>(args)...);
    }

private:
    NoopLinkHandler noop_{};
};
#endif

#ifdef _MSC_VER
#pragma warning(pop)
#endif

} /* namespace odx */

#endif /* ODX_STM32F7_NODE_HPP */
