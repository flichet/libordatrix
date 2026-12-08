/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <thread>
#include <vector>

#include "ordatrix/odx_stm32f7.hpp"
#include "ordatrix/odx_threadx.hpp"

namespace {

template <typename NodeA, typename NodeB> struct DualUartSim {
    UART_HandleTypeDef huart_a{};
    UART_HandleTypeDef huart_b{};
    DMA_HandleTypeDef hdma_rx_a{};
    DMA_HandleTypeDef hdma_rx_b{};
    GPIO_TypeDef gpio_a{};
    GPIO_TypeDef gpio_b{};
    NodeA *node_a = nullptr;
    NodeB *node_b = nullptr;
    uint32_t tc_fired_a = 0U;
    uint32_t tc_fired_b = 0U;

    void pump(uint32_t now_ms) {
        if (huart_a.mock_tx_dma_active || huart_a.mock_tx_it_active) {
            const uint16_t sz = huart_a.TxXferSize;
            if ((node_b != nullptr) && (huart_b.pRxBuffPtr != nullptr) && (sz <= huart_b.RxXferSize)) {
                std::memcpy(huart_b.pRxBuffPtr, huart_a.pTxBuffPtr, sz);
                huart_a.mock_tx_dma_active = false;
                huart_a.mock_tx_it_active = false;
                tc_fired_a++;
                node_a->on_hal_tx_cplt();
                huart_b.RxState = HAL_UART_STATE_READY;
                node_b->on_hal_rx_event(sz);
            }
        }
        if (huart_b.mock_tx_dma_active || huart_b.mock_tx_it_active) {
            const uint16_t sz = huart_b.TxXferSize;
            if ((node_a != nullptr) && (huart_a.pRxBuffPtr != nullptr) && (sz <= huart_a.RxXferSize)) {
                std::memcpy(huart_a.pRxBuffPtr, huart_b.pTxBuffPtr, sz);
                huart_b.mock_tx_dma_active = false;
                huart_b.mock_tx_it_active = false;
                tc_fired_b++;
                node_b->on_hal_tx_cplt();
                huart_a.RxState = HAL_UART_STATE_READY;
                node_a->on_hal_rx_event(sz);
            }
        }
        if (node_a != nullptr) { (void)node_a->poll(now_ms); }
        if (node_b != nullptr) { (void)node_b->poll(now_ms); }
    }
};

} /* namespace */

TEST(Stm32f7Adapter, DcacheAlignmentDtcmBypassMpuAndHardwareCrc) {
    odx_stm32f7_mock_reset(true);

    void *dtcm_ptr = reinterpret_cast<void *>(static_cast<uintptr_t>(0x20000000U));
    void *dtcm_tail = reinterpret_cast<void *>(static_cast<uintptr_t>(0x2001FF00U));
    EXPECT_TRUE(odx_stm32f7_is_dtcm(dtcm_ptr, 64U));
    EXPECT_TRUE(odx_stm32f7_is_dtcm(dtcm_tail, 256U));
    EXPECT_FALSE(odx_stm32f7_is_dtcm(dtcm_tail, 257U));
    EXPECT_FALSE(odx_stm32f7_is_dtcm(reinterpret_cast<void *>(static_cast<uintptr_t>(0x20020000U)), 32U));

    odx_stm32f7_cache_stats_t cstats{};
    EXPECT_EQ(odx_stm32f7_dcache_clean_safe(dtcm_ptr, 64U, &cstats), ODX_OK);
    EXPECT_EQ(odx_stm32f7_dcache_invalidate_safe(dtcm_ptr, 64U, &cstats), ODX_OK);
    EXPECT_EQ(cstats.dtcm_bypasses, 2U);
    EXPECT_EQ(odx_stm32f7_mock_state()->clean_calls, 0U);
    EXPECT_EQ(odx_stm32f7_mock_state()->invalidate_calls, 0U);

    alignas(32) std::array<uint8_t, 96> sram_buf{};
    EXPECT_EQ(odx_stm32f7_dcache_invalidate_safe(sram_buf.data() + 1U, 32U, &cstats), ODX_ERR_INVALID_ARG);
    EXPECT_EQ(odx_stm32f7_dcache_invalidate_safe(sram_buf.data(), 31U, &cstats), ODX_ERR_INVALID_ARG);
    EXPECT_EQ(odx_stm32f7_dcache_invalidate_safe(sram_buf.data(), 64U, &cstats), ODX_OK);
    EXPECT_EQ(cstats.dcache_invalidates, 1U);

    EXPECT_EQ(odx_stm32f7_dcache_clean_safe(sram_buf.data() + 5U, 10U, &cstats), ODX_OK);
    EXPECT_EQ(odx_stm32f7_mock_state()->last_clean_addr, static_cast<const void *>(sram_buf.data()));
    EXPECT_EQ(odx_stm32f7_mock_state()->last_clean_size, 32);

    /* Disabled D-Cache becomes clean no-op */
    odx_stm32f7_mock_reset(false);
    EXPECT_EQ(odx_stm32f7_dcache_clean_safe(sram_buf.data(), 32U, &cstats), ODX_OK);
    EXPECT_EQ(odx_stm32f7_dcache_invalidate_safe(sram_buf.data(), 32U, &cstats), ODX_OK);
    EXPECT_EQ(odx_stm32f7_mock_state()->clean_calls, 0U);

    EXPECT_EQ(odx_stm32f7_mpu_config_noncacheable(0x20040000U, MPU_REGION_NUMBER2, MPU_REGION_SIZE_32KB, &cstats),
              ODX_OK);
    EXPECT_EQ(cstats.mpu_configs, 1U);
    EXPECT_EQ(odx_stm32f7_mock_state()->mpu_disable_calls, 1U);
    EXPECT_EQ(odx_stm32f7_mock_state()->mpu_enable_calls, 1U);
    EXPECT_EQ(odx_stm32f7_mock_state()->last_mpu_region.TypeExtField, MPU_TEX_LEVEL1);
    EXPECT_EQ(odx_stm32f7_mock_state()->last_mpu_region.IsCacheable, MPU_ACCESS_NOT_CACHEABLE);
    EXPECT_EQ(odx_stm32f7_mock_state()->last_mpu_region.IsBufferable, MPU_ACCESS_NOT_BUFFERABLE);
    EXPECT_EQ(odx_stm32f7_mock_state()->last_mpu_region.IsShareable, MPU_ACCESS_SHAREABLE);

    odx_stm32_crc_ctx_t crc_ctx{};
    odx_stm32f7_crc_init_default(&crc_ctx, nullptr);
    EXPECT_EQ(odx_crc32c_stm32_get_default(), &crc_ctx);
    const std::array<uint8_t, 4> d{0x11U, 0x22U, 0x33U, 0x44U};
    EXPECT_EQ(odx_stm32_crc(ODX_CRC32C, d.data(), d.size()), odx_crc32c(d.data(), d.size()));
    EXPECT_EQ(odx_stm32_crc_hw_calls(&crc_ctx), 1U);
    odx_crc32c_stm32_bind_default(nullptr);
}

TEST(Stm32f7Adapter, Rs485DmaGpioDeHardwareCrcErrorRecoveryAndThreadxWake) {
    odx_stm32f7_mock_reset(true);
    odx_tx_mock_reset();
    odx_stm32_crc_ctx_t crc_ctx{};
    odx_stm32f7_crc_init_default(&crc_ctx, nullptr);

    DualUartSim<odx::Stm32f7Rs485Node<>, odx::Stm32f7Rs485Node<>> sim;
    odx::Stm32f7Rs485Node<> master;
    odx::Stm32f7Rs485Node<> slave;
    sim.node_a = &master;
    sim.node_b = &slave;

    ASSERT_EQ(master.init({.huart = &sim.huart_a,
                           .xfer_mode = ODX_STM32F7_UART_MODE_DMA,
                           .de_port = &sim.gpio_a,
                           .de_pin = GPIO_PIN_1,
                           .mode = ODX_RS485_MODE_RS485_MASTER,
                           .node_id = 1U,
                           .boot_id = 11U,
                           .expected_node_id = 2U,
                           .peer_node_id = 2U,
                           .crc = &odx_stm32_crc}),
              odx::Status::Ok);
    ASSERT_EQ(slave.init({.huart = &sim.huart_b,
                          .xfer_mode = ODX_STM32F7_UART_MODE_DMA,
                          .de_port = &sim.gpio_b,
                          .de_pin = GPIO_PIN_2,
                          .mode = ODX_RS485_MODE_RS485_SLAVE,
                          .node_id = 2U,
                          .boot_id = 22U,
                          .crc = &odx_stm32_crc}),
              odx::Status::Ok);

    EXPECT_TRUE(sim.huart_a.mock_rx_dma_armed);
    EXPECT_TRUE(sim.huart_b.mock_rx_dma_armed);
    EXPECT_EQ(sim.gpio_a.ODR, 0U);
    EXPECT_EQ(sim.gpio_b.ODR, 0U);

    int32_t setpoint = 10;
    float crit = 0.0F;
    std::atomic<float> crit_rx{0.0F};
    ASSERT_EQ(slave.param(setpoint, "sp", {.min = 0, .max = 500, .sbo = true}), odx::Status::Ok);
    ASSERT_EQ(slave.stream(crit, "crit", {.qos = odx::Qos::Reliable}), odx::Status::Ok);
    ASSERT_EQ(master.stream_rx(crit_rx, "crit"), odx::Status::Ok);

    std::atomic<bool> set_done{false};
    ASSERT_EQ(master.param_set("sp", 250,
                               [&](const odx::CmdResult &r) {
                                   EXPECT_EQ(r.status, odx::Status::Ok);
                                   set_done.store(true, std::memory_order_release);
                               },
                               {.sbo = true}),
              odx::Status::Ok);
    ASSERT_EQ(slave.push("crit", 123.5F), odx::Status::Ok);

    for (uint32_t i = 0U; (i < 120U) && (!set_done.load() || (crit_rx.load() != 123.5F)); ++i) {
        odx_stm32f7_mock_set_tick(100U + i * 5U);
        sim.pump(100U + i * 5U);
    }
    uint32_t drain_ms = 1000U;
    for (int j = 0; (j < 20) && (sim.huart_a.mock_tx_dma_active || sim.huart_b.mock_tx_dma_active); ++j) {
        drain_ms += 5U;
        if (sim.huart_a.mock_tx_dma_active) {
            sim.huart_a.mock_tx_dma_active = false;
            master.on_hal_tx_cplt();
        }
        if (sim.huart_b.mock_tx_dma_active) {
            sim.huart_b.mock_tx_dma_active = false;
            slave.on_hal_tx_cplt();
        }
        (void)slave.poll(drain_ms);
    }
    EXPECT_TRUE(set_done.load());
    EXPECT_EQ(setpoint, 250);
    EXPECT_FLOAT_EQ(crit_rx.load(), 123.5F);
    EXPECT_GT(master.uart_stats().cache.dcache_cleans, 0U);
    EXPECT_GT(slave.uart_stats().cache.dcache_invalidates, 0U);
    EXPECT_GT(odx_stm32_crc_hw_calls(&crc_ctx), 0U);
    EXPECT_EQ(sim.gpio_a.ODR, 0U);
    EXPECT_EQ(sim.gpio_b.ODR, 0U);

    /* Verify HAL_UART_ErrorCallback clears stalled RX & re-arms DMA + triggers ThreadX runner wake. */
    odx::ThreadxRunner<2048U> runner;
    const uint32_t before_wakes = runner.raw()->wake_count;
    ASSERT_EQ(runner.start(slave, 9U, "f7_wake"), odx::Status::Ok);
    const uint32_t before_arms = odx_stm32f7_mock_state()->rx_dma_arm_calls;
    slave.on_hal_error();
    EXPECT_EQ(slave.uart_stats().uart_errors, 1U);
    EXPECT_GT(odx_stm32f7_mock_state()->rx_dma_arm_calls, before_arms);
    EXPECT_GT(runner.raw()->wake_count, before_wakes);
    runner.stop();
    odx_crc32c_stm32_bind_default(nullptr);
}

TEST(Stm32f7Adapter, Rs422InterruptModeHwDemAndCircularDmaWrap) {
    odx_stm32f7_mock_reset(true);

    DualUartSim<odx::Stm32f7Rs422Node<>, odx::Stm32f7Rs422Node<>> sim;
    odx::Stm32f7Rs422Node<> host;
    odx::Stm32f7Rs422Node<> mcu;
    sim.node_a = &host;
    sim.node_b = &mcu;

    ASSERT_EQ(host.init({.huart = &sim.huart_a,
                         .xfer_mode = ODX_STM32F7_UART_MODE_IT,
                         .de_mode = ODX_STM32F7_DE_HW_DEM,
                         .node_id = 10U,
                         .boot_id = 100U,
                         .expected_node_id = 20U,
                         .peer_node_id = 20U}),
              odx::Status::Ok);
    ASSERT_EQ(mcu.init({.huart = &sim.huart_b,
                        .xfer_mode = ODX_STM32F7_UART_MODE_IT,
                        .de_mode = ODX_STM32F7_DE_HW_DEM,
                        .node_id = 20U,
                        .boot_id = 200U,
                        .expected_node_id = 10U,
                        .peer_node_id = 10U}),
              odx::Status::Ok);
    ASSERT_EQ(mcu.enable_hw_dem(4U, 4U, UART_ADVFEATURE_DE_POLARITY_HIGH), odx::Status::Ok);
    EXPECT_EQ(sim.huart_b.mock_hw_dem_calls, 1U);
    EXPECT_TRUE(sim.huart_a.mock_rx_it_armed);
    EXPECT_TRUE(sim.huart_b.mock_rx_it_armed);

    float speed = 0.0F;
    std::atomic<float> speed_rx{0.0F};
    ASSERT_EQ(mcu.stream(speed, "speed", {.qos = odx::Qos::Reliable}), odx::Status::Ok);
    ASSERT_EQ(host.stream_rx(speed_rx, "speed"), odx::Status::Ok);
    ASSERT_EQ(mcu.push("speed", 48.25F), odx::Status::Ok);

    for (uint32_t i = 0U; (i < 120U) && (speed_rx.load() != 48.25F); ++i) {
        odx_stm32f7_mock_set_tick(500U + i * 5U);
        sim.pump(500U + i * 5U);
    }
    EXPECT_FLOAT_EQ(speed_rx.load(), 48.25F);
    EXPECT_EQ(mcu.uart_stats().cache.dcache_cleans, 0U);
    EXPECT_EQ(host.uart_stats().cache.dcache_invalidates, 0U);
    EXPECT_GT(odx_stm32f7_mock_state()->tx_it_calls, 0U);

    /* Exercise circular DMA mode poll and full-buffer wrap callback safely. */
    UART_HandleTypeDef huart_c{};
    DMA_HandleTypeDef hdma_c{};
    hdma_c.Init.Mode = DMA_CIRCULAR;
    huart_c.hdmarx = &hdma_c;
    odx::Stm32f7Rs485Node<> circ;
    ASSERT_EQ(circ.init({.huart = &huart_c, .xfer_mode = ODX_STM32F7_UART_MODE_DMA, .node_id = 30U, .boot_id = 300U}),
              odx::Status::Ok);
    EXPECT_TRUE(circ.uart()->rx_circular);
    hdma_c.mock_ndtr = static_cast<uint32_t>(circ.uart()->cfg.rx_buf_cap - 16U);
    EXPECT_EQ(circ.poll(), odx::Status::Ok);
    EXPECT_EQ(circ.node().port().raw()->dma_last_pos, 16U);
    circ.on_hal_rx_event(static_cast<uint16_t>(circ.uart()->cfg.rx_buf_cap));
    EXPECT_EQ(circ.node().port().raw()->dma_last_pos, 0U);
}

TEST(Stm32f7Adapter, NormalDmaHtIdleDeltaCircularErrorResetAndDeWatchdog) {
    odx_stm32f7_mock_reset(true);
    odx_stm32f7_mock_set_tick(100U);

    UART_HandleTypeDef huart{};
    GPIO_TypeDef gpio{};
    odx::Stm32f7Rs485Node<> node;
    ASSERT_EQ(node.init({.huart = &huart,
                         .xfer_mode = ODX_STM32F7_UART_MODE_DMA,
                         .de_mode = ODX_STM32F7_DE_GPIO,
                         .de_port = &gpio,
                         .de_pin = GPIO_PIN_4,
                         .mode = ODX_RS485_MODE_RS485_MASTER,
                         .node_id = 4U,
                         .boot_id = 40U}),
              odx::Status::Ok);
    ASSERT_TRUE(huart.mock_rx_dma_armed);
    ASSERT_EQ(huart.RxState, static_cast<uint32_t>(HAL_UART_STATE_BUSY_RX));

    /* HT at 20 bytes while BUSY_RX, then IDLE at 35 bytes when READY: delta must equal 15 (total 35). */
    node.on_hal_rx_event(20U);
    EXPECT_EQ(node.uart_stats().rx_bytes, 20U);
    EXPECT_EQ(node.uart()->rx_last_pos, 20U);

    huart.RxState = HAL_UART_STATE_READY;
    node.on_hal_rx_event(35U);
    EXPECT_EQ(node.uart_stats().rx_bytes, 35U);
    EXPECT_EQ(node.uart()->rx_last_pos, 0U);
    EXPECT_EQ(huart.RxState, static_cast<uint32_t>(HAL_UART_STATE_BUSY_RX));

    /* Prime clock at 100 ms, then trigger single RS-485 TX without TC ISR -> watchdog aborts & clears DE=0. */
    (void)node.poll(100U);
    ASSERT_EQ(node.connect_async(1000U, [](odx::Status, const odx::LinkHelloInfo &) {}), odx::Status::Ok);
    EXPECT_EQ(gpio.ODR, static_cast<uint32_t>(GPIO_PIN_4));
    EXPECT_TRUE(node.uart()->tx_busy);

    uint32_t later = 100U;
    for (int i = 0; (i < 4) && node.uart()->tx_busy; ++i) {
        later += 150U;
        odx_stm32f7_mock_set_tick(later);
        EXPECT_EQ(odx_rs485_poll(node.node().port().raw(), later), ODX_OK);
    }
    EXPECT_GE(node.node().port().raw()->stats.tx_tc_timeouts, 1U);
    EXPECT_EQ(gpio.ODR, 0U);
    EXPECT_FALSE(node.uart()->tx_busy);
    EXPECT_GE(odx_stm32f7_mock_state()->abort_tx_calls, 1U);
    node.deinit();

    /* Circular DMA error recovery must reset port->dma_last_pos to 0 before re-arm. */
    UART_HandleTypeDef huart_c{};
    DMA_HandleTypeDef hdma_c{};
    hdma_c.Init.Mode = DMA_CIRCULAR;
    huart_c.hdmarx = &hdma_c;
    odx::Stm32f7Rs485Node<> circ;
    ASSERT_EQ(circ.init({.huart = &huart_c, .xfer_mode = ODX_STM32F7_UART_MODE_DMA, .node_id = 5U, .boot_id = 50U}),
              odx::Status::Ok);
    hdma_c.mock_ndtr = static_cast<uint32_t>(circ.uart()->cfg.rx_buf_cap - 24U);
    EXPECT_EQ(circ.poll(), odx::Status::Ok);
    EXPECT_EQ(circ.node().port().raw()->dma_last_pos, 24U);
    circ.on_hal_error();
    EXPECT_EQ(circ.node().port().raw()->dma_last_pos, 0U);
    EXPECT_EQ(circ.uart()->rx_last_pos, 0U);
    circ.deinit();
}

TEST(Stm32f7Adapter, MpuRegionValidationAndErrorTxBusyDeRelease) {
    odx_stm32f7_mock_reset(true);

    /* Reject out-of-range region number (>=16), invalid sizes (<0x04 or >0x1F), and unaligned base_addr. */
    EXPECT_EQ(odx_stm32f7_mpu_config_noncacheable(0x20000000U, 16U, 0x0EU, nullptr), ODX_ERR_INVALID_ARG);
    EXPECT_EQ(odx_stm32f7_mpu_config_noncacheable(0x20000000U, 0U, 0x03U, nullptr), ODX_ERR_INVALID_ARG);
    EXPECT_EQ(odx_stm32f7_mpu_config_noncacheable(0x20000000U, 0U, 0x20U, nullptr), ODX_ERR_INVALID_ARG);
    /* Size 0x0EU => 2^(14+1) = 32 KiB: base + 128 B is misaligned and must fail! */
    EXPECT_EQ(odx_stm32f7_mpu_config_noncacheable(0x20000080U, 0U, 0x0EU, nullptr), ODX_ERR_INVALID_ARG);
    /* Valid aligned 32 B region (0x04U) & full 4 GiB region (0x1FU) both succeed. */
    odx_stm32f7_cache_stats_t cstats{};
    EXPECT_EQ(odx_stm32f7_mpu_config_noncacheable(0x20000020U, 0U, 0x04U, &cstats), ODX_OK);
    EXPECT_EQ(odx_stm32f7_mpu_config_noncacheable(0x00000000U, 15U, 0x1FU, &cstats), ODX_OK);
    EXPECT_EQ(odx_stm32f7_mpu_config_noncacheable(0x20000000U, 15U, 0x1FU, &cstats), ODX_ERR_INVALID_ARG);
    EXPECT_EQ(cstats.mpu_configs, 2U);

    /* on_hal_error resets latched tx_busy and de-asserts GPIO DE when HAL state is no longer BUSY_TX. */
    UART_HandleTypeDef huart{};
    GPIO_TypeDef gpio{};
    odx::Stm32f7Rs485Node<> node;
    ASSERT_EQ(node.init({.huart = &huart,
                         .xfer_mode = ODX_STM32F7_UART_MODE_IT,
                         .de_mode = ODX_STM32F7_DE_GPIO,
                         .de_port = &gpio,
                         .de_pin = GPIO_PIN_4,
                         .mode = ODX_RS485_MODE_RS485_MASTER,
                         .node_id = 6U,
                         .boot_id = 60U}),
              odx::Status::Ok);
    node.uart()->tx_busy = true;
    huart.gState = HAL_UART_STATE_READY;
    gpio.ODR = GPIO_PIN_4;
    node.on_hal_error();
    EXPECT_FALSE(node.uart()->tx_busy);
    EXPECT_EQ(gpio.ODR, 0U);
    node.deinit();
}
