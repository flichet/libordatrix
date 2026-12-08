/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

#include "ordatrix/odx_crc_stm32.h"
#include "ordatrix/odx_threadx.hpp"

namespace {

struct LoopPipeBus {
    std::mutex mu;
    std::vector<uint8_t> a_to_b;
    std::vector<uint8_t> b_to_a;
};

struct LoopPipeEp {
    LoopPipeBus *bus = nullptr;
    bool is_a = true;
};

int32_t pipe_send(void *ctx, const uint8_t *data, uint16_t len) {
    auto *ep = static_cast<LoopPipeEp *>(ctx);
    std::lock_guard<std::mutex> lk(ep->bus->mu);
    auto &q = ep->is_a ? ep->bus->a_to_b : ep->bus->b_to_a;
    q.insert(q.end(), data, data + len);
    return static_cast<int32_t>(len);
}

struct CustomRunnerNode {
    odx::Link<16U, 16U, 1024U, 512U> *link = nullptr;
    LoopPipeEp *peer_ep = nullptr;
    odx::Link<16U, 16U, 1024U, 512U> *peer_link = nullptr;
    void (*wake_fn)(void *){nullptr};
    void *wake_ctx{nullptr};
    std::atomic<uint32_t> polls{0U};

    void set_wake(void (*fn)(void *), void *ctx) noexcept {
        wake_fn = fn;
        wake_ctx = ctx;
    }

    odx::Status poll(uint32_t now_ms) noexcept {
        polls.fetch_add(1U, std::memory_order_release);
        std::vector<uint8_t> rx;
        {
            std::lock_guard<std::mutex> lk(peer_ep->bus->mu);
            auto &in_q = peer_ep->is_a ? peer_ep->bus->b_to_a : peer_ep->bus->a_to_b;
            rx.swap(in_q);
        }
        if (!rx.empty()) { (void)link->feed_bytes(rx); }
        odx::Status st = link->poll(now_ms);
        (void)peer_link;
        return st;
    }

    uint32_t next_wait(uint32_t now_ms) const noexcept { return link->next_wait(now_ms); }
};

} /* namespace */

TEST(ThreadxAdapter, TickScalingAndCeilingWait) {
    odx_tx_mock_reset();
    EXPECT_EQ(odx_threadx_ticks_to_ms_hz(50UL, 100UL), 500U);
    EXPECT_EQ(odx_threadx_ticks_to_ms_hz(500UL, 1000UL), 500U);
    EXPECT_EQ(odx_threadx_ticks_to_ms_hz(1024UL, 1024UL), 1000U);

    EXPECT_EQ(odx_threadx_ms_to_ticks_hz(0U, 100UL), TX_NO_WAIT);
    EXPECT_EQ(odx_threadx_ms_to_ticks_hz(UINT32_MAX, 100UL), TX_WAIT_FOREVER);
    EXPECT_EQ(odx_threadx_ms_to_ticks_hz(1U, 100UL), 1UL);
    EXPECT_EQ(odx_threadx_ms_to_ticks_hz(11U, 100UL), 2UL);
    EXPECT_EQ(odx_threadx_ms_to_ticks_hz(1U, 1024UL), 2UL);
    EXPECT_EQ(odx_threadx_ms_to_ticks_hz(1000U, 1024UL), 1024UL);

    odx_tx_mock_set_time(250UL);
    EXPECT_EQ(odx_threadx_tick_ms(nullptr), 250U);
    EXPECT_EQ(odx_threadx_ms_to_ticks(0U), TX_NO_WAIT);
    EXPECT_EQ(odx_threadx_ms_to_ticks(UINT32_MAX), TX_WAIT_FOREVER);
    EXPECT_EQ(odx_threadx_ms_to_ticks(25U), 25UL);
}

TEST(ThreadxAdapter, MutexInheritanceTryLockCrcContention) {
    odx_tx_mock_reset();
    odx::ThreadxMutex mtx;
    ASSERT_EQ(mtx.init("crc_mtx"), odx::Status::Ok);
    EXPECT_EQ(mtx.raw()->handle.tx_mutex_inherit, static_cast<UINT>(TX_INHERIT));

    odx_stm32_crc_ctx_t crc{};
    odx_stm32_crc_init(&crc, nullptr);
    crc.try_lock = &odx_threadx_mutex_try_lock;
    crc.unlock = &odx_threadx_mutex_unlock;
    crc.user_ctx = mtx.raw();

    const std::array<uint8_t, 5> payload{1U, 2U, 3U, 4U, 5U};
    const uint32_t expected = odx_crc32c(payload.data(), payload.size());
    EXPECT_EQ(
        odx_crc32c_finalize(odx_stm32_crc_update(&crc, ODX_CRC32C, odx_crc32c_init(), payload.data(), payload.size())),
        expected);
    EXPECT_EQ(odx_stm32_crc_hw_calls(&crc), 1U);
    EXPECT_EQ(odx_stm32_crc_sw_fallbacks(&crc), 0U);

    odx_tx_mock_mutex_force_busy(&mtx.raw()->handle, true);
    EXPECT_FALSE(mtx.try_lock());
    EXPECT_EQ(
        odx_crc32c_finalize(odx_stm32_crc_update(&crc, ODX_CRC32C, odx_crc32c_init(), payload.data(), payload.size())),
        expected);
    EXPECT_EQ(odx_stm32_crc_hw_calls(&crc), 1U);
    EXPECT_EQ(odx_stm32_crc_sw_fallbacks(&crc), 1U);
    odx_tx_mock_mutex_force_busy(&mtx.raw()->handle, false);
    mtx.deinit();
}

TEST(ThreadxAdapter, RunnerWakeStepAndLinkDispatch) {
    odx_tx_mock_reset();
    odx_tx_mock_set_time(100UL);

    LoopPipeBus bus;
    LoopPipeEp ep_a{&bus, true};
    LoopPipeEp ep_b{&bus, false};
    const odx_pipe_io_t pio{&pipe_send, &odx_threadx_tick_ms, nullptr};

    odx::Link<16U, 16U, 1024U, 512U> a;
    odx::Link<16U, 16U, 1024U, 512U> b;
    ASSERT_EQ(a.init_unified(pio, &ep_a, 10U, 100U), odx::Status::Ok);
    ASSERT_EQ(b.init_unified(pio, &ep_b, 20U, 200U), odx::Status::Ok);

    int32_t gain = 5;
    ASSERT_EQ(b.param(gain, "gain", {.min = 0, .max = 50}), odx::Status::Ok);

    CustomRunnerNode node_a{&a, &ep_a, &b};
    odx::ThreadxRunner<2048U> runner;
    ASSERT_EQ(runner.start(node_a, 8U, "link_a"), odx::Status::Ok);
    ASSERT_NE(node_a.wake_fn, nullptr);

    std::atomic<bool> done{false};
    odx::Status rpc_st = odx::Status::Timeout;
    runner.with_lock([&]() {
        ASSERT_EQ(a.param_set("gain", 33,
                              [&](const odx::CmdResult &r) {
                                  rpc_st = r.status;
                                  done.store(true, std::memory_order_release);
                              }),
                  odx::Status::Ok);
    });
    runner.wake();

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(2500);
    while (!done.load(std::memory_order_acquire) && (std::chrono::steady_clock::now() < deadline)) {
        odx_tx_mock_advance_time(1UL);
        std::vector<uint8_t> tmp;
        bool has_reply = false;
        {
            std::lock_guard<std::mutex> lk(bus.mu);
            tmp.swap(bus.a_to_b);
            has_reply = !bus.b_to_a.empty();
        }
        if (!tmp.empty()) {
            (void)b.feed_bytes(tmp);
            (void)b.poll(odx_threadx_tick_ms(nullptr));
        }
        if (has_reply) { runner.wake(); }
        (void)runner.step_once();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_TRUE(done.load(std::memory_order_acquire));
    EXPECT_EQ(rpc_st, odx::Status::Ok);
    EXPECT_EQ(gain, 33);
    EXPECT_GE(node_a.polls.load(std::memory_order_acquire), 1U);
    EXPECT_GE(runner.raw()->wake_count, 1U);
    runner.stop();
    EXPECT_EQ(node_a.wake_fn, nullptr);
}

TEST(ThreadxAdapter, C11InitLinkApiWorks) {
    odx_tx_mock_reset();
    LoopPipeBus bus;
    LoopPipeEp ep{&bus, true};
    const odx_pipe_io_t pio{&pipe_send, &odx_threadx_tick_ms, nullptr};
    odx::Link<8U, 8U, 1024U, 512U> link;
    ASSERT_EQ(link.init_unified(pio, &ep, 11U, 111U), odx::Status::Ok);

    odx_threadx_mutex_t mtx{};
    ASSERT_EQ(odx_threadx_mutex_init(&mtx, "c11_m"), ODX_OK);
    alignas(8) std::array<ULONG, 256> stack{};
    odx_threadx_runner_t r{};
    ASSERT_EQ(odx_threadx_runner_init_link(&r, link.raw(), &mtx, stack.data(), sizeof(stack), 9U, "c11_r"), ODX_OK);
    EXPECT_EQ(odx_threadx_runner_start(&r), ODX_OK);
    odx_threadx_runner_wake(&r);
    EXPECT_EQ(odx_threadx_runner_step_once(&r), ODX_OK);
    odx_threadx_runner_stop(&r);
    odx_threadx_mutex_deinit(&mtx);
}

TEST(ThreadxAdapter, RunnerZeroWaitYieldAndStopMutexHandoff) {
    odx_tx_mock_reset();
    odx_tx_mock_set_time(500UL);

    struct ZeroWaitNode {
        std::atomic<uint32_t> polls{0U};
        std::atomic<bool> hold_once{false};
        void (*wake_fn)(void *){nullptr};
        void *wake_ctx{nullptr};

        void set_wake(void (*fn)(void *), void *ctx) noexcept {
            wake_fn = fn;
            wake_ctx = ctx;
        }
        odx::Status poll(uint32_t) noexcept {
            if (hold_once.exchange(false, std::memory_order_acq_rel)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
            }
            polls.fetch_add(1U, std::memory_order_release);
            return odx::Status::Ok;
        }
        uint32_t next_wait(uint32_t) const noexcept { return 0U; }
    } node;

    odx::ThreadxRunner<2048U> runner;
    ASSERT_EQ(runner.start(node, 8U, "zero_wait"), odx::Status::Ok);
    for (int i = 0; (i < 100) && (node.polls.load(std::memory_order_acquire) < 3U); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_GE(node.polls.load(std::memory_order_acquire), 3U);

    node.hold_once.store(true, std::memory_order_release);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    runner.stop();
    EXPECT_EQ(node.wake_fn, nullptr);
}

TEST(ThreadxAdapter, WithLockAndDontStartInit) {
    odx_tx_mock_reset();
    odx::ThreadxMutex mtx;
    ASSERT_EQ(mtx.init("raii_m"), odx::Status::Ok);

    LoopPipeBus bus;
    LoopPipeEp ep{&bus, true};
    const odx_pipe_io_t pio{&pipe_send, &odx_threadx_tick_ms, nullptr};
    odx::Link<16U, 16U, 1024U, 512U> link;
    ASSERT_EQ(link.init_unified(pio, &ep, 12U, 112U), odx::Status::Ok);

    odx::ThreadxRunner<1024U> runner;
    CustomRunnerNode node{&link, &ep, nullptr};
    ASSERT_EQ(runner.start(node, 9U, "raii_r"), odx::Status::Ok);
    const int val = runner.with_lock([&]() noexcept -> int {
        if (runner.raw()->mutex->handle.tx_mutex_ownership_count == 1U) { return 42; }
        return -1;
    });
    EXPECT_EQ(val, 42);
    EXPECT_TRUE(odx_threadx_mutex_try_lock(runner.raw()->mutex));
    odx_threadx_mutex_unlock(runner.raw()->mutex);
    runner.stop();

    /* TX_DONT_START init must not race ahead until odx_threadx_runner_start(). */
    alignas(8) std::array<ULONG, 128> stack{};
    odx_threadx_runner_t r{};
    ASSERT_EQ(odx_threadx_runner_init_custom_ex(
                  &r, +[](void *, uint32_t) -> odx_status_t { return ODX_OK; },
                  +[](void *, uint32_t) -> uint32_t { return 50U; }, nullptr, mtx.raw(), stack.data(), sizeof(stack),
                  8U, "no_pre", false),
              ODX_OK);
    EXPECT_FALSE(r.started);
    EXPECT_EQ(r.poll_cycles, 0U);
    EXPECT_EQ(odx_threadx_runner_start(&r), ODX_OK);
    EXPECT_TRUE(r.started);
    odx_threadx_runner_stop(&r);
    mtx.deinit();
}
