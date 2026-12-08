/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ODX_LINK_INTERNAL_H
#define ODX_LINK_INTERNAL_H

#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_link.h"

#define ODX_LINK_PEND_NONE 0U
#define ODX_LINK_PEND_PARAM_GET 1U
#define ODX_LINK_PEND_HELLO 2U
#define ODX_LINK_PEND_BROWSE 3U
#define ODX_LINK_PEND_ENUM_GET 4U

static inline bool odx_link_dgram_tx_configured(const odx_link_t *link) {
    return link->has_dgram_tx || ((link->dgram_tx.cfg.tx_buf != NULL) && (link->dgram_tx.cfg.io != NULL));
}

static inline bool odx_link_transport_ready(const odx_link_t *link) {
    return (link->active_transport == NULL) ||
           odx_transport_is_ready(link->active_transport, link->active_transport_ctx);
}

static inline void odx_link_unlatch_on_live_rx(odx_link_t *link, uint64_t ok_after, uint64_t ok_before,
                                               uint32_t reb_before) {
    if ((ok_after > ok_before) && (link->peer_reboot_seq == reb_before) && odx_link_transport_ready(link)) {
        link->circuit_tripped = false;
    }
}

bool odx_link_val_type_valid(uint8_t val_type);
bool odx_link_val_is_finite(const odx_link_val_t *val);
odx_status_t odx_link_read_entry_val(const odx_link_entry_t *e, odx_link_val_t *out);
odx_status_t odx_link_write_entry_val(odx_link_entry_t *e, const odx_link_val_t *val);
odx_status_t odx_link_check_limits(const odx_link_entry_t *e, const odx_link_val_t *val);

void odx_link_on_dgram_telemetry(void *ctx, const odx_hdr_t *hdr, const uint8_t *rec, uint16_t rec_sz);
odx_status_t odx_link_handle_stream_rec_ex(odx_link_t *link, uint32_t tick_ms, const uint8_t *rec, uint16_t rec_sz,
                                           bool from_reliable);
odx_status_t odx_link_handle_log_rec_ex(odx_link_t *link, uint32_t tick_ms, const uint8_t *rec, uint16_t rec_sz,
                                        bool from_reliable);
void odx_link_clear_pending_events(odx_link_t *link);
void odx_link_poll_pending_events(odx_link_t *link, uint32_t now_ms);
bool odx_link_event_on_response(odx_link_t *link, const odx_hdr_t *hdr, const uint8_t *payload, uint16_t len);
odx_status_t odx_link_send_entry_reliable(odx_link_t *link, odx_link_entry_t *e, const odx_link_val_t *val,
                                          uint32_t now_ms);
bool odx_link_entry_event_pending(const odx_link_t *link, uint16_t entry_id);

odx_status_t odx_link_enc_cbor_val(odx_cbor_enc_t *enc, const odx_link_val_t *val);
odx_status_t odx_link_dec_cbor_val(odx_cbor_dec_t *dec, uint8_t target_type, odx_link_val_t *out);

odx_link_entry_t *odx_link_find_entry_mut(odx_link_t *link, uint16_t id, uint8_t kind, bool rx_bind);
odx_link_entry_t *odx_link_find_pub_entry_mut(odx_link_t *link, uint16_t id);

bool odx_link_key_eq(const char *k, size_t klen, const char *lit);
odx_status_t odx_link_dec_u16_key(odx_cbor_dec_t *dec, uint16_t *out);
odx_status_t odx_link_decode_browse_item(odx_cbor_dec_t *dec, odx_link_remote_item_t *item);
odx_status_t odx_link_parse_browse_resp(const uint8_t *payload, uint16_t len, uint16_t req_cursor, uint16_t *out_total,
                                        uint16_t *out_next, size_t *out_items_off, size_t *out_items_cnt);
void odx_link_emit_one_browse_item(odx_cbor_dec_t *dec, odx_link_browse_item_fn_t br_item, void *cb_ctx);
void odx_link_emit_browse_items(const uint8_t *payload, uint16_t len, size_t items_off, size_t items_cnt,
                                odx_link_browse_item_fn_t br_item, void *cb_ctx);
void odx_link_dispatch_browse_resp(const odx_hdr_t *hdr, const uint8_t *payload, uint16_t len, uint16_t arg,
                                   odx_link_browse_item_fn_t br_item, odx_link_browse_done_fn_t br_done, void *cb_ctx);

odx_status_t odx_link_on_schema_read(void *ctx, uint16_t schema_id, uint8_t *out, uint16_t *out_len);
void odx_link_on_schema_resp(void *ctx, const odx_hdr_t *hdr, const uint8_t *payload, uint16_t len);
void odx_link_on_response(void *ctx, const odx_hdr_t *hdr, const uint8_t *payload, uint16_t len);
odx_status_t odx_link_on_cmd_exec(void *ctx, uint16_t cmd_id, const uint8_t *payload, uint16_t len);
odx_status_t odx_link_on_cmd_prepare(void *ctx, uint16_t cmd_id, const uint8_t *payload, uint16_t len);
odx_status_t odx_link_on_cmd_commit(void *ctx, uint16_t cmd_id);
void odx_link_on_cmd_cancel(void *ctx, uint16_t cmd_id);
void odx_link_on_peer_reboot(void *ctx, uint16_t node_id, uint32_t old_boot_id, uint32_t new_boot_id);
void odx_link_on_comm_error(void *ctx, odx_status_t err, const odx_hdr_t *hdr);
void odx_link_reset_peer_latch(odx_link_t *link, uint16_t expected_node_id);
void odx_link_sync_peer_latch(odx_link_t *link, bool from_dgram);
void odx_link_setup_transports(odx_link_t *link, const odx_dgram_io_t **out_dgram_io, void **out_dgram_ctx,
                               const odx_pipe_io_t **out_pipe_io, void **out_pipe_ctx);
odx_status_t odx_link_poll_streams(odx_link_t *link, uint32_t now_ms);
void odx_link_local_caps(const odx_link_t *link, uint16_t *out_dgram_mtu, uint16_t *out_pipe_mtu);
odx_status_t odx_link_handle_hello_cmd(odx_link_t *link, const uint8_t *payload, uint16_t len);
odx_status_t odx_link_decode_hello_fields(const uint8_t *payload, uint16_t len, uint16_t expect_node_id,
                                          odx_link_hello_info_t *info);

uint32_t odx_link_name_fnv1a32(const char *name);
odx_status_t odx_link_copy_name(char dst[ODX_LINK_NAME_MAX], const char *src);
odx_status_t odx_link_resolve_entry_id(const odx_link_t *link, const char *name, uint16_t explicit_id, bool rx_bind,
                                       uint16_t *out_id);
odx_status_t odx_link_mode_to_rw_flags(odx_mode_flags_t flags, uint8_t *out_flags);
typedef struct {
    uint8_t kind;
    uint16_t schema_id;
    uint16_t arg;
    uint32_t timeout_ms;
    odx_link_param_get_fn_t pg_cb;
    odx_link_hello_fn_t hl_cb;
    odx_link_browse_item_fn_t br_item_cb;
    odx_link_browse_done_fn_t br_done_cb;
    odx_link_enum_item_fn_t en_item_cb;
    odx_link_enum_done_fn_t en_done_cb;
    void *cb_ctx;
} odx_link_schema_req_t;

odx_status_t odx_link_start_schema_req(odx_link_t *link, const odx_link_schema_req_t *req);

odx_status_t odx_link_handle_stream_cfg(odx_link_t *link, const uint8_t *payload, uint16_t len);
odx_status_t odx_link_apply_negotiation(odx_link_t *link, uint16_t peer_dgram_mtu, uint16_t peer_pipe_mtu,
                                        odx_crc_profile_t peer_crc, bool peer_strict_hd6, bool commit_now);
bool odx_link_val_exceeds_deadband(const odx_link_entry_t *e, const odx_link_val_t *cur);
void odx_link_note_congestion(odx_link_t *link);
void odx_link_note_healthy_tx(odx_link_t *link);

void odx_link_xfer_poll(odx_link_t *link, uint32_t now_ms);
bool odx_link_xfer_on_response(odx_link_t *link, const odx_hdr_t *hdr, const uint8_t *payload, uint16_t len);
void odx_link_xfer_abort_tx(odx_link_t *link, odx_status_t status);

odx_status_t odx_link_on_buf_single(void *ctx, const odx_hdr_t *hdr, const uint8_t *data, uint16_t len);
odx_status_t odx_link_on_blob_start(void *ctx, uint16_t blob_type, uint32_t total_size, uint32_t expected_crc);
odx_status_t odx_link_on_blob_chunk(void *ctx, uint32_t offset, const uint8_t *data, uint16_t len);
odx_status_t odx_link_on_blob_finish(void *ctx, uint16_t blob_type, uint32_t total_size, uint32_t actual_crc);
void odx_link_on_blob_abort(void *ctx, uint16_t blob_type, odx_status_t reason);
bool odx_link_bound_size_valid(uint8_t val_type, uint8_t bound_size);
odx_status_t odx_link_check_bound_size_range(uint8_t val_type, uint8_t bound_size, const odx_link_val_t *val);
uint64_t odx_link_fnv1a64(uint64_t h, const uint8_t *p, size_t n);
odx_status_t odx_link_attach_enum_entry(odx_link_t *link, odx_link_entry_t *e, const odx_enum_desc_t *desc,
                                        uint8_t bound_size);
void odx_link_write_batch_hdr(uint8_t *dst, uint16_t rec_sz, uint32_t tick_ms);
uint16_t odx_link_fill_log_rec(uint8_t *rec, odx_log_level_t level, const char *msg, size_t len);
odx_status_t odx_link_send_reliable_log_pipe(odx_link_t *link, odx_log_level_t level, uint32_t tick_ms, const char *msg,
                                             size_t len);

#endif /* ODX_LINK_INTERNAL_H */
