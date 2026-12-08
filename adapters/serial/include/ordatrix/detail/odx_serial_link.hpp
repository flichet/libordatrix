/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_serial_link.hpp
 * @brief Thread-safe serial/pipe `SerialLink` running `ODX_CHANNEL_UNIFIED` framing.
 */
#ifndef ORDATRIX_DETAIL_SERIAL_LINK_HPP
#define ORDATRIX_DETAIL_SERIAL_LINK_HPP

#include "ordatrix/detail/odx_serial_link_ctrl.hpp"
#include "ordatrix/detail/odx_threaded_link_api.hpp"

namespace odx {

/** @brief High-level thread-safe serial/pipe adapter multiplexing streams, logs, and RPCs over one
 * pipe. */
class SerialLink : public host_detail::ThreadedLinkApi<serial_detail::SerialLinkControl> {
public:
    /** @brief Construct a serial link with local `node_id`, optional `boot_id`, and `opts`. */
    explicit SerialLink(uint16_t node_id = 0x0100U, uint32_t boot_id = 0U, const SerialLinkOptions &opts = {})
        : ThreadedLinkApi(node_id, boot_id, opts) {}

    /** @brief Construct a serial link configured purely from `opts`. */
    explicit SerialLink(const SerialLinkOptions &opts) : ThreadedLinkApi(opts.node_id, opts.boot_id, opts) {}

    SerialLink(const SerialLink &) = delete;
    SerialLink &operator=(const SerialLink &) = delete;
    ~SerialLink() = default;
};

} /* namespace odx */

#endif /* ORDATRIX_DETAIL_SERIAL_LINK_HPP */
