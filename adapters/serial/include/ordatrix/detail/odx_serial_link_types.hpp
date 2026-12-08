/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_serial_link_types.hpp
 * @brief Public `SerialLinkOptions` declaration.
 */
#ifndef ORDATRIX_DETAIL_SERIAL_LINK_TYPES_HPP
#define ORDATRIX_DETAIL_SERIAL_LINK_TYPES_HPP

#include <cstdint>

#include "ordatrix/odx_serial.h"
#include "ordatrix/ordatrix.hpp"

namespace odx {

/** @brief Tuning timers, expected peer node ID, and frame ceiling for `SerialLink`. */
struct SerialLinkOptions {
    uint16_t node_id{0x0100U};                           /**< Local Ordatrix node ID (`1..0xFFFE`). */
    uint32_t boot_id{0U};                                /**< Non-zero boot epoch (`0` = random hardware/clock ID). */
    uint32_t sbo_ttl_ms{ODX_SBO_DEFAULT_TTL_MS};         /**< Two-phase SBO prepare token TTL (ms). */
    uint32_t req_timeout_ms{ODX_DEFAULT_REQ_TIMEOUT_MS}; /**< Default request completion timeout (ms). */
    uint16_t dgram_ttl_ms{ODX_DEFAULT_DGRAM_TTL_MS};     /**< Datagram batch TTL (ms). */
    uint32_t dgram_flush_interval_ms{0U};                /**< Max periodic telemetry flush delay (`0` = manual). */
    uint32_t dgram_watchdog_ms{0U};                      /**< Datagram RX watchdog timeout (`0` disables). */
    uint32_t hb_interval_ms{0U};                         /**< Heartbeat interval (`0` disables). */
    uint32_t hb_timeout_ms{0U};                          /**< Heartbeat silence timeout (`0` disables). */
    uint16_t expected_node_id{ODX_NODE_ID_ANY};          /**< Expected peer node ID (`0` latches first peer). */
    uint16_t peer_node_id{ODX_NODE_ID_ANY};     /**< Optional target peer node ID (`!= 0` calls `select_peer`). */
    bool auto_worker{false};                    /**< Automatically start worker thread in `open`/`attach`. */
    uint16_t max_frame_size{0U};                /**< Serial frame MTU override (`0` keeps default). */
    CrcProfile crc_profile{CrcProfile::Crc32c}; /**< Active CRC integrity profile. */
    bool strict_hd6{false};                     /**< Enforce Hamming distance 6 frame limits. */
};

} /* namespace odx */

#endif /* ORDATRIX_DETAIL_SERIAL_LINK_TYPES_HPP */
