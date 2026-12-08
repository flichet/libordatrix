/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_socket.h"
#include "unity.h"

#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static void test_guards_and_clock(void) {
    uint32_t b1 = odx_sock_generate_boot_id();
    uint32_t b2 = odx_sock_generate_boot_id();
    uint32_t t0 = odx_sock_now_ms();
    uint32_t t1 = odx_sock_now_ms();

    TEST_ASSERT_NOT_EQUAL(0U, b1);
    TEST_ASSERT_NOT_EQUAL(0U, b2);
    TEST_ASSERT_TRUE((int32_t)(t1 - t0) >= 0);

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_sock_udp_open(NULL, "127.0.0.1", 0U));
    TEST_ASSERT_EQUAL_UINT16(0U, odx_sock_udp_local_port(NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_sock_udp_set_peer(NULL, "127.0.0.1", 1234U));
    TEST_ASSERT_TRUE(odx_sock_udp_send(NULL, (const uint8_t *)"x", 1U) < 0);
    {
        uint8_t buf[8] = {0};
        uint16_t out_len = 0U;
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_sock_udp_recv(NULL, buf, (uint16_t)sizeof(buf), &out_len));
    }

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_sock_tcp_listen(NULL, "127.0.0.1", 0U, 4));
    TEST_ASSERT_EQUAL_UINT16(0U, odx_sock_tcp_listener_port(NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_sock_tcp_listener_wait(NULL, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_sock_tcp_accept(NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_sock_tcp_connect(NULL, "127.0.0.1", 1234U, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_sock_tcp_poll_connect(NULL, 0U));
    TEST_ASSERT_TRUE(odx_sock_tcp_send(NULL, (const uint8_t *)"x", 1U) < 0);
    {
        uint8_t buf[8] = {0};
        size_t out_len = 0U;
        TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_sock_tcp_recv(NULL, buf, sizeof(buf), &out_len));
    }
    TEST_ASSERT_FALSE(odx_sock_tcp_is_connected(NULL));
    TEST_ASSERT_EQUAL_STRING("", odx_sock_tcp_peer_ip(NULL));

    odx_sock_udp_close(NULL);
    odx_sock_tcp_close(NULL);
    odx_sock_tcp_listener_close(NULL);
}

static void test_udp_loopback(void) {
    odx_sock_udp_t a;
    odx_sock_udp_t b;
    (void)memset(&a, 0, sizeof(a));
    (void)memset(&b, 0, sizeof(b));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_udp_open(&a, "127.0.0.1", 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_udp_open(&b, "127.0.0.1", 0U));
    TEST_ASSERT_TRUE(a.is_open && b.is_open);

    uint16_t port_a = odx_sock_udp_local_port(&a);
    uint16_t port_b = odx_sock_udp_local_port(&b);
    TEST_ASSERT_NOT_EQUAL(0U, port_a);
    TEST_ASSERT_NOT_EQUAL(0U, port_b);

    uint8_t rx[64] = {0};
    uint16_t rx_len = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INCOMPLETE, odx_sock_udp_recv(&b, rx, (uint16_t)sizeof(rx), &rx_len));

    odx_dgram_io_t dio = odx_sock_dgram_io();
    TEST_ASSERT_NOT_NULL(dio.send_dgram);
    TEST_ASSERT_NOT_NULL(dio.get_tick_ms);
    TEST_ASSERT_TRUE(dio.send_dgram(&a, (const uint8_t *)"x", 1U) < 0); /* no peer yet */

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_sock_udp_set_peer(&a, "invalid.ip", port_b));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_udp_set_peer(&a, "127.0.0.1", port_b));
    TEST_ASSERT_TRUE(a.has_peer);

    const uint8_t payload[] = {'p', 'i', 'n', 'g', '-', 'c', '1', '1'};
    int32_t sent = dio.send_dgram(&a, payload, (uint16_t)sizeof(payload));
    TEST_ASSERT_EQUAL_INT32((int32_t)sizeof(payload), sent);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_wait_readable(&b, NULL, 1000U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_udp_recv(&b, rx, (uint16_t)sizeof(rx), &rx_len));
    TEST_ASSERT_EQUAL_UINT16((uint16_t)sizeof(payload), rx_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(payload, rx, sizeof(payload));

    /* Reply from B back to A over configured UDP peer */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_udp_set_peer(&b, "127.0.0.1", port_a));
    const uint8_t pong[] = {'p', 'o', 'n', 'g'};
    TEST_ASSERT_EQUAL_INT32((int32_t)sizeof(pong), odx_sock_udp_send(&b, pong, (uint16_t)sizeof(pong)));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_wait_io(&a, NULL, false, 1000U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_udp_recv(&a, rx, (uint16_t)sizeof(rx), &rx_len));
    TEST_ASSERT_EQUAL_UINT16((uint16_t)sizeof(pong), rx_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(pong, rx, sizeof(pong));

    odx_sock_udp_close(&a);
    odx_sock_udp_close(&b);
    TEST_ASSERT_TRUE(!a.is_open && !b.is_open);
}

static void test_tcp_loopback(void) {
    odx_sock_tcp_listener_t lst;
    odx_sock_tcp_t srv;
    odx_sock_tcp_t cli;
    (void)memset(&lst, 0, sizeof(lst));
    (void)memset(&srv, 0, sizeof(srv));
    (void)memset(&cli, 0, sizeof(cli));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_tcp_listen(&lst, "127.0.0.1", 0U, 4));
    uint16_t port = odx_sock_tcp_listener_port(&lst);
    TEST_ASSERT_NOT_EQUAL(0U, port);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_TIMEOUT, odx_sock_tcp_listener_wait(&lst, 5U));

    odx_status_t rc = odx_sock_tcp_connect(&cli, "127.0.0.1", port, 1000U);
    if (rc == ODX_ERR_INCOMPLETE) { rc = odx_sock_tcp_poll_connect(&cli, 1000U); }
    TEST_ASSERT_EQUAL_INT32(ODX_OK, rc);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_tcp_listener_wait(&lst, 1000U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_tcp_accept(&lst, &srv));
    TEST_ASSERT_TRUE(odx_sock_tcp_is_connected(&cli));
    TEST_ASSERT_TRUE(odx_sock_tcp_is_connected(&srv));
    TEST_ASSERT_NOT_NULL(odx_sock_tcp_peer_ip(&srv));
    TEST_ASSERT_EQUAL_STRING("127.0.0.1", odx_sock_tcp_peer_ip(&srv));

    uint8_t rx[64] = {0};
    size_t got = 99U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_tcp_recv(&srv, rx, sizeof(rx), &got));
    TEST_ASSERT_EQUAL_UINT32(0U, (uint32_t)got);

    odx_pipe_io_t pio = odx_sock_pipe_io();
    TEST_ASSERT_NOT_NULL(pio.send_bytes);
    TEST_ASSERT_NOT_NULL(pio.get_tick_ms);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_wait_io(NULL, &cli, true, 1000U));
    const uint8_t msg[] = {'o', 'r', 'd', 'a', 't', 'r', 'i', 'x', '-', 't', 'c', 'p'};
    size_t total_sent = 0U;
    while (total_sent < sizeof(msg)) {
        int32_t s = pio.send_bytes(&cli, msg + total_sent, (uint16_t)(sizeof(msg) - total_sent));
        TEST_ASSERT_TRUE(s >= 0);
        total_sent += (size_t)s;
    }

    size_t total_rx = 0U;
    while (total_rx < sizeof(msg)) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_wait_readable(NULL, &srv, 1000U));
        size_t chunk = 0U;
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_tcp_recv(&srv, rx + total_rx, sizeof(msg) - total_rx, &chunk));
        total_rx += chunk;
    }
    TEST_ASSERT_EQUAL_UINT8_ARRAY(msg, rx, sizeof(msg));

    /* Close client -> server observes clean EOF as ODX_ERR_IO */
    odx_sock_tcp_close(&cli);
    TEST_ASSERT_FALSE(odx_sock_tcp_is_connected(&cli));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_wait_readable(NULL, &srv, 1000U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_sock_tcp_recv(&srv, rx, sizeof(rx), &got));

    odx_sock_tcp_close(&srv);
    odx_sock_tcp_listener_close(&lst);
    TEST_ASSERT_TRUE(!srv.is_open && !lst.is_open);
}

int main(void) {
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_runtime_init());
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_sock_runtime_init());

    UNITY_BEGIN();
    RUN_TEST(test_guards_and_clock);
    RUN_TEST(test_udp_loopback);
    RUN_TEST(test_tcp_loopback);
    int res = UNITY_END();

    odx_sock_runtime_shutdown();
    odx_sock_runtime_shutdown();
    return res;
}
