/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ODX_ROUTER_INTERNAL_H
#define ODX_ROUTER_INTERNAL_H

#include "ordatrix/odx_router.h"

uint32_t odx_router_active_now_ms(const odx_router_t *router, bool *out_has_clock);
uint32_t odx_router_eff_assembly_timeout(const odx_router_t *router);
odx_router_route_t *odx_router_find_route(const odx_router_t *router, uint16_t node_id);
void odx_router_learn_source(odx_router_t *router, uint16_t src_node_id, uint8_t ingress_port, uint32_t now_ms);

#endif /* ODX_ROUTER_INTERNAL_H */
