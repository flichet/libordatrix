/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_socket_link.hpp
 * @brief Thread-safe OS socket `SocketLink` providing dual UDP/TCP or TCP-only link RPCs and
 * streaming.
 */
#ifndef ORDATRIX_DETAIL_SOCKET_LINK_HPP
#define ORDATRIX_DETAIL_SOCKET_LINK_HPP

#include "ordatrix/detail/odx_socket_link_ctrl.hpp"
#include "ordatrix/detail/odx_threaded_link_api.hpp"

namespace odx {

/** @brief High-level thread-safe socket adapter wrapping `odx_link_t` over non-blocking TCP and UDP
 * sockets. */
class SocketLink : public host_detail::ThreadedLinkApi<socket_detail::SocketLinkControl> {
public:
    /** @brief Construct a socket link with local `node_id`, optional `boot_id`, and `opts`. */
    explicit SocketLink(uint16_t node_id = 0x0100U, uint32_t boot_id = 0U, const SocketLinkOptions &opts = {})
        : ThreadedLinkApi(node_id, boot_id, opts) {}

    /** @brief Construct a socket link configured purely from `opts`. */
    explicit SocketLink(const SocketLinkOptions &opts) : ThreadedLinkApi(opts.node_id, opts.boot_id, opts) {}

    SocketLink(const SocketLink &) = delete;
    SocketLink &operator=(const SocketLink &) = delete;
    ~SocketLink() = default;
};

} /* namespace odx */

#endif /* ORDATRIX_DETAIL_SOCKET_LINK_HPP */
