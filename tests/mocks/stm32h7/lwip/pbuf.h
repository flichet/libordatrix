/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ODX_MOCK_LWIP_PBUF_H
#define ODX_MOCK_LWIP_PBUF_H

#include <stdint.h>

typedef enum { PBUF_RAW = 0 } pbuf_layer;

typedef enum { PBUF_REF = 0 } pbuf_type;

struct pbuf {
    void *payload;
    uint16_t tot_len;
    uint16_t len;
};

struct pbuf_custom {
    struct pbuf pbuf;
    void (*custom_free_function)(struct pbuf *p);
};

struct pbuf *pbuf_alloced_custom(pbuf_layer l, uint16_t length, pbuf_type type, struct pbuf_custom *p,
                                 void *payload_mem, uint16_t payload_mem_len);
uint8_t pbuf_free(struct pbuf *p);

#endif /* ODX_MOCK_LWIP_PBUF_H */
