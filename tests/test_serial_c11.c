/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_serial.h"
#include "unity.h"

#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static void test_serial_arg_guards_and_bad_device(void) {
    odx_serial_port_t a;
    odx_serial_port_t b;
    memset(&a, 0, sizeof(a));
    memset(&b, 0, sizeof(b));

    TEST_ASSERT_FALSE(odx_serial_is_open(NULL));
    TEST_ASSERT_FALSE(odx_serial_is_open(&a));

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_serial_open_pair(NULL, &b));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_serial_open_pair(&a, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_serial_open_pair(&a, &a));

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_serial_open(NULL, "COM254", 115200U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_serial_open(&a, NULL, 115200U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_serial_open(&a, "", 115200U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_serial_open(&a, "COM254", 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_serial_open(&a, "COM254", 115200U));
    TEST_ASSERT_FALSE(odx_serial_is_open(&a));

    uint8_t buf[16];
    size_t got = 99U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_serial_read(NULL, buf, sizeof(buf), &got));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_serial_read(&a, NULL, sizeof(buf), &got));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_serial_read(&a, buf, 0U, &got));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_serial_read(&a, buf, sizeof(buf), NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_serial_read(&a, buf, sizeof(buf), &got));
    TEST_ASSERT_EQUAL_UINT(0U, got);

    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_INVALID_ARG, odx_serial_write(NULL, buf, 4U));
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_INVALID_ARG, odx_serial_write(&a, NULL, 4U));
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_IO, odx_serial_write(&a, buf, 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_serial_wait_io(NULL, false, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_serial_wait_io(&a, false, 0U));
    odx_serial_close(NULL);
    odx_serial_close(&a);
}

static void test_serial_clock_boot_id_and_io_contract(void) {
    uint32_t t1 = odx_serial_now_ms();
    uint32_t t2 = odx_serial_now_ms();
    TEST_ASSERT_TRUE((uint32_t)(t2 - t1) < 60000U);

    uint32_t b1 = odx_serial_generate_boot_id();
    uint32_t b2 = odx_serial_generate_boot_id();
    TEST_ASSERT_NOT_EQUAL_UINT32(0U, b1);
    TEST_ASSERT_NOT_EQUAL_UINT32(0U, b2);
    TEST_ASSERT_NOT_EQUAL_UINT32(b1, b2);

    odx_pipe_io_t io = odx_serial_pipe_io();
    TEST_ASSERT_NOT_NULL(io.send_bytes);
    TEST_ASSERT_NOT_NULL(io.get_tick_ms);
    uint32_t t3 = io.get_tick_ms(NULL);
    TEST_ASSERT_TRUE((uint32_t)(t3 - t1) < 60000U);
}

static void test_serial_pair_rw_wait_and_eof(void) {
    odx_serial_port_t a;
    odx_serial_port_t b;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_serial_open_pair(&a, &b));
    TEST_ASSERT_TRUE(odx_serial_is_open(&a));
    TEST_ASSERT_TRUE(odx_serial_is_open(&b));

    uint8_t rx[1024];
    size_t got = 99U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_serial_read(&b, rx, sizeof(rx), &got));
    TEST_ASSERT_EQUAL_UINT(0U, got);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_serial_wait_io(&b, false, 5U));

    const uint8_t msg_ab[] = "ordatrix-serial-ab";
    const uint8_t msg_ba[] = "ordatrix-serial-ba";
    odx_pipe_io_t io = odx_serial_pipe_io();
    TEST_ASSERT_EQUAL_INT32(0, io.send_bytes(&a, msg_ab, 0U));
    TEST_ASSERT_EQUAL_INT32((int32_t)sizeof(msg_ab), io.send_bytes(&a, msg_ab, sizeof(msg_ab)));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_serial_wait_io(&b, false, 50U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_serial_read(&b, rx, sizeof(rx), &got));
    TEST_ASSERT_EQUAL_UINT(sizeof(msg_ab), got);
    TEST_ASSERT_EQUAL_MEMORY(msg_ab, rx, sizeof(msg_ab));

    TEST_ASSERT_EQUAL_INT32((int32_t)sizeof(msg_ba), io.send_bytes(&b, msg_ba, sizeof(msg_ba)));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_serial_read(&a, rx, sizeof(rx), &got));
    TEST_ASSERT_EQUAL_UINT(sizeof(msg_ba), got);
    TEST_ASSERT_EQUAL_MEMORY(msg_ba, rx, sizeof(msg_ba));

    /* Multi-kilobyte burst */
    uint8_t big[4096];
    for (size_t i = 0U; i < sizeof(big); ++i) {
        big[i] = (uint8_t)((i * 13U + 5U) & 0xFFU);
    }
    int32_t sent = odx_serial_write(&a, big, (uint16_t)sizeof(big));
    TEST_ASSERT_EQUAL_INT32((int32_t)sizeof(big), sent);
    size_t total = 0U;
    uint8_t big_rx[4096];
    while (total < sizeof(big_rx)) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_serial_read(&b, big_rx + total, sizeof(big_rx) - total, &got));
        if (got == 0U) { break; }
        total += got;
    }
    TEST_ASSERT_EQUAL_UINT(sizeof(big), total);
    TEST_ASSERT_EQUAL_MEMORY(big, big_rx, sizeof(big));

    /* Peer close propagates EOF/IO error */
    odx_serial_close(&a);
    TEST_ASSERT_FALSE(odx_serial_is_open(&a));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_serial_read(&b, rx, sizeof(rx), &got));
    TEST_ASSERT_LESS_THAN_INT32(0, odx_serial_write(&b, msg_ba, sizeof(msg_ba)));
    odx_serial_close(&b);
    TEST_ASSERT_FALSE(odx_serial_is_open(&b));
}

static void test_serial_bare_com_bounds_and_invalid_fd(void) {
    odx_serial_port_t a;
    memset(&a, 0, sizeof(a));

    /* Short / non-digit COM names must never read out of bounds (verified under ASan) */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_serial_open(&a, "a", 115200U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_serial_open(&a, "co", 115200U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_serial_open(&a, "COM", 115200U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_serial_open(&a, "COM1x", 115200U));

    odx_serial_port_t neg = {(intptr_t)-1, (intptr_t)-1, true, false};
    TEST_ASSERT_FALSE(odx_serial_is_open(&neg));
#ifdef _WIN32
    odx_serial_port_t z = {0, 0, true, false};
    uint8_t b4[4] = {1U, 2U, 3U, 4U};
    TEST_ASSERT_FALSE(odx_serial_is_open(&z));
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_IO, odx_serial_write(&z, b4, 4U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_serial_wait_io(&z, false, 0U));
#endif
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_serial_arg_guards_and_bad_device);
    RUN_TEST(test_serial_clock_boot_id_and_io_contract);
    RUN_TEST(test_serial_pair_rw_wait_and_eof);
    RUN_TEST(test_serial_bare_com_bounds_and_invalid_fd);
    return UNITY_END();
}
