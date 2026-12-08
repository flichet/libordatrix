/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_socket_link_types.hpp
 * @brief Public `SocketRuntime` and `SocketLinkOptions` declarations.
 */
#ifndef ORDATRIX_DETAIL_SOCKET_LINK_TYPES_HPP
#define ORDATRIX_DETAIL_SOCKET_LINK_TYPES_HPP

#include <cstdint>

#include "ordatrix/odx_socket.h"
#include "ordatrix/ordatrix.hpp"

namespace odx {

/** @brief RAII guard initializing and shutting down OS socket runtime support. */
class SocketRuntime {
public:
    /** @brief Initialize OS socket runtime on construction. */
    SocketRuntime() noexcept : ok_(odx_sock_runtime_init() == ODX_OK) {}
    SocketRuntime(const SocketRuntime &) = delete;
    SocketRuntime &operator=(const SocketRuntime &) = delete;
    /** @brief Release OS socket runtime reference count. */
    ~SocketRuntime() {
        if (ok_) { odx_sock_runtime_shutdown(); }
    }
    /** @brief Return true if OS networking initialization succeeded. */
    bool ok() const noexcept { return ok_; }

private:
    bool ok_{false};
};

/** @brief Tuning timers, UDP/TCP mode switches, and frame limits for `SocketLink`. */
struct SocketLinkOptions {
    uint16_t node_id{0x0100U};                           /**< Local Ordatrix node ID (`1..0xFFFE`). */
    uint32_t boot_id{0U};                                /**< Non-zero boot epoch (`0` = random hardware/clock ID). */
    uint32_t sbo_ttl_ms{ODX_SBO_DEFAULT_TTL_MS};         /**< Two-phase SBO prepare token TTL (ms). */
    uint32_t req_timeout_ms{ODX_DEFAULT_REQ_TIMEOUT_MS}; /**< Default request completion timeout (ms). */
    uint16_t udp_ttl_ms{ODX_DEFAULT_DGRAM_TTL_MS};       /**< UDP telemetry datagram TTL (ms). */
    uint32_t udp_flush_interval_ms{0U};                  /**< Max periodic telemetry flush delay (`0` = manual). */
    uint32_t udp_watchdog_ms{0U};                        /**< UDP RX watchdog timeout (`0` disables). */
    uint32_t hb_interval_ms{0U};                         /**< Heartbeat interval (`0` disables). */
    uint32_t hb_timeout_ms{0U};                          /**< Heartbeat silence timeout (`0` disables). */
    uint16_t expected_node_id{ODX_NODE_ID_ANY};          /**< Expected peer node ID (`0` latches first peer). */
    uint16_t peer_node_id{ODX_NODE_ID_ANY};     /**< Optional target peer node ID (`!= 0` calls `select_peer`). */
    bool enable_udp{true};                      /**< Enable dual-channel UDP telemetry alongside TCP. */
    bool auto_worker{false};                    /**< Automatically start worker thread in `listen`/`connect`. */
    uint16_t max_frame_size{0U};                /**< Override frame ceiling (`0` uses UDP/TCP defaults). */
    CrcProfile crc_profile{CrcProfile::Crc32c}; /**< Active CRC integrity profile. */
    bool strict_hd6{false};                     /**< Enforce Hamming distance 6 frame limits. */
};

} /* namespace odx */

#endif /* ORDATRIX_DETAIL_SOCKET_LINK_TYPES_HPP */
