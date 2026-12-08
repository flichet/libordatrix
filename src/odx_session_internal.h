/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ODX_SESSION_INTERNAL_H
#define ODX_SESSION_INTERNAL_H

#include "ordatrix/odx_session.h"

uint32_t odx_session_current_ms(const odx_session_t *sess);
uint32_t odx_session_alloc_req_id(odx_session_t *sess);
void odx_session_emit_err(const odx_session_t *sess, odx_status_t err, const odx_hdr_t *hdr);
odx_status_t odx_session_flush_tx(odx_session_t *sess);

typedef struct {
    uint8_t msg_type;
    uint16_t flags;
    uint32_t req_id;
    uint32_t tick_ms;
    uint16_t schema_or_cmd;
    uint16_t payload_len;
    odx_crc_profile_t profile;
    bool strict_hd6;
} odx_session_hdr_spec_t;

void odx_session_init_hdr_with_profile(const odx_session_t *sess, odx_hdr_t *hdr, const odx_session_hdr_spec_t *spec);
void odx_session_init_hdr(const odx_session_t *sess, odx_hdr_t *hdr, const odx_session_hdr_spec_t *spec);
odx_status_t odx_session_tx_reserve_up_to(odx_session_t *sess, uint16_t desired_len, uint16_t min_len,
                                          uint8_t **out_slot, uint16_t *out_granted);
odx_status_t odx_session_tx_begin(odx_session_t *sess, odx_hdr_t *hdr, const odx_session_hdr_spec_t *spec,
                                  uint8_t **out_payload_dst, uint16_t *out_frame_len);
odx_status_t odx_session_tx_finish(odx_session_t *sess, const odx_hdr_t *hdr, uint8_t *payload_dst, uint16_t buf_cap);
void odx_session_tx_cancel(odx_session_t *sess);
odx_status_t odx_session_send_hb_ack(odx_session_t *sess, uint32_t req_id, uint32_t tick_ms, odx_crc_profile_t profile,
                                     bool strict_hd6);
void odx_session_commit_staged_crc(odx_session_t *sess);

odx_status_t odx_session_send_ack(odx_session_t *sess, uint16_t flags, uint32_t req_id, uint16_t schema_or_cmd,
                                  int32_t status_code);

odx_status_t odx_session_send_nack(odx_session_t *sess, uint16_t flags, uint32_t req_id, uint16_t schema_or_cmd,
                                   odx_nack_reason_t reason, odx_status_t status_code);

odx_nack_reason_t odx_cbor_err_to_nack(odx_status_t st);
void odx_session_rx_drop(odx_session_t *sess, size_t n);
bool odx_session_parse_rx(odx_session_t *sess, uint32_t now_ms);

void odx_session_handle_buf_single(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload, uint32_t now_ms);
void odx_session_handle_cmd_exec(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload, uint32_t now_ms);
void odx_session_handle_cmd_prepare(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload, uint32_t now_ms);
void odx_session_handle_cmd_commit(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload, uint32_t now_ms);
void odx_session_handle_cmd_cancel(odx_session_t *sess, const odx_hdr_t *hdr, uint32_t now_ms);

void odx_session_dispatch_frame(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload, uint32_t now_ms,
                                odx_crc_profile_t rx_prof);

void odx_session_client_txn_on_response(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload);
odx_status_t odx_session_client_txn_poll(odx_session_t *sess, uint32_t now_ms);
void odx_session_client_txn_on_reboot(odx_session_t *sess);

odx_status_t odx_blob_handle_frame(odx_session_t *sess, const odx_hdr_t *hdr, const uint8_t *payload);

#endif /* ODX_SESSION_INTERNAL_H */
