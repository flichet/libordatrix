/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ODX_MOCK_IO_H
#define ODX_MOCK_IO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ordatrix/ordatrix.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ODX_MOCK_DGRAM_Q_CAP 64U
#define ODX_MOCK_PIPE_BUF_CAP 32768U

typedef struct {
    uint8_t data[ODX_MAX_FRAME_SIZE + 16U];
    uint16_t len;
} odx_mock_dgram_pkt_t;

typedef struct {
    odx_mock_dgram_pkt_t items[ODX_MOCK_DGRAM_Q_CAP];
    size_t head;
    size_t tail;
    size_t count;
    uint32_t enqueued;
    uint32_t dropped;
} odx_mock_dgram_queue_t;

typedef struct {
    uint8_t buf[ODX_MOCK_PIPE_BUF_CAP];
    size_t head;
    size_t tail;
    size_t count;
    uint16_t max_send_chunk;
    bool stalled;
    int32_t force_error;
    uint64_t bytes_sent;
} odx_mock_pipe_t;

typedef struct odx_mock_bus odx_mock_bus_t;

typedef struct {
    odx_mock_bus_t *bus;
    uint8_t dir; /* 0 = endpoint A sends to B, 1 = endpoint B sends to A */
} odx_mock_ep_ctx_t;

struct odx_mock_bus {
    uint32_t now_ms;
    odx_mock_dgram_queue_t dgram_a_to_b;
    odx_mock_dgram_queue_t dgram_b_to_a;
    odx_mock_pipe_t pipe_a_to_b;
    odx_mock_pipe_t pipe_b_to_a;
    odx_mock_ep_ctx_t ctx_a;
    odx_mock_ep_ctx_t ctx_b;
    odx_dgram_io_t dgram_io_a;
    odx_dgram_io_t dgram_io_b;
    odx_pipe_io_t pipe_io_a;
    odx_pipe_io_t pipe_io_b;
    odx_transport_t transport_a;
    odx_transport_t transport_b;
    bool ready_a;
    bool ready_b;
    bool use_hw_crc;
    uint32_t hw_crc_calls;
};

void odx_mock_bus_init(odx_mock_bus_t *bus, bool use_hw_crc);
void odx_mock_bus_advance_ms(odx_mock_bus_t *bus, uint32_t delta_ms);

bool odx_mock_dgram_pop(odx_mock_dgram_queue_t *q, uint8_t *out, uint16_t *out_len);
bool odx_mock_dgram_push(odx_mock_dgram_queue_t *q, const uint8_t *data, uint16_t len);

size_t odx_mock_pipe_pop(odx_mock_pipe_t *pipe, uint8_t *out, size_t max_len);
size_t odx_mock_pipe_push_raw(odx_mock_pipe_t *pipe, const uint8_t *data, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* ODX_MOCK_IO_H */
