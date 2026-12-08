/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_router_internal.h"

#include <string.h>

uint32_t odx_router_active_now_ms(const odx_router_t *router, bool *out_has_clock) {
    if (router->cfg.now_ms != NULL) {
        *out_has_clock = true;
        return router->cfg.now_ms(router->cfg.time_ctx);
    }
    if (router->has_poll_clock) {
        *out_has_clock = true;
        return router->last_poll_ms;
    }
    *out_has_clock = false;
    return 0U;
}

uint32_t odx_router_eff_assembly_timeout(const odx_router_t *router) {
    return (router->cfg.rx_assembly_timeout_ms > 0U) ? router->cfg.rx_assembly_timeout_ms
                                                     : ODX_ROUTER_DEFAULT_RX_TIMEOUT_MS;
}

odx_router_route_t *odx_router_find_route(const odx_router_t *router, uint16_t node_id) {
    for (size_t i = 0U; i < router->cfg.route_cap; ++i) {
        odx_router_route_t *r = &router->cfg.routes[i];
        if (r->active && (r->node_id == node_id)) { return r; }
    }
    return NULL;
}

static bool odx_router_is_older_route(const odx_router_t *router, const odx_router_route_t *r,
                                      const odx_router_route_t *lru_slot, uint32_t now_ms) {
    if (lru_slot == NULL) { return true; }
    uint32_t r_age = (uint32_t)(now_ms - r->last_seen_ms);
    uint32_t lru_age = (uint32_t)(now_ms - lru_slot->last_seen_ms);
    if (r_age != lru_age) { return r_age > lru_age; }
    return (uint32_t)(router->route_clock - r->touch_seq) > (uint32_t)(router->route_clock - lru_slot->touch_seq);
}

static odx_router_route_t *odx_router_pick_route_slot(odx_router_t *router, uint32_t now_ms) {
    odx_router_route_t *lru_slot = NULL;
    for (size_t i = 0U; i < router->cfg.route_cap; ++i) {
        odx_router_route_t *r = &router->cfg.routes[i];
        if (!r->active) { return r; }
        if (!r->is_static && odx_router_is_older_route(router, r, lru_slot, now_ms)) { lru_slot = r; }
    }
    return lru_slot;
}

static odx_status_t odx_router_upsert_route(odx_router_t *router, uint16_t node_id, uint8_t port_idx, bool is_static,
                                            uint32_t now_ms) {
    odx_router_route_t *existing = odx_router_find_route(router, node_id);
    if (existing != NULL) {
        router->route_clock++;
        existing->touch_seq = router->route_clock;
        existing->last_seen_ms = now_ms;
        if (is_static || !existing->is_static) {
            existing->out_port = port_idx;
            existing->is_static = is_static;
        }
        return ODX_OK;
    }
    odx_router_route_t *target = odx_router_pick_route_slot(router, now_ms);
    if (target == NULL) { return ODX_ERR_TOO_LARGE; }
    if (target->active) { router->stats.routes_evicted++; }
    router->route_clock++;
    target->node_id = node_id;
    target->out_port = port_idx;
    target->is_static = is_static;
    target->active = true;
    target->last_seen_ms = now_ms;
    target->touch_seq = router->route_clock;
    if (!is_static) { router->stats.routes_learned++; }
    return ODX_OK;
}

void odx_router_learn_source(odx_router_t *router, uint16_t src_node_id, uint8_t ingress_port, uint32_t now_ms) {
    if ((src_node_id == ODX_NODE_ID_ANY) || (src_node_id == ODX_NODE_ID_BROADCAST)) { return; }
    if ((router->cfg.local_node_id != ODX_NODE_ID_ANY) && (src_node_id == router->cfg.local_node_id)) { return; }
    (void)odx_router_upsert_route(router, src_node_id, ingress_port, false, now_ms);
}

static bool odx_router_ports_valid(const odx_router_cfg_t *cfg) {
    for (uint8_t p = 0U; p < cfg->port_count; ++p) {
        const odx_router_port_cfg_t *pc = &cfg->port_cfgs[p];
        uint16_t eff = odx_channel_effective_max_frame(pc->channel_mode, pc->max_frame_size);
        if ((eff < (ODX_HDR_SIZE + 1U)) || (pc->rx_buf == NULL) || (pc->rx_buf_cap < (size_t)eff) ||
            (pc->send_bytes == NULL)) {
            return false;
        }
    }
    return true;
}

static bool odx_router_cfg_valid(const odx_router_cfg_t *cfg) {
    if ((cfg == NULL) || (cfg->port_cfgs == NULL) || (cfg->ports == NULL) || (cfg->port_count < 2U) ||
        (cfg->routes == NULL) || (cfg->route_cap == 0U)) {
        return false;
    }
    if (cfg->local_node_id == ODX_NODE_ID_BROADCAST) { return false; }
    if (cfg->has_default_uplink && (cfg->default_uplink_port >= cfg->port_count)) { return false; }
    return odx_router_ports_valid(cfg);
}

odx_status_t odx_router_init(odx_router_t *router, const odx_router_cfg_t *cfg) {
    if ((router == NULL) || !odx_router_cfg_valid(cfg)) { return ODX_ERR_INVALID_ARG; }

    memset(router, 0, sizeof(*router));
    router->cfg = *cfg;
    router->cfg.port_cfgs = NULL;
    memset(router->cfg.ports, 0, (size_t)cfg->port_count * sizeof(odx_router_port_t));
    memset(router->cfg.routes, 0, cfg->route_cap * sizeof(odx_router_route_t));
    for (uint8_t p = 0U; p < cfg->port_count; ++p) {
        router->cfg.ports[p].cfg = cfg->port_cfgs[p];
        router->cfg.ports[p].eff_max_frame =
            odx_channel_effective_max_frame(cfg->port_cfgs[p].channel_mode, cfg->port_cfgs[p].max_frame_size);
    }
    router->initialized = true;
    return ODX_OK;
}

odx_status_t odx_router_add_static_route(odx_router_t *router, uint16_t node_id, uint8_t out_port) {
    if ((router == NULL) || !router->initialized || (node_id == ODX_NODE_ID_ANY) ||
        (node_id == ODX_NODE_ID_BROADCAST) || (out_port >= router->cfg.port_count)) {
        return ODX_ERR_INVALID_ARG;
    }
    if ((router->cfg.local_node_id != ODX_NODE_ID_ANY) && (node_id == router->cfg.local_node_id)) {
        return ODX_ERR_INVALID_ARG;
    }
    bool unused_has_clock = false;
    uint32_t now_ms = odx_router_active_now_ms(router, &unused_has_clock);
    return odx_router_upsert_route(router, node_id, out_port, true, now_ms);
}

odx_status_t odx_router_remove_route(odx_router_t *router, uint16_t node_id) {
    if ((router == NULL) || !router->initialized || (node_id == ODX_NODE_ID_ANY)) { return ODX_ERR_INVALID_ARG; }
    odx_router_route_t *r = odx_router_find_route(router, node_id);
    if (r == NULL) { return ODX_ERR_OUT_OF_RANGE; }
    memset(r, 0, sizeof(*r));
    return ODX_OK;
}

void odx_router_clear_dynamic_routes(odx_router_t *router) {
    if ((router == NULL) || !router->initialized) { return; }
    for (size_t i = 0U; i < router->cfg.route_cap; ++i) {
        if (router->cfg.routes[i].active && !router->cfg.routes[i].is_static) {
            memset(&router->cfg.routes[i], 0, sizeof(router->cfg.routes[i]));
        }
    }
}

odx_status_t odx_router_get_stats(const odx_router_t *router, odx_router_stats_t *out_stats) {
    if ((router == NULL) || !router->initialized || (out_stats == NULL)) { return ODX_ERR_INVALID_ARG; }
    *out_stats = router->stats;
    return ODX_OK;
}

odx_status_t odx_router_lookup(const odx_router_t *router, uint16_t node_id, uint8_t *out_port, bool *out_is_static) {
    if ((router == NULL) || !router->initialized || (node_id == ODX_NODE_ID_ANY)) { return ODX_ERR_INVALID_ARG; }
    const odx_router_route_t *r = odx_router_find_route(router, node_id);
    if (r == NULL) { return ODX_ERR_OUT_OF_RANGE; }
    if (out_port != NULL) { *out_port = r->out_port; }
    if (out_is_static != NULL) { *out_is_static = r->is_static; }
    return ODX_OK;
}
