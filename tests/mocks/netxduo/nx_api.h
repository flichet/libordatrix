/* SPDX-License-Identifier: Apache-2.0 */
#ifndef NX_API_H
#define NX_API_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef unsigned int UINT;
typedef unsigned long ULONG;
typedef void VOID;
typedef unsigned char UCHAR;
typedef char CHAR;

#ifndef NX_NULL
#define NX_NULL ((VOID *)0)
#endif

#define NX_TRUE 1U
#define NX_FALSE 0U

#define NX_SUCCESS 0x00U
#define NX_NO_PACKET 0x01U
#define NX_UNDERFLOW 0x02U
#define NX_OVERFLOW 0x03U
#define NX_PTR_ERROR 0x07U
#define NX_IN_PROGRESS 0x37U
#define NX_NOT_CONNECTED 0x38U
#define NX_NOT_CLOSED 0x35U
#define NX_ALREADY_BOUND 0x22U
#define NX_NOT_BOUND 0x24U
#define NX_NO_MORE_ENTRIES 0x17U
#define NX_INVALID_SOCKET 0x21U
#define NX_UPPER_BOUND_ERROR 0x1EU
#define NX_WINDOW_OVERFLOW 0x39U
#define NX_CONNECTION_PENDING 0x49U

#define NX_NO_WAIT 0x00000000UL
#define NX_WAIT_FOREVER 0xFFFFFFFFUL
#define NX_ANY_PORT 0U

#define NX_UDP_PACKET 28U
#define NX_TCP_PACKET 40U
#define NX_IP_NORMAL 0x00U
#define NX_FRAGMENT_OKAY 0x0000UL

#define NX_TCP_CLOSED 1U
#define NX_TCP_LISTEN_STATE 2U
#define NX_TCP_SYN_RECEIVED 3U
#define NX_TCP_SYN_SENT 4U
#define NX_TCP_ESTABLISHED 5U

#ifdef __cplusplus
#define IP_ADDRESS(a, b, c, d)                                                                                         \
    (((static_cast<ULONG>(a) & 0xFFUL) << 24U) | ((static_cast<ULONG>(b) & 0xFFUL) << 16U) |                           \
     ((static_cast<ULONG>(c) & 0xFFUL) << 8U) | (static_cast<ULONG>(d) & 0xFFUL))
#else
#define IP_ADDRESS(a, b, c, d)                                                                                         \
    ((((ULONG)(a) & 0xFFUL) << 24U) | (((ULONG)(b) & 0xFFUL) << 16U) | (((ULONG)(c) & 0xFFUL) << 8U) |                 \
     ((ULONG)(d) & 0xFFUL))
#endif

typedef struct NX_PACKET_POOL_STRUCT NX_PACKET_POOL;
typedef struct NX_IP_STRUCT NX_IP;
typedef struct NX_UDP_SOCKET_STRUCT NX_UDP_SOCKET;
typedef struct NX_TCP_SOCKET_STRUCT NX_TCP_SOCKET;

typedef struct NX_PACKET_STRUCT {
    NX_PACKET_POOL *nx_packet_pool_owner;
    struct NX_PACKET_STRUCT *nx_packet_next;
    struct NX_PACKET_STRUCT *nx_packet_last;
    ULONG nx_packet_length;
    UCHAR *nx_packet_prepend_ptr;
    UCHAR *nx_packet_append_ptr;
    UCHAR *nx_packet_data_start;
    UCHAR *nx_packet_data_end;
    ULONG _mock_src_ip;
    UINT _mock_src_port;
    bool _mock_in_use;
} NX_PACKET;

struct NX_PACKET_POOL_STRUCT {
    const CHAR *nx_packet_pool_name;
    ULONG nx_packet_pool_id;
    ULONG nx_packet_pool_payload_size;
    ULONG nx_packet_pool_total;
    ULONG nx_packet_pool_available;
    void *_mock_slot;
};

struct NX_IP_STRUCT {
    const CHAR *nx_ip_name;
    ULONG nx_ip_address;
    ULONG nx_ip_id;
    void *_mock_slot;
};

struct NX_UDP_SOCKET_STRUCT {
    const CHAR *nx_udp_socket_name;
    NX_IP *nx_udp_socket_ip_ptr;
    UINT nx_udp_socket_port;
    bool nx_udp_socket_bound;
    ULONG nx_udp_socket_id;
    void *nx_udp_socket_reserved_ptr;
    VOID (*nx_udp_receive_callback)(NX_UDP_SOCKET *socket_ptr);
    void *_mock_slot;
};

struct NX_TCP_SOCKET_STRUCT {
    const CHAR *nx_tcp_socket_name;
    NX_IP *nx_tcp_socket_ip_ptr;
    UINT nx_tcp_socket_port;
    UINT nx_tcp_socket_state;
    ULONG nx_tcp_socket_id;
    void *nx_tcp_socket_reserved_ptr;
    VOID (*nx_tcp_receive_callback)(NX_TCP_SOCKET *socket_ptr);
    VOID (*nx_tcp_disconnect_callback)(NX_TCP_SOCKET *socket_ptr);
    VOID (*nx_tcp_establish_notify)(NX_TCP_SOCKET *socket_ptr);
    void *_mock_slot;
};

UINT nx_packet_pool_create(NX_PACKET_POOL *pool_ptr, CHAR *name_ptr, ULONG payload_size, VOID *memory_ptr,
                           ULONG pool_size);
UINT nx_packet_pool_delete(NX_PACKET_POOL *pool_ptr);
UINT nx_packet_allocate(NX_PACKET_POOL *pool_ptr, NX_PACKET **packet_ptr, ULONG packet_type, ULONG wait_option);
UINT nx_packet_release(NX_PACKET *packet_ptr);
UINT nx_packet_data_append(NX_PACKET *packet_ptr, VOID *data_start, ULONG data_size, NX_PACKET_POOL *pool_ptr,
                           ULONG wait_option);
UINT nx_packet_data_extract_offset(NX_PACKET *packet_ptr, ULONG offset, VOID *buffer_start, ULONG buffer_length,
                                   ULONG *bytes_copied);

UINT nx_ip_create(NX_IP *ip_ptr, CHAR *name_ptr, ULONG ip_address, ULONG network_mask, NX_PACKET_POOL *default_pool,
                  VOID (*ip_link_driver)(void *), VOID *memory_ptr, ULONG memory_size, UINT priority);
UINT nx_ip_delete(NX_IP *ip_ptr);

UINT nx_udp_socket_create(NX_IP *ip_ptr, NX_UDP_SOCKET *socket_ptr, CHAR *name_ptr, ULONG type_of_service,
                          ULONG fragment, UINT time_to_live, ULONG queue_maximum);
UINT nx_udp_socket_delete(NX_UDP_SOCKET *socket_ptr);
UINT nx_udp_socket_bind(NX_UDP_SOCKET *socket_ptr, UINT port, ULONG wait_option);
UINT nx_udp_socket_unbind(NX_UDP_SOCKET *socket_ptr);
UINT nx_udp_socket_send(NX_UDP_SOCKET *socket_ptr, NX_PACKET *packet_ptr, ULONG ip_address, UINT port);
UINT nx_udp_socket_receive(NX_UDP_SOCKET *socket_ptr, NX_PACKET **packet_ptr, ULONG wait_option);
UINT nx_udp_socket_receive_notify(NX_UDP_SOCKET *socket_ptr, VOID (*udp_receive_notify)(NX_UDP_SOCKET *socket_ptr));
UINT nx_udp_source_extract(NX_PACKET *packet_ptr, ULONG *ip_address, UINT *port);

UINT nx_tcp_socket_create(NX_IP *ip_ptr, NX_TCP_SOCKET *socket_ptr, CHAR *name_ptr, ULONG type_of_service,
                          ULONG fragment, ULONG time_to_live, ULONG window_size,
                          VOID (*tcp_urgent_data_callback)(NX_TCP_SOCKET *socket_ptr),
                          VOID (*tcp_disconnect_callback)(NX_TCP_SOCKET *socket_ptr));
UINT nx_tcp_socket_delete(NX_TCP_SOCKET *socket_ptr);
UINT nx_tcp_server_socket_listen(NX_IP *ip_ptr, UINT port, NX_TCP_SOCKET *socket_ptr, UINT listen_queue_size,
                                 VOID (*tcp_listen_callback)(NX_TCP_SOCKET *socket_ptr, UINT port));
UINT nx_tcp_server_socket_accept(NX_TCP_SOCKET *socket_ptr, ULONG wait_option);
UINT nx_tcp_server_socket_unaccept(NX_TCP_SOCKET *socket_ptr);
UINT nx_tcp_server_socket_unlisten(NX_IP *ip_ptr, UINT port);
UINT nx_tcp_server_socket_relisten(NX_IP *ip_ptr, UINT port, NX_TCP_SOCKET *socket_ptr);
UINT nx_tcp_client_socket_bind(NX_TCP_SOCKET *socket_ptr, UINT port, ULONG wait_option);
UINT nx_tcp_client_socket_unbind(NX_TCP_SOCKET *socket_ptr);
UINT nx_tcp_client_socket_connect(NX_TCP_SOCKET *socket_ptr, ULONG server_ip, UINT server_port, ULONG wait_option);
UINT nx_tcp_socket_disconnect(NX_TCP_SOCKET *socket_ptr, ULONG wait_option);
UINT nx_tcp_socket_send(NX_TCP_SOCKET *socket_ptr, NX_PACKET *packet_ptr, ULONG wait_option);
UINT nx_tcp_socket_receive(NX_TCP_SOCKET *socket_ptr, NX_PACKET **packet_ptr, ULONG wait_option);
UINT nx_tcp_socket_receive_notify(NX_TCP_SOCKET *socket_ptr, VOID (*tcp_receive_notify)(NX_TCP_SOCKET *socket_ptr));
UINT nx_tcp_socket_peer_info_get(NX_TCP_SOCKET *socket_ptr, ULONG *peer_ip_address, ULONG *peer_port);

/* Host test simulation helpers (not part of production vendor API). */
void odx_nx_mock_reset(void);
void odx_nx_mock_set_udp_tx_fail(NX_UDP_SOCKET *socket_ptr, UINT fail_count);
void odx_nx_mock_set_tcp_tx_fail(NX_TCP_SOCKET *socket_ptr, UINT fail_count);
void odx_nx_mock_set_tcp_tx_status(NX_TCP_SOCKET *socket_ptr, UINT status, UINT fail_count);
void odx_nx_mock_set_tcp_relisten_pending(NX_TCP_SOCKET *socket_ptr, UINT count);
void odx_nx_mock_set_tcp_accept_stall(NX_TCP_SOCKET *server_socket_ptr, bool stall);
void odx_nx_mock_inject_udp_raw(NX_UDP_SOCKET *dst_socket_ptr, ULONG src_ip, UINT src_port, const UCHAR *data,
                                ULONG len);
void odx_nx_mock_force_tcp_disconnect(NX_TCP_SOCKET *socket_ptr);
ULONG odx_nx_mock_pool_in_use(const NX_PACKET_POOL *pool_ptr);

#ifdef __cplusplus
}
#endif

#endif /* NX_API_H */
