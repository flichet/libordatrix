/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_netxduo.h
 * @brief Eclipse NetX Duo (`nx_api.h`) dual UDP/TCP zero-copy and buffered transport adapter.
 */
#ifndef ODX_NETXDUO_H
#define ODX_NETXDUO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "nx_api.h"
#include "ordatrix/odx_io.h"
#include "ordatrix/odx_link.h"
#include "ordatrix/odx_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Default NetX Duo TCP/UDP service port when caller supplies `0`. */
#define ODX_NETXDUO_DEFAULT_PORT 19500U
/** @brief Default UDP datagram wire MTU ceiling used by `odx::NetxDuoNode`. */
#define ODX_NETXDUO_DEFAULT_UDP_FRAME 1472U
/** @brief Default TCP stream wire MTU ceiling used by `odx::NetxDuoNode`. */
#define ODX_NETXDUO_DEFAULT_TCP_FRAME 1460U

/** @brief TCP session role of an `odx_netxduo_t` endpoint. */
typedef enum {
    ODX_NETXDUO_ROLE_SERVER = 0, /**< Passive listener accepting inbound client connections and relistening. */
    ODX_NETXDUO_ROLE_CLIENT = 1  /**< Active client initiating and recovering TCP connection to `remote_ip`. */
} odx_netxduo_role_t;

/** @brief `NX_PACKET` TX/RX data-path strategy. */
typedef enum {
    ODX_NETXDUO_MODE_ZEROCOPY = 0, /**< Direct `NX_PACKET` DMA buffer access with `dcache` hooks when contiguous. */
    ODX_NETXDUO_MODE_BUFFERED = 1  /**< Extract/append path via `nx_packet_data_extract_offset` / `append`. */
} odx_netxduo_xfer_mode_t;

/** @brief Internal TCP socket lifecycle phase tracked by `odx_netxduo_t`. */
typedef enum {
    ODX_NETXDUO_TCP_IDLE = 0,       /**< Closed or uninitialized TCP socket. */
    ODX_NETXDUO_TCP_LISTENING = 1,  /**< Server socket listening for inbound TCP client. */
    ODX_NETXDUO_TCP_CONNECTING = 2, /**< Client socket performing non-blocking connect handshake. */
    ODX_NETXDUO_TCP_CONNECTED = 3   /**< Connected TCP session ready for `send_reliable` frames. */
} odx_netxduo_tcp_state_t;

/** @brief Traffic, zero-copy DMA, fallback, and TCP recovery counters for `odx_netxduo_t`. */
typedef struct odx_netxduo_stats {
    uint32_t tx_zerocopy_packets; /**< Outbound frames framed directly into contiguous `NX_PACKET` payload. */
    uint32_t tx_buffered_packets; /**< Outbound frames written via `nx_packet_data_append`. */
    uint32_t rx_zerocopy_packets; /**< Inbound frames dispatched directly from contiguous `NX_PACKET` storage. */
    uint32_t rx_buffered_packets; /**< Inbound chained/buffered frames extracted before link feed. */
    uint32_t tx_send_failures;    /**< Failed UDP/TCP sends whose `NX_PACKET` was explicitly released. */
    uint32_t udp_tx_packets;      /**< Successful `nx_udp_socket_send` transmissions. */
    uint32_t udp_rx_packets;      /**< Processed `nx_udp_socket_receive` packets. */
    uint32_t tcp_tx_packets;      /**< Successful `nx_tcp_socket_send` transmissions. */
    uint32_t tcp_rx_packets;      /**< Processed `nx_tcp_socket_receive` packets. */
    uint32_t tcp_disconnects;     /**< Detected remote disconnects invoking `odx_link_on_disconnect`. */
    uint32_t tcp_reconnects;      /**< Accepted or re-established TCP sessions. */
} odx_netxduo_stats_t;

/** @brief Static caller configuration for initializing `odx_netxduo_t`. */
typedef struct odx_netxduo_cfg {
    NX_IP *ip;                         /**< Required NetX Duo IPv4 instance. */
    NX_PACKET_POOL *pool;              /**< Required packet pool for TX allocations. */
    odx_netxduo_role_t role;           /**< Server listener or client connector role. */
    odx_netxduo_xfer_mode_t xfer_mode; /**< Zero-copy or buffered packet transfer mode. */
    bool enable_udp;                   /**< Enable dual `NX_UDP_SOCKET` best-effort contour. */
    UINT tcp_port;                     /**< Local TCP port (`0` selects default `19500` on server). */
    UINT udp_port;                     /**< Local UDP port (`0` matches TCP on server, ephemeral on client). */
    ULONG remote_ip;                   /**< Remote IPv4 host address (required when client). */
    UINT remote_tcp_port;              /**< Remote TCP port (`0` selects default `19500`). */
    UINT remote_udp_port;              /**< Remote UDP port (`0` tracks TCP/peer `HELLO`). */
    UINT tcp_listen_queue;             /**< Server listen backlog (`0` defaults to `4`). */
    ULONG tcp_window_size;             /**< TCP receive window size (`0` defaults to `4096`). */
    uint32_t connect_timeout_ms; /**< Client non-blocking TCP connect retry timeout (`0` defaults to `2000 ms`). */
    uint8_t *udp_rx_scratch;     /**< Scratch buffer (`>= max UDP payload`) required in `BUFFERED` mode and for chained
                                    multi-`NX_PACKET` UDP datagrams (dropped if `NULL`). */
    uint16_t udp_rx_scratch_cap; /**< Byte capacity of `udp_rx_scratch`. */
    void (*dcache_clean)(void *cache_ctx, const void *addr,
                         size_t len); /**< Optional D-Cache clean hook invoked on contiguous TX spans before DMA TX
                                         (incl. `ZEROCOPY` TX). */
    /**
     * @brief Optional RX cache hook (`pkt->nx_packet_prepend_ptr` points past stripped Ethernet/IP/UDP/TCP
     * headers and is NOT `32 B`-aligned; Cortex-M7 `SCB_InvalidateDCache_by_Addr` belongs in the low-level
     * NetX Duo MAC driver on the `32 B`-aligned DMA buffer).
     */
    void (*dcache_invalidate)(void *cache_ctx, void *addr, size_t len);
    void *cache_ctx;                         /**< Opaque caller context for D-Cache hooks. */
    uint32_t (*get_tick_ms)(void *tick_ctx); /**< Optional monotonic ms clock callback. */
    void *tick_ctx;                          /**< Opaque context passed to `get_tick_ms`. */
    odx_crc_fn_t crc;                        /**< Optional hardware CRC hook for `odx_transport_t`. */
    void (*on_wake)(void *wake_ctx);         /**< Optional decoupled wake callback triggered by NetX notifies. */
    void *wake_ctx;                          /**< Opaque caller context passed to `on_wake`. */
} odx_netxduo_cfg_t;

/** @brief Runtime NetX Duo dual UDP + TCP adapter bound to `odx_link_t`. */
typedef struct odx_netxduo {
    odx_netxduo_cfg_t cfg;             /**< Copied configuration parameters and hooks. */
    NX_UDP_SOCKET udp_sock;            /**< Optional NetX Duo UDP socket for `BestEffort` datagrams. */
    NX_TCP_SOCKET tcp_sock;            /**< NetX Duo TCP socket for `Reliable` stream & control. */
    odx_transport_t transport;         /**< Ordatrix transport vtable wired into `odx_link_t`. */
    odx_link_t *bound_link;            /**< Optional bound `odx_link_t` updated during `poll`. */
    odx_netxduo_tcp_state_t tcp_state; /**< Current TCP lifecycle state. */
    uint32_t connect_start_ms;         /**< Timestamp when client entered `ODX_NETXDUO_TCP_CONNECTING`. */
    ULONG peer_ip;                     /**< Latched peer IPv4 address for outbound UDP datagrams. */
    UINT peer_udp_port;                /**< Latched peer UDP port from connect, `HELLO`, or inbound UDP. */
    UINT local_udp_port;               /**< Bound local UDP port number (`0` when disabled). */
    bool udp_created;                  /**< True while `udp_sock` is created and bound. */
    bool tcp_created;                  /**< True while `tcp_sock` is created. */
    bool tcp_bound;                    /**< True while client `tcp_sock` is bound to local port. */
    bool tcp_listening;                /**< True while server `tcp_sock` owns listen slot on `tcp_port`. */
    bool tcp_connected;                /**< True when TCP transport is connected and ready. */
    bool initialized;                  /**< True after successful `odx_netxduo_init`. */
    odx_netxduo_stats_t stats;         /**< Cumulative packet and connection telemetry counters. */
} odx_netxduo_t;

/** @brief Populate `cfg` with deterministic NetX Duo adapter defaults (`ZEROCOPY`, `enable_udp = true`). */
void odx_netxduo_cfg_init(odx_netxduo_cfg_t *cfg);
/** @brief Initialize NetX Duo sockets, callbacks, and `odx_transport_t` table inside `nx`. */
odx_status_t odx_netxduo_init(odx_netxduo_t *nx, const odx_netxduo_cfg_t *cfg);
/** @brief Disconnect, unaccept/unbind/unlisten, and delete created NetX Duo sockets cleanly. */
void odx_netxduo_deinit(odx_netxduo_t *nx);
/**
 * @brief Advance TCP accept/connect/reconnect state, drain UDP/TCP RX packets, and poll `link`.
 * @warning Must be driven from a single owner thread (or external ThreadX mutex); TCP disconnects
 *          deterministically scrub SBO/staging state, cancel pending schema/txn with `ODX_ERR_IO`, and
 *          chunk outbound TCP sends to `<= 1460 B` (`536 B` retry on `NX_UPPER_BOUND_ERROR`).
 */
odx_status_t odx_netxduo_poll(odx_netxduo_t *nx, odx_link_t *link, uint32_t now_ms);
/** @brief Return the bound `odx_transport_t` vtable (`ODX_TRANSPORT_CAP_RELIABLE_PIPE`). */
const odx_transport_t *odx_netxduo_transport(const odx_netxduo_t *nx);
/** @brief Update decoupled wakeup callback (`on_wake(wake_ctx)`) after initialization. */
void odx_netxduo_set_wake(odx_netxduo_t *nx, void (*on_wake)(void *wake_ctx), void *wake_ctx);
/** @brief Copy packet and connection statistics snapshot into `out_stats`. */
odx_status_t odx_netxduo_get_stats(const odx_netxduo_t *nx, odx_netxduo_stats_t *out_stats);

/** @cond INTERNAL */
odx_status_t odx_netxduo_tcp_setup(odx_netxduo_t *nx);
void odx_netxduo_tcp_teardown(odx_netxduo_t *nx);
void odx_netxduo_tcp_step(odx_netxduo_t *nx, odx_link_t *link, uint32_t now_ms);
int32_t odx_netxduo_tcp_send(void *ctx, const uint8_t *data, uint16_t len);
void odx_netxduo_tcp_drain_rx(odx_netxduo_t *nx, odx_link_t *link);
void odx_netxduo_invoke_wake(const odx_netxduo_t *nx);
/** @endcond */

#ifdef __cplusplus
}
#endif

#endif /* ODX_NETXDUO_H */
