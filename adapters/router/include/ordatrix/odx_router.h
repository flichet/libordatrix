/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_router.h
 * @brief Deterministic zero-heap Ordatrix frame router API.
 */
#ifndef ODX_ROUTER_H
#define ODX_ROUTER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Capacity of the recent-frame loop-deduplication ring buffer.
 */
#define ODX_ROUTER_DEDUP_CAP 16U

/**
 * @brief Default stalled partial-frame assembly timeout in milliseconds.
 */
#define ODX_ROUTER_DEFAULT_RX_TIMEOUT_MS 500U

/**
 * @brief Forward declaration of the Ordatrix frame router instance.
 */
typedef struct odx_router odx_router_t;

/**
 * @brief Port egress transmit callback delivering a single contiguous raw frame.
 *
 * @param ctx   Caller context bound to the port configuration.
 * @param frame Contiguous validated raw frame bytes on the wire (header + payload + optional dst +
 * CRC).
 * @param len   Total byte length of the frame.
 * @return ODX_OK (0) when the entire @p len-byte frame was accepted synchronously as an
 * all-or-nothing egress unit, or a negative `odx_status_t` if the port rejected or could not queue
 * the frame.
 */
typedef odx_status_t (*odx_router_port_send_fn)(void *ctx, const uint8_t *frame, size_t len);

/**
 * @brief Local delivery callback for frames terminating at or passing through the gateway.
 *
 * @param ctx          Caller context bound to `odx_router_cfg_t.local_ctx`.
 * @param ingress_port Zero-based index of the receiving port.
 * @param hdr          Decoded fixed 24-byte header of the validated frame.
 * @param dst_node_id  Wire destination node ID (0 when `ODX_FLAG_ADDRESSED` is clear).
 * @param frame        Contiguous validated raw frame bytes.
 * @param frame_len    Total byte length of @p frame.
 */
typedef void (*odx_router_local_rx_fn)(void *ctx, uint8_t ingress_port, const odx_hdr_t *hdr, uint16_t dst_node_id,
                                       const uint8_t *frame, size_t frame_len);

/**
 * @brief Optional monotonic millisecond clock callback used for LRU aging, dedup, and stall
 * recovery.
 *
 * @param ctx Caller context bound to `odx_router_cfg_t.time_ctx`.
 * @return Monotonic timestamp in milliseconds.
 */
typedef uint32_t (*odx_router_now_ms_fn)(void *ctx);

/**
 * @brief Per-port static configuration passed at `odx_router_init`.
 */
typedef struct odx_router_port_cfg {
    odx_channel_mode_t channel_mode;    /**< Framing/channel mode enforced on this port. */
    uint16_t max_frame_size;            /**< MTU ceiling in bytes (0 selects the channel default). */
    uint8_t *rx_buf;                    /**< Caller-owned ring buffer storage for ingress bytes. */
    size_t rx_buf_cap;                  /**< Capacity of @p rx_buf in bytes (must be >= effective max_frame_size). */
    odx_router_port_send_fn send_bytes; /**< Contiguous raw frame transmit callback for this port. */
    void *send_ctx;                     /**< Opaque context passed to @p send_bytes. */
    odx_crc_fn_t crc_fn;                /**< Optional custom CRC helper (NULL selects software CRC). */
} odx_router_port_cfg_t;

/**
 * @brief Per-port mutable runtime state stored in caller-owned memory.
 */
typedef struct odx_router_port {
    odx_router_port_cfg_t cfg; /**< Captured port configuration. */
    size_t rx_off;             /**< Read cursor inside the ingress Bip-Buffer. */
    size_t rx_count;           /**< Valid buffered byte count in @p cfg.rx_buf. */
    uint16_t eff_max_frame;    /**< Resolved MTU ceiling in bytes for this port. */
    bool rx_parsing;           /**< Reentrancy guard active while parsing this port's ring. */
    bool rx_has_byte_ms;       /**< True once @p rx_last_byte_ms holds a valid clock sample. */
    uint32_t rx_last_byte_ms;  /**< Monotonic timestamp of the latest ingress byte on this port. */
} odx_router_port_t;

/**
 * @brief Forwarding table entry mapping a destination node ID to an egress port.
 */
typedef struct odx_router_route {
    uint16_t node_id;      /**< Target or learned source node ID. */
    uint8_t out_port;      /**< Egress port index mapped to @p node_id. */
    bool is_static;        /**< True when pinned explicitly by `odx_router_add_static_route`. */
    bool active;           /**< True when slot holds a valid entry. */
    uint32_t last_seen_ms; /**< Caller timestamp when this route was installed or refreshed. */
    uint32_t touch_seq;    /**< Monotonic touch sequence for deterministic LRU tie-breaking. */
} odx_router_route_t;

/**
 * @brief Recent-frame fingerprint used to break forwarding loops.
 */
typedef struct odx_router_dedup_entry {
    uint32_t frame_crc;   /**< Frame CRC tail value used as primary signature. */
    uint16_t src_node_id; /**< Source node ID from header. */
    uint16_t dst_node_id; /**< Destination node ID (0 if unaddressed). */
    uint32_t seq;         /**< Frame `seq_or_req_id` from header. */
    uint8_t msg_type;     /**< Frame message type. */
    uint8_t flags;        /**< Low byte of header flags for quick discrimination. */
    uint32_t seen_ms;     /**< Timestamp when this frame was first accepted. */
    bool valid;           /**< True when this slot holds a recorded fingerprint. */
} odx_router_dedup_entry_t;

/**
 * @brief Diagnostic forwarding and error counters maintained by a router instance.
 */
typedef struct odx_router_stats {
    uint32_t frames_forwarded;             /**< Unicast/flood/uplink egress frame transmissions. */
    uint32_t frames_local;                 /**< Valid frames delivered to `on_local_frame`. */
    uint32_t frames_broadcast;             /**< Valid broadcast frames processed across non-ingress ports. */
    uint32_t frames_dropped_unknown;       /**< Addressed unicast frames dropped due to unknown destination. */
    uint32_t frames_dropped_mtu;           /**< Egress attempts skipped because frame length exceeds port MTU. */
    uint32_t frames_dropped_bad_crc;       /**< Ingress CRC failures causing +1 B stream resync drops. */
    uint32_t frames_dropped_bad_frame;     /**< Malformed headers, stalled partials, or invalid
                                              dst_node_id==0 drops. */
    uint32_t frames_dropped_loop;          /**< Duplicate/looped frames rejected by deduplication ring. */
    uint32_t frames_dropped_split_horizon; /**< Shared-bus unicast frames whose target lives on
                                              ingress port. */
    uint32_t routes_learned;               /**< Dynamic routes inserted via source address learning. */
    uint32_t routes_evicted;               /**< Active dynamic routes displaced via LRU eviction. */
} odx_router_stats_t;

/**
 * @brief Router initialization configuration referencing caller-owned arrays.
 */
typedef struct odx_router_cfg {
    const odx_router_port_cfg_t *port_cfgs; /**< Array of @p port_count port configurations. */
    odx_router_port_t *ports;               /**< Caller-owned array of @p port_count runtime ports. */
    uint8_t port_count;                     /**< Number of switch ports (minimum 2). */
    odx_router_route_t *routes;             /**< Caller-owned forwarding table array. */
    size_t route_cap;                       /**< Slot capacity of @p routes (minimum 1). */
    uint16_t local_node_id;                 /**< Gateway local node ID (ODX_NODE_ID_ANY disables node match). */
    odx_router_local_rx_fn on_local_frame;  /**< Optional local frame delivery callback. */
    void *local_ctx;                        /**< Opaque context passed to @p on_local_frame. */
    odx_router_now_ms_fn now_ms;            /**< Optional monotonic millisecond clock callback. */
    void *time_ctx;                         /**< Opaque context passed to @p now_ms. */
    bool flood_unknown;                     /**< When true, unknown unicast destinations flood non-ingress ports. */
    bool has_default_uplink;                /**< When true, unaddressed frames also forward to @p
                                               default_uplink_port. */
    uint8_t default_uplink_port;            /**< Uplink port index used when @p has_default_uplink is true. */
    uint32_t dedup_window_ms;               /**< Dedup expiry window in ms (0 applies dedup across all 16 slots). */
    uint32_t rx_assembly_timeout_ms;        /**< Partial-frame stall timeout in ms (0 uses 500 ms when
                                               clocked). */
} odx_router_cfg_t;

/**
 * @brief Runtime state of a zero-repack Ordatrix frame router.
 */
struct odx_router {
    odx_router_cfg_t cfg;                                 /**< Sanitized configuration copy (port_cfgs cleared). */
    odx_router_stats_t stats;                             /**< Cumulative forwarding statistics. */
    odx_router_dedup_entry_t dedup[ODX_ROUTER_DEDUP_CAP]; /**< Recent-frame loop prevention ring. */
    uint8_t dedup_head;                                   /**< Next write index inside @p dedup. */
    uint32_t route_clock;                                 /**< Monotonic touch sequence for LRU eviction. */
    uint32_t last_poll_ms;                                /**< Latest monotonic clock provided via `odx_router_poll`. */
    bool has_poll_clock;                                  /**< True after first `odx_router_poll` call. */
    bool initialized;                                     /**< True after successful `odx_router_init`. */
};

/**
 * @brief Initializes a deterministic zero-heap Ordatrix router instance.
 *
 * @param router Uninitialized or reinitialized router handle.
 * @param cfg    Router and per-port configuration pointing to caller-owned storage.
 * @return ODX_OK on success, or ODX_ERR_INVALID_ARG if validation fails.
 */
odx_status_t odx_router_init(odx_router_t *router, const odx_router_cfg_t *cfg);

/**
 * @brief Pins a static route that cannot be overwritten by source learning or LRU eviction.
 *
 * @param router   Initialized router handle.
 * @param node_id  Destination node ID (must not be 0 or ODX_NODE_ID_BROADCAST).
 * @param out_port Target egress port index (< port_count).
 * @return ODX_OK on success, ODX_ERR_TOO_LARGE when table is full of static routes, or
 * ODX_ERR_INVALID_ARG.
 */
odx_status_t odx_router_add_static_route(odx_router_t *router, uint16_t node_id, uint8_t out_port);

/**
 * @brief Removes an active route (static or dynamic) for the specified node ID.
 *
 * @param router  Initialized router handle.
 * @param node_id Node ID to evict from the forwarding table.
 * @return ODX_OK if removed, ODX_ERR_OUT_OF_RANGE if absent, or ODX_ERR_INVALID_ARG.
 */
odx_status_t odx_router_remove_route(odx_router_t *router, uint16_t node_id);

/**
 * @brief Clears all dynamically learned routes while keeping static routes intact.
 *
 * @param router Initialized router handle.
 */
void odx_router_clear_dynamic_routes(odx_router_t *router);

/**
 * @brief Feeds raw wire bytes arriving on @p ingress_port and dispatches all complete valid frames.
 *
 * @param router       Initialized router handle.
 * @param ingress_port Zero-based port index that received @p data.
 * @param data         Byte slice from the ingress link.
 * @param len          Byte length of @p data.
 * @return ODX_OK if accepted and processed, ODX_ERR_BUFFER_TOO_SMALL on reentrant ring overflow, or
 * ODX_ERR_INVALID_ARG.
 */
odx_status_t odx_router_feed_bytes(odx_router_t *router, uint8_t ingress_port, const uint8_t *data, size_t len);

/**
 * @brief Evaluates partial-frame stall timeouts across all ports and advances recovery if stalled.
 *
 * @param router Initialized router handle.
 * @param now_ms Current monotonic millisecond timestamp.
 * @return ODX_OK on success, or ODX_ERR_INVALID_ARG if @p router is invalid.
 */
odx_status_t odx_router_poll(odx_router_t *router, uint32_t now_ms);

/**
 * @brief Copies current router statistics counters to @p out_stats.
 *
 * @param router    Initialized router handle.
 * @param out_stats Destination snapshot buffer.
 * @return ODX_OK on success, or ODX_ERR_INVALID_ARG.
 */
odx_status_t odx_router_get_stats(const odx_router_t *router, odx_router_stats_t *out_stats);

/**
 * @brief Looks up the egress port assigned to @p node_id in the forwarding table.
 *
 * @param router        Initialized router handle.
 * @param node_id       Destination node ID to query.
 * @param out_port      Optional output receiving the matched port index.
 * @param out_is_static Optional output receiving true if the route is static.
 * @return ODX_OK when found, ODX_ERR_OUT_OF_RANGE when absent, or ODX_ERR_INVALID_ARG.
 */
odx_status_t odx_router_lookup(const odx_router_t *router, uint16_t node_id, uint8_t *out_port, bool *out_is_static);

#ifdef __cplusplus
}
#endif

#endif /* ODX_ROUTER_H */
