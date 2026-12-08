/* SPDX-License-Identifier: Apache-2.0 */
#include "mock_io.h"
#include "ordatrix/odx_crc.h"
#ifdef ODX_TEST_HAS_ARM_ACLE
#include "ordatrix/odx_crc_arm_acle.h"
#endif
#ifdef ODX_TEST_HAS_STM32
#include "ordatrix/odx_crc_stm32.h"
#endif
#include "ordatrix/ordatrix.h"
#include "unity.h"

#include <stdalign.h>
#include <string.h>

void setUp(void) {}
void tearDown(void) {
#ifdef ODX_TEST_HAS_STM32
    odx_crc32c_stm32_bind_default(NULL);
#endif
}

static void fill_pattern(uint8_t *buf, size_t len, uint32_t seed) {
    uint32_t x = seed;
    for (size_t i = 0U; i < len; ++i) {
        x = x * 1664525U + 1013904223U;
        buf[i] = (uint8_t)(x >> 24U);
    }
}

static void test_crc32c_nibble_vectors_and_branches(void) {
    static const char kVec[] = "123456789";
    TEST_ASSERT_EQUAL_HEX32(0xE3069283U, odx_crc32c_nibble(kVec, 9U));
    TEST_ASSERT_EQUAL_HEX32(0U, odx_crc32c_nibble(NULL, 0U));

    uint32_t c0 = odx_crc32c_init();
    TEST_ASSERT_EQUAL_HEX32(c0, odx_crc32c_nibble_update(c0, NULL, 5U));
    TEST_ASSERT_EQUAL_HEX32(c0, odx_crc32c_nibble_update(c0, kVec, 0U));

    uint32_t inc = odx_crc32c_nibble_update(c0, kVec, 4U);
    inc = odx_crc32c_nibble_update(inc, kVec + 4U, 5U);
    TEST_ASSERT_EQUAL_HEX32(0xE3069283U, odx_crc32c_finalize(inc));

    static uint8_t buf[1500];
    fill_pattern(buf, sizeof(buf), 0x12345678U);
    const size_t lens[] = {0U, 1U, 2U, 3U, 4U, 7U, 15U, 16U, 63U, 64U, 255U, 1500U};
    for (size_t i = 0U; i < sizeof(lens) / sizeof(lens[0]); ++i) {
        size_t n = lens[i];
        TEST_ASSERT_EQUAL_HEX32(odx_crc32c(buf, n), odx_crc32c_nibble(buf, n));
    }
}

#ifdef ODX_TEST_HAS_ARM_ACLE
static void test_crc32c_arm_acle_offsets_and_tails(void) {
    bool avail = odx_crc32c_arm_acle_hw_available();
    TEST_ASSERT_TRUE(avail || !avail);

    static const char kVec[] = "123456789";
    TEST_ASSERT_EQUAL_HEX32(0xE3069283U, odx_crc32c_arm_acle(kVec, 9U));
    TEST_ASSERT_EQUAL_HEX32(0xE3069283U, odx_arm_acle_crc(ODX_CRC32C, kVec, 9U));
    TEST_ASSERT_EQUAL_HEX32(0xD8U, odx_arm_acle_crc(ODX_CRC8_FAST, kVec, 9U));
    TEST_ASSERT_EQUAL_HEX32(0x4E4CU, odx_arm_acle_crc(ODX_CRC16_K4, kVec, 9U));
    TEST_ASSERT_EQUAL_HEX32(0xEEB754CCU, odx_arm_acle_crc(ODX_CRC32_K6, kVec, 9U));
    TEST_ASSERT_EQUAL_HEX32(0U, odx_crc32c_arm_acle(NULL, 0U));
    uint32_t c0 = odx_crc32c_init();
    TEST_ASSERT_EQUAL_HEX32(c0, odx_crc32c_arm_acle_update(c0, NULL, 4U));
    TEST_ASSERT_EQUAL_HEX32(c0, odx_crc32c_arm_acle_update(c0, kVec, 0U));

    alignas(16) uint8_t buf[80];
    fill_pattern(buf, sizeof(buf), 0xA5A55A5AU);
    for (size_t off = 0U; off < 16U; ++off) {
        for (size_t len = 0U; len <= 40U; ++len) {
            TEST_ASSERT_EQUAL_HEX32(odx_crc32c(buf + off, len), odx_crc32c_arm_acle(buf + off, len));
            TEST_ASSERT_EQUAL_HEX32(odx_crc_compute(ODX_CRC32_K6, buf + off, len),
                                    odx_arm_acle_crc(ODX_CRC32_K6, buf + off, len));
        }
    }

    uint32_t u = odx_crc32c_init();
    u = odx_crc32c_arm_acle_update(u, buf + 1U, 11U);
    u = odx_crc32c_arm_acle_update(u, buf + 12U, 19U);
    TEST_ASSERT_EQUAL_HEX32(odx_crc32c(buf + 1U, 30U), odx_crc32c_finalize(u));
}
#endif

#ifdef ODX_TEST_HAS_STM32
typedef struct {
    odx_stm32_crc_ctx_t *ctx;
    bool fired;
    uint32_t isr_crc;
    uint32_t fallbacks_at_isr;
} stm32_isr_obs_t;

static void on_sim_isr_preempt(void *user_ctx, uint32_t word_idx) {
    stm32_isr_obs_t *obs = (stm32_isr_obs_t *)user_ctx;
    if ((word_idx == 2U) && !obs->fired) {
        obs->fired = true;
        uint32_t c = odx_crc32c_init();
        c = odx_stm32_crc_update(obs->ctx, ODX_CRC32_K6, c, "ISR_PREEMPT!", 12U);
        obs->isr_crc = odx_crc32_k6_finalize(c);
        obs->fallbacks_at_isr = obs->ctx->sw_fallbacks;
    }
}

static bool always_fail_try_lock(void *user_ctx) {
    (void)user_ctx;
    return false;
}

static void noop_unlock(void *user_ctx) { (void)user_ctx; }

static void test_crc32c_stm32_rtl_and_isr_preemption(void) {
    TEST_ASSERT_EQUAL_UINT(24U, sizeof(odx_stm32_crc_regs_t));
    TEST_ASSERT_EQUAL_HEX32(0xE3069283U, odx_crc32c_stm32("123456789", 9U));
    TEST_ASSERT_EQUAL_HEX32(0xD8U, odx_stm32_crc(ODX_CRC8_FAST, "123456789", 9U));
    TEST_ASSERT_EQUAL_HEX32(0x4E4CU, odx_stm32_crc(ODX_CRC16_K4, "123456789", 9U));
    TEST_ASSERT_EQUAL_HEX32(0xEEB754CCU, odx_stm32_crc(ODX_CRC32_K6, "123456789", 9U));
    TEST_ASSERT_EQUAL_HEX32(0U, odx_crc32c_stm32(NULL, 0U));

    uint32_t init_crc = odx_crc32c_init();
    TEST_ASSERT_EQUAL_HEX32(init_crc, odx_crc32c_stm32_update(NULL, init_crc, NULL, 4U));
    TEST_ASSERT_EQUAL_HEX32(0xE3069283U, odx_crc32c_finalize(odx_crc32c_stm32_update(NULL, init_crc, "123456789", 9U)));

    odx_stm32_crc_ctx_t ctx;
    odx_stm32_crc_init(&ctx, NULL);
    odx_crc32c_stm32_bind_default(&ctx);
    TEST_ASSERT_EQUAL_PTR(&ctx, odx_crc32c_stm32_get_default());

    static uint8_t big[2064];
    fill_pattern(big, sizeof(big), 0xCAFEBABEU);
    const odx_crc_profile_t profs[4] = {ODX_CRC8_FAST, ODX_CRC16_K4, ODX_CRC32C, ODX_CRC32_K6};
    const size_t lens[] = {0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U, 9U, 15U, 63U, 64U, 257U, 2048U};
    for (size_t p = 0U; p < 4U; ++p) {
        for (size_t off = 0U; off < 4U; ++off) {
            for (size_t i = 0U; i < sizeof(lens) / sizeof(lens[0]); ++i) {
                size_t n = lens[i];
                TEST_ASSERT_EQUAL_HEX32(odx_crc_compute(profs[p], big + off, n), odx_stm32_crc(profs[p], big + off, n));
            }
        }
    }

    uint32_t s = odx_crc32c_stm32_update(&ctx, init_crc, big, 7U);
    s = odx_crc32c_stm32_update(&ctx, s, big + 7U, 100U);
    s = odx_crc32c_stm32_update(&ctx, s, big + 107U, 3U);
    TEST_ASSERT_EQUAL_HEX32(odx_crc32c(big, 110U), odx_crc32c_finalize(s));
    TEST_ASSERT_TRUE(ctx.hw_calls > 0U);

    /* ISR preemption while HW CRC engine is mid-calculation */
    stm32_isr_obs_t obs = {&ctx, false, 0U, 0U};
    ctx.sim_hook = on_sim_isr_preempt;
    ctx.user_ctx = &obs;
    ctx.unlock = noop_unlock;
    uint32_t outer = odx_stm32_crc_update(&ctx, ODX_CRC32C, init_crc, big, 259U);
    TEST_ASSERT_TRUE(obs.fired);
    TEST_ASSERT_EQUAL_HEX32(odx_crc32_k6("ISR_PREEMPT!", 12U), obs.isr_crc);
    TEST_ASSERT_EQUAL_UINT32(1U, obs.fallbacks_at_isr);
    TEST_ASSERT_EQUAL_HEX32(odx_crc32c(big, 259U), odx_crc32c_finalize(outer));
    TEST_ASSERT_EQUAL_UINT32(0U, ctx.busy);

    /* try_lock failure cleanly falls back to software */
    ctx.sim_hook = NULL;
    ctx.try_lock = always_fail_try_lock;
    uint32_t hw_before = ctx.hw_calls;
    uint32_t fb_crc = odx_stm32_crc(ODX_CRC16_K4, big, 64U);
    TEST_ASSERT_EQUAL_HEX32((uint32_t)odx_crc16_k4(big, 64U), fb_crc);
    TEST_ASSERT_EQUAL_UINT32(hw_before, ctx.hw_calls);
    TEST_ASSERT_EQUAL_UINT32(2U, ctx.sw_fallbacks);
    TEST_ASSERT_EQUAL_UINT32(0U, ctx.busy);
}
#endif

typedef struct {
    bool got_stream;
    float stream_val;
} e2e_crc_obs_t;

static void on_e2e_stream(void *ctx, uint16_t id, uint32_t tick_ms, const odx_link_val_t *v) {
    (void)tick_ms;
    e2e_crc_obs_t *o = (e2e_crc_obs_t *)ctx;
    if ((id == 2U) && (v != NULL) && (v->type == (uint8_t)ODX_VAL_F32)) {
        o->got_stream = true;
        o->stream_val = v->v.f32;
    }
}

static uint32_t e2e_nibble_hook(odx_crc_profile_t profile, const void *data, size_t len) {
    if (profile == ODX_CRC32C) { return odx_crc32c_nibble(data, len); }
    return odx_crc_compute(profile, data, len);
}

static void test_crc_adapters_with_odx_link_e2e(void) {
#ifdef ODX_TEST_HAS_STM32
    odx_stm32_crc_ctx_t stm_ctx;
    odx_stm32_crc_init(&stm_ctx, NULL);
    odx_crc32c_stm32_bind_default(&stm_ctx);
#endif

    odx_crc_fn_t fns[3];
    size_t fn_count = 0U;
    fns[fn_count++] = e2e_nibble_hook;
#ifdef ODX_TEST_HAS_ARM_ACLE
    fns[fn_count++] = odx_arm_acle_crc;
#endif
#ifdef ODX_TEST_HAS_STM32
    fns[fn_count++] = odx_stm32_crc;
#endif

    const odx_crc_profile_t profs[4] = {ODX_CRC8_FAST, ODX_CRC16_K4, ODX_CRC32C, ODX_CRC32_K6};
    static uint8_t n_dtx[256], n_rx[512], n_tx[512], h_rx[512], h_tx[512];
    odx_link_entry_t n_ent[2];

    for (size_t i = 0U; i < fn_count; ++i) {
        for (size_t p = 0U; p < 4U; ++p) {
            odx_mock_bus_t bus;
            odx_mock_bus_init(&bus, false);
            bus.pipe_io_a.crc = fns[i];
            bus.pipe_io_b.crc = fns[i];

            e2e_crc_obs_t obs = {false, 0.0F};
            odx_link_callbacks_t hcbs;
            memset(&hcbs, 0, sizeof(hcbs));
            hcbs.on_stream = on_e2e_stream;

            odx_link_cfg_t nc, hc;
            odx_link_cfg_init(&nc, 1U, 0x9100U + (uint32_t)(i * 4U + p));
            nc.pipe_io = &bus.pipe_io_a;
            nc.pipe_io_ctx = &bus.ctx_a;
            nc.dgram_tx_buf = n_dtx;
            nc.dgram_tx_buf_cap = (uint16_t)sizeof(n_dtx);
            nc.pipe_rx_buf = n_rx;
            nc.pipe_rx_buf_cap = sizeof(n_rx);
            nc.pipe_tx_buf = n_tx;
            nc.pipe_tx_buf_cap = sizeof(n_tx);
            nc.pipe_max_frame = 128U;
            nc.crc_profile = profs[p];
            nc.entries = n_ent;
            nc.entries_cap = 2U;

            odx_link_cfg_init(&hc, 2U, 0x9200U + (uint32_t)(i * 4U + p));
            hc.pipe_io = &bus.pipe_io_b;
            hc.pipe_io_ctx = &bus.ctx_b;
            hc.pipe_rx_buf = h_rx;
            hc.pipe_rx_buf_cap = sizeof(h_rx);
            hc.pipe_tx_buf = h_tx;
            hc.pipe_tx_buf_cap = sizeof(h_tx);
            hc.pipe_max_frame = 128U;
            hc.crc_profile = profs[p];
            hc.callbacks = &hcbs;
            hc.app_ctx = &obs;
            hc.expected_node_id = 1U;

            odx_link_t node, host;
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&node, &nc));
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&host, &hc));
            float sample = 12.25F;
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_bind_f32(&node, 2U, "s", &sample, 0U));
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_f32(&node, 2U, 77.5F, 10U));
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_stream_flush(&node));

            uint8_t wire[256];
            size_t n = odx_mock_pipe_pop(&bus.pipe_a_to_b, wire, sizeof(wire));
            TEST_ASSERT_TRUE(n > 0U);
            TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_feed_bytes(&host, wire, n));
            TEST_ASSERT_TRUE(obs.got_stream);
            TEST_ASSERT_FLOAT_WITHIN(1e-3F, 77.5F, obs.stream_val);
        }
    }
#ifdef ODX_TEST_HAS_STM32
    TEST_ASSERT_TRUE(stm_ctx.hw_calls > 0U);
#endif
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_crc32c_nibble_vectors_and_branches);
#ifdef ODX_TEST_HAS_ARM_ACLE
    RUN_TEST(test_crc32c_arm_acle_offsets_and_tails);
#endif
#ifdef ODX_TEST_HAS_STM32
    RUN_TEST(test_crc32c_stm32_rtl_and_isr_preemption);
#endif
    RUN_TEST(test_crc_adapters_with_odx_link_e2e);
    return UNITY_END();
}
