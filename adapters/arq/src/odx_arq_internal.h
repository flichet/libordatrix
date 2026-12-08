/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ODX_ARQ_INTERNAL_H
#define ODX_ARQ_INTERNAL_H

#include "ordatrix/odx_arq.h"

uint32_t odx_arq_now_ms(const odx_arq_t *arq, bool *out_has_clock);
uint8_t odx_arq_epoch_tag(uint16_t epoch_id);
uint8_t odx_arq_compute_sack_mask(const odx_arq_t *arq);
odx_status_t odx_arq_flush_raw_tx(odx_arq_t *arq);
odx_status_t odx_arq_pump_tx(odx_arq_t *arq, uint32_t now_ms);
odx_status_t odx_arq_emit_control(odx_arq_t *arq, uint8_t pkt_type, bool force_ack_valid);
odx_status_t odx_arq_send_data_slot(odx_arq_t *arq, uint8_t seq, bool is_retx, uint32_t now_ms);
odx_status_t odx_arq_poll_tx_timeouts(odx_arq_t *arq, uint32_t now_ms);
void odx_arq_update_rtt(odx_arq_t *arq, uint32_t sample_ms);
void odx_arq_reset_state(odx_arq_t *arq, uint16_t new_peer_epoch, bool reset_tx);
void odx_arq_process_ack_sack(odx_arq_t *arq, const odx_arq_hdr_t *hdr, uint32_t now_ms, bool has_clock);
void odx_arq_handle_rx_frame(odx_arq_t *arq, const odx_arq_hdr_t *hdr, const uint8_t *payload, uint32_t now_ms);

#endif /* ODX_ARQ_INTERNAL_H */
