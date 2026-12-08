/* SPDX-License-Identifier: Apache-2.0 */
#include "odx_router_internal.h"

#include <string.h>

#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"

static void odx_router_rx_drop(odx_router_port_t *port, size_t n) {
    if (n >= port->rx_count) {
        port->rx_count = 0U;
        port->rx_off = 0U;
        port->rx_has_byte_ms = false;
        return;
    }
    port->rx_count -= n;
    port->rx_off += n;
    if (port->rx_off >= port->cfg.rx_buf_cap) { port->rx_off -= port->cfg.rx_buf_cap; }
}

static void odx_router_buf_reverse(uint8_t *buf, size_t n) {
    for (size_t i = 0U, j = n; i + 1U < j; ++i) {
        --j;
        uint8_t tmp = buf[i];
        buf[i] = buf[j];
        buf[j] = tmp;
    }
}

static void odx_router_rx_linearize(odx_router_port_t *port, size_t seg_a) {
    size_t cap = port->cfg.rx_buf_cap;
    uint8_t *buf = port->cfg.rx_buf;
    size_t seg_b = port->rx_count - seg_a;
    if (port->rx_count <= port->rx_off) {
        for (size_t i = seg_b; i > 0U; --i) {
            buf[seg_a + i - 1U] = buf[i - 1U];
        }
        memcpy(buf, buf + port->rx_off, seg_a);
        port->rx_off = 0U;
        return;
    }
    odx_router_buf_reverse(buf, port->rx_off);
    odx_router_buf_reverse(buf + port->rx_off, seg_a);
    odx_router_buf_reverse(buf, cap);
    port->rx_off = 0U;
}

static uint32_t odx_router_read_wire_crc(const odx_router_port_t *port, size_t body_len, uint8_t crc_sz) {
    size_t cap = port->cfg.rx_buf_cap;
    size_t pos = ((port->rx_off + body_len) >= cap) ? (port->rx_off + body_len - cap) : (port->rx_off + body_len);
    uint32_t wire_crc = 0U;
    for (uint8_t i = 0U; i < crc_sz; ++i) {
        wire_crc |= ((uint32_t)port->cfg.rx_buf[pos] << (8U * (uint8_t)(i & 3U)));
        if (++pos >= cap) { pos = 0U; }
    }
    return wire_crc;
}

static bool odx_router_check_crc(odx_router_port_t *port, const odx_hdr_t *hdr, size_t *seg_a_io,
                                 uint32_t *out_wire_crc) {
    odx_crc_profile_t prof = odx_flags_get_crc_profile(hdr->flags);
    uint8_t crc_sz = odx_crc_profile_size(prof);
    size_t body_len = (size_t)ODX_HDR_SIZE + (size_t)hdr->payload_len + (size_t)odx_hdr_addr_size(hdr->flags);
    if ((port->cfg.crc_fn != NULL) && (*seg_a_io < body_len)) {
        odx_router_rx_linearize(port, *seg_a_io);
        *seg_a_io = port->rx_count;
    }
    const uint8_t *rx_buf = port->cfg.rx_buf;
    uint32_t calc = 0U;
    if (body_len <= *seg_a_io) {
        calc = (port->cfg.crc_fn != NULL) ? port->cfg.crc_fn(prof, rx_buf + port->rx_off, body_len)
                                          : odx_crc_compute(prof, rx_buf + port->rx_off, body_len);
    } else {
        calc = odx_crc_compute_2seg(prof, rx_buf + port->rx_off, *seg_a_io, rx_buf, body_len - *seg_a_io);
    }
    uint32_t wire_crc = odx_router_read_wire_crc(port, body_len, crc_sz);
    calc = (crc_sz == 1U) ? (calc & 0xFFU) : ((crc_sz == 2U) ? (calc & 0xFFFFU) : calc);
    *out_wire_crc = wire_crc;
    return calc == wire_crc;
}

static bool odx_router_dedup_match(const odx_router_t *router, const odx_router_dedup_entry_t *e, const odx_hdr_t *hdr,
                                   uint16_t dst_id, uint32_t crc, uint32_t now_ms) {
    uint8_t flags_lo = (uint8_t)(hdr->flags & 0xFFU);
    if (!e->valid || (e->frame_crc != crc) || (e->src_node_id != hdr->node_id) || (e->dst_node_id != dst_id) ||
        (e->seq != hdr->seq_or_req_id) || (e->msg_type != hdr->msg_type) || (e->flags != flags_lo)) {
        return false;
    }
    return (router->cfg.dedup_window_ms == 0U) || ((uint32_t)(now_ms - e->seen_ms) <= router->cfg.dedup_window_ms);
}

static bool odx_router_dedup_hit(odx_router_t *router, const odx_hdr_t *hdr, uint16_t dst_id, uint32_t crc,
                                 uint32_t now_ms) {
    for (size_t i = 0U; i < ODX_ROUTER_DEDUP_CAP; ++i) {
        if (odx_router_dedup_match(router, &router->dedup[i], hdr, dst_id, crc, now_ms)) { return true; }
    }
    odx_router_dedup_entry_t *s = &router->dedup[router->dedup_head];
    s->frame_crc = crc;
    s->src_node_id = hdr->node_id;
    s->dst_node_id = dst_id;
    s->seq = hdr->seq_or_req_id;
    s->msg_type = hdr->msg_type;
    s->flags = (uint8_t)(hdr->flags & 0xFFU);
    s->seen_ms = now_ms;
    s->valid = true;
    router->dedup_head = (uint8_t)((router->dedup_head + 1U) % ODX_ROUTER_DEDUP_CAP);
    return false;
}

static bool odx_router_send_to_port(odx_router_t *router, uint8_t out_port, const odx_hdr_t *hdr, const uint8_t *frame,
                                    size_t frame_len) {
    odx_router_port_t *p = &router->cfg.ports[out_port];
    if ((p->cfg.channel_mode != ODX_CHANNEL_UNIFIED) &&
        (odx_frame_validate_header(hdr, p->cfg.channel_mode, ODX_MAX_FRAME_SIZE) != ODX_OK)) {
        return false;
    }
    if (frame_len > (size_t)p->eff_max_frame) {
        router->stats.frames_dropped_mtu++;
        return false;
    }
    return p->cfg.send_bytes(p->cfg.send_ctx, frame, frame_len) == ODX_OK;
}

static bool odx_router_flood_ports(odx_router_t *router, uint8_t ingress_port, const odx_hdr_t *hdr,
                                   const uint8_t *frame, size_t frame_len) {
    bool sent_any = false;
    for (uint8_t p = 0U; p < router->cfg.port_count; ++p) {
        if ((p != ingress_port) && odx_router_send_to_port(router, p, hdr, frame, frame_len)) { sent_any = true; }
    }
    return sent_any;
}

static void odx_router_deliver_local(odx_router_t *router, uint8_t ingress_port, const odx_hdr_t *hdr,
                                     uint16_t dst_node_id, const uint8_t *frame, size_t frame_len) {
    if (router->cfg.on_local_frame != NULL) {
        router->cfg.on_local_frame(router->cfg.local_ctx, ingress_port, hdr, dst_node_id, frame, frame_len);
        router->stats.frames_local++;
    }
}

static void odx_router_dispatch_unaddressed(odx_router_t *router, uint8_t ingress_port, const odx_hdr_t *hdr,
                                            const uint8_t *frame, size_t total_len) {
    odx_router_deliver_local(router, ingress_port, hdr, 0U, frame, total_len);
    if (router->cfg.has_default_uplink && (ingress_port != router->cfg.default_uplink_port)) {
        if (odx_router_send_to_port(router, router->cfg.default_uplink_port, hdr, frame, total_len)) {
            router->stats.frames_forwarded++;
        }
    } else if (router->cfg.on_local_frame == NULL) {
        router->stats.frames_dropped_unknown++;
    }
}

static void odx_router_forward_addressed(odx_router_t *router, uint8_t ingress_port, const odx_hdr_t *hdr,
                                         const uint8_t *frame, size_t total_len, uint16_t dst_node_id) {
    const odx_router_route_t *route = odx_router_find_route(router, dst_node_id);
    if (route != NULL) {
        if (route->out_port == ingress_port) {
            router->stats.frames_dropped_split_horizon++;
        } else if (odx_router_send_to_port(router, route->out_port, hdr, frame, total_len)) {
            router->stats.frames_forwarded++;
        }
        return;
    }
    if (router->cfg.flood_unknown) {
        if (odx_router_flood_ports(router, ingress_port, hdr, frame, total_len)) { router->stats.frames_forwarded++; }
        return;
    }
    router->stats.frames_dropped_unknown++;
}

static void odx_router_dispatch_frame(odx_router_t *router, uint8_t ingress_port, const odx_hdr_t *hdr,
                                      const uint8_t *frame, size_t total_len, uint16_t dst_node_id) {
    if ((hdr->flags & ODX_FLAG_ADDRESSED) == 0U) {
        odx_router_dispatch_unaddressed(router, ingress_port, hdr, frame, total_len);
        return;
    }
    if (dst_node_id == ODX_NODE_ID_BROADCAST) {
        odx_router_deliver_local(router, ingress_port, hdr, dst_node_id, frame, total_len);
        (void)odx_router_flood_ports(router, ingress_port, hdr, frame, total_len);
        router->stats.frames_broadcast++;
        return;
    }
    if ((router->cfg.local_node_id != ODX_NODE_ID_ANY) && (dst_node_id == router->cfg.local_node_id)) {
        odx_router_deliver_local(router, ingress_port, hdr, dst_node_id, frame, total_len);
        return;
    }
    odx_router_forward_addressed(router, ingress_port, hdr, frame, total_len, dst_node_id);
}

static bool odx_router_try_decode_hdr(odx_router_t *router, odx_router_port_t *port, odx_hdr_t *hdr, size_t *out_seg_a,
                                      bool *drained) {
    size_t cap = port->cfg.rx_buf_cap;
    if (port->cfg.rx_buf[port->rx_off] != 0x4FU) {
        odx_router_rx_drop(port, 1U);
        return false;
    }
    if (port->rx_count < 2U) {
        *drained = false;
        return false;
    }
    uint8_t b1 = port->cfg.rx_buf[((port->rx_off + 1U) < cap) ? (port->rx_off + 1U) : 0U];
    if (b1 != 0x58U) {
        odx_router_rx_drop(port, 1U);
        return false;
    }
    if (port->rx_count < ODX_HDR_SIZE) {
        *drained = false;
        return false;
    }
    size_t seg_a = (port->rx_off + port->rx_count <= cap) ? port->rx_count : (cap - port->rx_off);
    const uint8_t *hdr_ptr = port->cfg.rx_buf + port->rx_off;
    uint8_t hdr_raw[ODX_HDR_SIZE];
    if (seg_a < ODX_HDR_SIZE) {
        memcpy(hdr_raw, hdr_ptr, seg_a);
        memcpy(hdr_raw + seg_a, port->cfg.rx_buf, ODX_HDR_SIZE - seg_a);
        hdr_ptr = hdr_raw;
    }
    if ((odx_hdr_decode(hdr_ptr, hdr) != ODX_OK) ||
        (odx_frame_validate_header(hdr, port->cfg.channel_mode, port->eff_max_frame) != ODX_OK)) {
        router->stats.frames_dropped_bad_frame++;
        odx_router_rx_drop(port, 1U);
        return false;
    }
    *out_seg_a = seg_a;
    return true;
}

static bool odx_router_step_frame(odx_router_t *router, odx_router_port_t *port, uint8_t ingress_port, uint32_t now_ms,
                                  bool *drained) {
    odx_hdr_t hdr;
    size_t seg_a = 0U;
    if (!odx_router_try_decode_hdr(router, port, &hdr, &seg_a, drained)) { return *drained; }
    size_t total_len = (size_t)odx_hdr_total_frame_len(&hdr);
    if (port->rx_count < total_len) {
        *drained = false;
        return false;
    }
    uint32_t frame_crc = 0U;
    if (!odx_router_check_crc(port, &hdr, &seg_a, &frame_crc)) {
        router->stats.frames_dropped_bad_crc++;
        odx_router_rx_drop(port, 1U);
        return true;
    }
    if (seg_a < total_len) { odx_router_rx_linearize(port, seg_a); }
    const uint8_t *frame = port->cfg.rx_buf + port->rx_off;
    uint16_t dst_node_id = 0U;
    if ((hdr.flags & ODX_FLAG_ADDRESSED) != 0U) {
        dst_node_id = odx_le_read_u16(frame + ODX_HDR_SIZE + hdr.payload_len);
        if (dst_node_id == 0U) {
            router->stats.frames_dropped_bad_frame++;
            odx_router_rx_drop(port, total_len);
            return true;
        }
    }
    if (odx_router_dedup_hit(router, &hdr, dst_node_id, frame_crc, now_ms)) {
        router->stats.frames_dropped_loop++;
        odx_router_rx_drop(port, total_len);
        return true;
    }
    odx_router_learn_source(router, hdr.node_id, ingress_port, now_ms);
    odx_router_dispatch_frame(router, ingress_port, &hdr, frame, total_len, dst_node_id);
    odx_router_rx_drop(port, total_len);
    return true;
}

static bool odx_router_parse_next(odx_router_t *router, uint8_t ingress_port, uint32_t now_ms) {
    odx_router_port_t *port = &router->cfg.ports[ingress_port];
    if (port->rx_parsing) { return false; }
    port->rx_parsing = true;
    bool drained = true;
    while (port->rx_count > 0U) {
        if (!odx_router_step_frame(router, port, ingress_port, now_ms, &drained)) { break; }
    }
    port->rx_parsing = false;
    return drained;
}

odx_status_t odx_router_poll(odx_router_t *router, uint32_t now_ms) {
    if ((router == NULL) || !router->initialized) { return ODX_ERR_INVALID_ARG; }
    router->last_poll_ms = now_ms;
    router->has_poll_clock = true;
    uint32_t eff_to = odx_router_eff_assembly_timeout(router);
    for (uint8_t p = 0U; p < router->cfg.port_count; ++p) {
        odx_router_port_t *port = &router->cfg.ports[p];
        if (port->rx_parsing || (port->rx_count == 0U)) { continue; }
        if (!port->rx_has_byte_ms) {
            port->rx_last_byte_ms = now_ms;
            port->rx_has_byte_ms = true;
            continue;
        }
        if ((uint32_t)(now_ms - port->rx_last_byte_ms) >= eff_to) {
            router->stats.frames_dropped_bad_frame++;
            odx_router_rx_drop(port, 1U);
            if (port->rx_count > 0U) {
                port->rx_last_byte_ms = now_ms;
                port->rx_has_byte_ms = true;
            }
            (void)odx_router_parse_next(router, p, now_ms);
        }
    }
    return ODX_OK;
}

static void odx_router_expire_port_rx(odx_router_t *router, odx_router_port_t *port, uint8_t ingress_port,
                                      uint32_t now_ms) {
    uint32_t eff_to = odx_router_eff_assembly_timeout(router);
    if ((uint32_t)(now_ms - port->rx_last_byte_ms) < eff_to) { return; }
    router->stats.frames_dropped_bad_frame++;
    odx_router_rx_drop(port, 1U);
    if (port->rx_count > 0U) {
        port->rx_last_byte_ms = now_ms;
        port->rx_has_byte_ms = true;
    }
    (void)odx_router_parse_next(router, ingress_port, now_ms);
}

static void odx_router_write_ring(odx_router_port_t *port, const uint8_t *data, size_t len, size_t *offset,
                                  size_t avail) {
    size_t cap = port->cfg.rx_buf_cap;
    size_t rem = len - *offset;
    size_t chunk = (rem < avail) ? rem : avail;
    size_t write_pos = port->rx_off + port->rx_count;
    if (write_pos >= cap) { write_pos -= cap; }
    size_t first = ((write_pos + chunk) <= cap) ? chunk : (cap - write_pos);
    memcpy(port->cfg.rx_buf + write_pos, data + *offset, first);
    if (chunk > first) { memcpy(port->cfg.rx_buf, data + *offset + first, chunk - first); }
    port->rx_count += chunk;
    *offset += chunk;
}

static odx_status_t odx_router_feed_loop(odx_router_t *router, uint8_t ingress_port, odx_router_port_t *port,
                                         const uint8_t *data, size_t len, bool has_clock, uint32_t now_ms) {
    size_t cap = port->cfg.rx_buf_cap;
    size_t offset = 0U;
    while (offset < len) {
        size_t avail = cap - port->rx_count;
        if (port->rx_parsing && ((len - offset) > avail)) { return ODX_ERR_BUFFER_TOO_SMALL; }
        odx_router_write_ring(port, data, len, &offset, avail);
        if (has_clock) {
            port->rx_last_byte_ms = now_ms;
            port->rx_has_byte_ms = true;
        }
        (void)odx_router_parse_next(router, ingress_port, now_ms);
    }
    return ODX_OK;
}

odx_status_t odx_router_feed_bytes(odx_router_t *router, uint8_t ingress_port, const uint8_t *data, size_t len) {
    if ((router == NULL) || !router->initialized || (ingress_port >= router->cfg.port_count) ||
        ((len > 0U) && (data == NULL))) {
        return ODX_ERR_INVALID_ARG;
    }
    bool has_clock = false;
    uint32_t now_ms = odx_router_active_now_ms(router, &has_clock);
    odx_router_port_t *port = &router->cfg.ports[ingress_port];
    if (has_clock && !port->rx_parsing && (port->rx_count > 0U) && port->rx_has_byte_ms) {
        odx_router_expire_port_rx(router, port, ingress_port, now_ms);
    }
    return odx_router_feed_loop(router, ingress_port, port, data, len, has_clock, now_ms);
}
