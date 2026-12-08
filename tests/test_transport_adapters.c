/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_link.h"
#include "ordatrix/odx_serial.h"
#include "ordatrix/odx_socket.h"
#include "unity.h"

#include <string.h>

typedef struct {
    odx_sock_udp_t *dgram_sock;
    const char *peer_ip;
    uint16_t hello_ep;
    bool hello_ep_seen;
    bool hello_done;
    odx_status_t hello_st;
    odx_link_hello_info_t hello_info;
    bool cmd_done;
    odx_status_t cmd_st;
    int64_t cmd_arg;
    uint32_t stream_cnt;
    uint32_t last_stream_v;
} adp_state_t;

static void adp_on_hello_ep(void *ctx, uint16_t ep) {
    adp_state_t *s = (adp_state_t *)ctx;
    s->hello_ep = ep;
    s->hello_ep_seen = true;
    if ((s->dgram_sock != NULL) && (s->peer_ip != NULL) && (ep != 0U)) {
        (void)odx_sock_udp_set_peer(s->dgram_sock, s->peer_ip, ep);
    }
}

static void adp_on_hello(void *ctx, odx_status_t st, const odx_link_hello_info_t *info) {
    adp_state_t *s = (adp_state_t *)ctx;
    s->hello_done = true;
    s->hello_st = st;
    if (info != NULL) { s->hello_info = *info; }
}

static odx_status_t adp_srv_cmd(void *ctx, int64_t arg) {
    adp_state_t *s = (adp_state_t *)ctx;
    s->cmd_arg = arg;
    return ODX_OK;
}

static void adp_on_cmd_done(void *ctx, const odx_cmd_result_t *res) {
    adp_state_t *s = (adp_state_t *)ctx;
    s->cmd_done = true;
    s->cmd_st = res->status;
}

static void adp_on_stream(void *ctx, uint16_t sid, uint32_t tick, const odx_link_val_t *v) {
    (void)tick;
    adp_state_t *s = (adp_state_t *)ctx;
    if ((sid == 2U) && (v->type == (uint8_t)ODX_VAL_U32)) {
        s->stream_cnt++;
        s->last_stream_v = v->v.u32;
    }
}

void setUp(void) {}
void tearDown(void) {}

static void test_socket_transport_poll_and_disconnect(void) {
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_runtime_init());

    odx_sock_tcp_listener_t lst;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_tcp_listen(&lst, "127.0.0.1", 0U, 4));
    uint16_t port = odx_sock_tcp_listener_port(&lst);

    odx_sock_tcp_t tcp_cli, tcp_srv;
    odx_sock_udp_t udp_cli, udp_srv;
    memset(&tcp_cli, 0, sizeof(tcp_cli));
    memset(&tcp_srv, 0, sizeof(tcp_srv));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_udp_open(&udp_cli, "127.0.0.1", 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_udp_open(&udp_srv, "127.0.0.1", 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_tcp_connect(&tcp_cli, "127.0.0.1", port, 500U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_tcp_listener_wait(&lst, 500U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_tcp_accept(&lst, &tcp_srv));

    odx_sock_transport_t tr_ctx_srv = {&udp_srv, &tcp_srv};
    odx_sock_transport_t tr_ctx_cli = {&udp_cli, &tcp_cli};
    odx_transport_t tr = odx_sock_transport();
    TEST_ASSERT_NOT_NULL(tr.poll);

    static uint8_t s_dtx[1024], c_dtx[1024];
    static uint8_t s_prx[2048], s_ptx[1024];
    static uint8_t c_prx[2048], c_ptx[1024];
    static odx_link_entry_t s_ent[8], c_ent[8];
    static odx_link_t srv, cli;

    adp_state_t ss, cs;
    memset(&ss, 0, sizeof(ss));
    memset(&cs, 0, sizeof(cs));
    ss.dgram_sock = &udp_srv;
    ss.peer_ip = "127.0.0.1";
    odx_link_callbacks_t scbs = {NULL, NULL, NULL, NULL, adp_on_hello_ep, NULL, NULL};
    odx_link_callbacks_t ccbs = {NULL, NULL, adp_on_stream, NULL, NULL, NULL, NULL};

    odx_link_cfg_t sc, cc;
    odx_link_cfg_init(&sc, 1U, 0x10101010U);
    sc.transport = &tr;
    sc.transport_ctx = &tr_ctx_srv;
    sc.dgram_tx_buf = s_dtx;
    sc.dgram_tx_buf_cap = sizeof(s_dtx);
    sc.pipe_rx_buf = s_prx;
    sc.pipe_rx_buf_cap = sizeof(s_prx);
    sc.pipe_tx_buf = s_ptx;
    sc.pipe_tx_buf_cap = sizeof(s_ptx);
    sc.entries = s_ent;
    sc.entries_cap = 8U;
    sc.callbacks = &scbs;
    sc.app_ctx = &ss;
    sc.expected_node_id = 2U;
    sc.local_dgram_ep = odx_sock_udp_local_port(&udp_srv);
    sc.pipe_max_frame = 512U;
    sc.dgram_max_frame = 512U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&srv, &sc));

    odx_link_cfg_init(&cc, 2U, 0x20202020U);
    cc.transport = &tr;
    cc.transport_ctx = &tr_ctx_cli;
    cc.dgram_tx_buf = c_dtx;
    cc.dgram_tx_buf_cap = sizeof(c_dtx);
    cc.pipe_rx_buf = c_prx;
    cc.pipe_rx_buf_cap = sizeof(c_prx);
    cc.pipe_tx_buf = c_ptx;
    cc.pipe_tx_buf_cap = sizeof(c_ptx);
    cc.entries = c_ent;
    cc.entries_cap = 8U;
    cc.callbacks = &ccbs;
    cc.app_ctx = &cs;
    cc.expected_node_id = 1U;
    cc.local_dgram_ep = odx_sock_udp_local_port(&udp_cli);
    cc.pipe_max_frame = 1024U;
    cc.dgram_max_frame = 1024U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&cli, &cc));

    uint32_t s_val = 777U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&srv, 1U, "cmd", adp_srv_cmd, &ss, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_u32(&srv, 2U, "st", &s_val, 1U));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&cli, 500U, adp_on_hello, &cs));
    for (int i = 0; i < 64 && (!cs.hello_done || !ss.hello_ep_seen || cs.stream_cnt == 0U); ++i) {
        (void)odx_sock_wait_io(&udp_srv, &tcp_srv, false, 5U);
        (void)odx_link_poll(&srv, odx_sock_now_ms());
        (void)odx_sock_wait_io(&udp_cli, &tcp_cli, false, 5U);
        (void)odx_link_poll(&cli, odx_sock_now_ms());
        if (cs.hello_done && (udp_cli.has_peer == false) && (cs.hello_info.dgram_ep != 0U)) {
            (void)odx_sock_udp_set_peer(&udp_cli, "127.0.0.1", cs.hello_info.dgram_ep);
        }
    }
    TEST_ASSERT_TRUE(cs.hello_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, cs.hello_st);
    TEST_ASSERT_EQUAL_UINT16(512U, cli.negotiated_pipe_mtu);
    TEST_ASSERT_EQUAL_UINT16(512U, cli.negotiated_dgram_mtu);
    TEST_ASSERT_EQUAL_UINT16(512U, cli.dgram_tx.effective_max_frame);
    TEST_ASSERT_EQUAL_UINT16(512U, srv.dgram_tx.effective_max_frame);
    TEST_ASSERT_TRUE(cs.stream_cnt > 0U);
    TEST_ASSERT_EQUAL_UINT32(777U, cs.last_stream_v);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_send(&cli, 1U, 123, false, 500U, adp_on_cmd_done, &cs));
    for (int i = 0; i < 32 && !cs.cmd_done; ++i) {
        (void)odx_sock_wait_io(&udp_srv, &tcp_srv, false, 5U);
        (void)odx_link_poll(&srv, odx_sock_now_ms());
        (void)odx_sock_wait_io(&udp_cli, &tcp_cli, false, 5U);
        (void)odx_link_poll(&cli, odx_sock_now_ms());
    }
    TEST_ASSERT_TRUE(cs.cmd_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, cs.cmd_st);
    TEST_ASSERT_EQUAL_INT64(123, ss.cmd_arg);

    odx_sock_tcp_close(&tcp_cli);
    odx_status_t dis_st = ODX_OK;
    for (int i = 0; i < 16 && !srv.circuit_tripped; ++i) {
        (void)odx_sock_wait_io(NULL, &tcp_srv, false, 5U);
        dis_st = odx_link_poll(&srv, odx_sock_now_ms());
    }
    TEST_ASSERT_TRUE(srv.circuit_tripped);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, dis_st);

    odx_sock_tcp_close(&tcp_srv);
    odx_sock_udp_close(&udp_cli);
    odx_sock_udp_close(&udp_srv);
    odx_sock_tcp_listener_close(&lst);
    odx_sock_runtime_shutdown();
}

static void test_serial_transport_poll_and_disconnect(void) {
    odx_serial_port_t pa, pb;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_serial_open_pair(&pa, &pb));

    odx_transport_t tr = odx_serial_transport();
    TEST_ASSERT_NOT_NULL(tr.poll);

    static uint8_t s_dtx[1024], c_dtx[1024];
    static uint8_t s_prx[2048], s_ptx[1024];
    static uint8_t c_prx[2048], c_ptx[1024];
    static odx_link_entry_t s_ent[8], c_ent[8];
    static odx_link_t a, b;

    adp_state_t sa, sb;
    memset(&sa, 0, sizeof(sa));
    memset(&sb, 0, sizeof(sb));
    odx_link_callbacks_t bcbs = {NULL, NULL, adp_on_stream, NULL, NULL, NULL, NULL};

    odx_link_cfg_t ac, bc;
    odx_link_cfg_init(&ac, 1U, 0xA1A1A1A1U);
    ac.transport = &tr;
    ac.transport_ctx = &pa;
    ac.dgram_tx_buf = s_dtx;
    ac.dgram_tx_buf_cap = sizeof(s_dtx);
    ac.pipe_rx_buf = s_prx;
    ac.pipe_rx_buf_cap = sizeof(s_prx);
    ac.pipe_tx_buf = s_ptx;
    ac.pipe_tx_buf_cap = sizeof(s_ptx);
    ac.entries = s_ent;
    ac.entries_cap = 8U;
    ac.expected_node_id = 2U;
    ac.pipe_max_frame = 512U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&a, &ac));

    odx_link_cfg_init(&bc, 2U, 0xB2B2B2B2U);
    bc.transport = &tr;
    bc.transport_ctx = &pb;
    bc.dgram_tx_buf = c_dtx;
    bc.dgram_tx_buf_cap = sizeof(c_dtx);
    bc.pipe_rx_buf = c_prx;
    bc.pipe_rx_buf_cap = sizeof(c_prx);
    bc.pipe_tx_buf = c_ptx;
    bc.pipe_tx_buf_cap = sizeof(c_ptx);
    bc.entries = c_ent;
    bc.entries_cap = 8U;
    bc.callbacks = &bcbs;
    bc.app_ctx = &sb;
    bc.expected_node_id = 1U;
    bc.pipe_max_frame = 1024U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&b, &bc));

    uint32_t u_val = 456U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&a, 1U, "cmd", adp_srv_cmd, &sa, ODX_RW));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_u32(&a, 2U, "st", &u_val, 1U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_connect_async(&b, 500U, adp_on_hello, &sb));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_send(&b, 1U, 789, false, 500U, adp_on_cmd_done, &sb));

    for (int i = 0; i < 64 && (!sb.hello_done || !sb.cmd_done || sb.stream_cnt == 0U); ++i) {
        (void)odx_serial_wait_io(&pa, false, 5U);
        (void)odx_link_poll(&a, odx_serial_now_ms());
        (void)odx_serial_wait_io(&pb, false, 5U);
        (void)odx_link_poll(&b, odx_serial_now_ms());
    }
    TEST_ASSERT_TRUE(sb.hello_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, sb.hello_st);
    TEST_ASSERT_EQUAL_UINT16(512U, b.negotiated_pipe_mtu);
    TEST_ASSERT_TRUE(sb.cmd_done);
    TEST_ASSERT_EQUAL_INT64(789, sa.cmd_arg);
    TEST_ASSERT_TRUE(sb.stream_cnt > 0U);
    TEST_ASSERT_EQUAL_UINT32(456U, sb.last_stream_v);

    odx_serial_close(&pb);
    odx_status_t ser_dis = ODX_OK;
    for (int i = 0; i < 16 && !a.circuit_tripped; ++i) {
        (void)odx_serial_wait_io(&pa, false, 10U);
        ser_dis = odx_link_poll(&a, odx_serial_now_ms());
    }
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, ser_dis);
    TEST_ASSERT_TRUE(a.circuit_tripped);
    odx_serial_close(&pa);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_socket_transport_poll_and_disconnect);
    RUN_TEST(test_serial_transport_poll_and_disconnect);
    return UNITY_END();
}
