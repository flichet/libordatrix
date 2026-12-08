/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_amp_shm.hpp"

#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>
#include <vector>

namespace {

TEST(AmpShmCpp, EndpointGuardsAndValidation) {

    odx::AmpShmEndpoint ep;
    EXPECT_FALSE(ep.is_attached());
    std::array<uint8_t, 16> scratch{};
    EXPECT_LT(ep.write(scratch), 0);
    size_t got = 0U;
    EXPECT_EQ(ep.read(scratch, got), odx::Status::InvalidArg);

    std::vector<uint8_t> big(70000U, 0x11U);
    EXPECT_EQ(ep.write(big), static_cast<int32_t>(ODX_ERR_BAD_LENGTH));

    alignas(64) std::array<uint8_t, 512> tiny{};
    EXPECT_EQ(odx::AmpShmEndpoint::format(tiny.data(), static_cast<uint32_t>(tiny.size())),
              odx::Status::BufferTooSmall);

    odx::AmpShmLink<8U, 8U, 512U, 256U> bad_link;
    EXPECT_EQ(bad_link.init(tiny.data(), static_cast<uint32_t>(tiny.size()), ODX_AMP_ROLE_CORE0, 1U, 100U),
              odx::Status::BufferTooSmall);
}

TEST(AmpShmCpp, TwoThreadSpscStressWithAmpShmLink) {
    alignas(64) std::array<uint8_t, 8192> shm{};
    ASSERT_EQ(odx::AmpShmEndpoint::format(shm.data(), static_cast<uint32_t>(shm.size())), odx::Status::Ok);

    std::atomic<bool> stop_c0{false};
    std::atomic<bool> c0_ready{false};
    std::atomic<int64_t> last_cmd{0};
    float kp = 1.0F;

    struct Core0Handler {
        std::atomic<bool> log_ok{false};
    } h0;

    struct Core1Handler {
        std::atomic<uint32_t> stream_cnt{0U};
        std::atomic<float> last_val{0.0F};
        std::atomic<bool> got_log{false};
        std::atomic<bool> param_ok{false};
        std::atomic<bool> cmd_ok{false};

        void on_stream(uint16_t id, uint32_t, const odx_link_val_t &v) {
            if ((id == 2U) && (v.type == static_cast<uint8_t>(ODX_VAL_F32))) {
                last_val.store(v.v.f32, std::memory_order_release);
                stream_cnt.fetch_add(1U, std::memory_order_acq_rel);
            }
        }
        void on_log(odx::LogLevel, uint32_t, std::string_view msg) {
            if (msg == "core0 online") { got_log.store(true, std::memory_order_release); }
        }
    } h1;

    std::thread core0([&]() {
        odx::AmpShmLink<16U, 16U, 1024U, 1024U> n0;
        if (!odx::ok(n0.init(shm.data(), static_cast<uint32_t>(shm.size()), ODX_AMP_ROLE_CORE0, h0, 1U, 0xC001U,
                             nullptr, 2U, 256U))) {
            return;
        }
        float val = 0.0F;
        (void)n0.link().param(1U, "kp", kp, 0.0F, 50.0F, odx::Access::ReadWriteSbo);
        (void)n0.link().stream_bind(2U, "cur", val, 0U);
        (void)odx_link_cmd_bind(
            n0.link().raw(), 3U, "kick",
            [](void *ctx, int64_t a) -> odx_status_t {
                static_cast<std::atomic<int64_t> *>(ctx)->store(a, std::memory_order_release);
                return ODX_OK;
            },
            &last_cmd, ODX_ACCESS_RW_SBO);
        (void)n0.link().log(odx::LogLevel::Info, "core0 online");
        c0_ready.store(true, std::memory_order_release);

        uint32_t tick = 0U;
        uint32_t seq = 1U;
        while (!stop_c0.load(std::memory_order_acquire)) {
            if (seq <= 32U) {
                if (odx::ok(n0.link().stream(2U, static_cast<float>(seq), tick)) && odx::ok(n0.link().stream_flush())) {
                    seq++;
                }
            }
            (void)n0.step(tick++);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });

    const auto ready_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(2000);
    while (!c0_ready.load(std::memory_order_acquire) && (std::chrono::steady_clock::now() < ready_deadline)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_TRUE(c0_ready.load(std::memory_order_acquire));

    std::thread core1([&]() {
        odx::AmpShmLink<16U, 16U, 1024U, 1024U> n1;
        ASSERT_EQ(n1.init(shm.data(), static_cast<uint32_t>(shm.size()), ODX_AMP_ROLE_CORE1, h1, 2U, 0xC002U, nullptr,
                          1U, 256U),
                  odx::Status::Ok);

        odx_link_val_t v{};
        v.type = static_cast<uint8_t>(ODX_VAL_F32);
        v.v.f32 = 14.25F;
        ASSERT_EQ(odx_link_param_set_val(
                      n1.link().raw(), 1U, &v, true, 1000U,
                      [](void *ctx, const odx_cmd_result_t *res) {
                          if (res->status == ODX_OK) {
                              static_cast<Core1Handler *>(ctx)->param_ok.store(true, std::memory_order_release);
                          }
                      },
                      &h1),
                  ODX_OK);

        bool sent_cmd = false;
        auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(2000);
        uint32_t tick = 0U;
        while (std::chrono::steady_clock::now() < dl) {
            (void)n1.step(tick++);
            if (!sent_cmd && h1.param_ok.load(std::memory_order_acquire)) {
                sent_cmd = true;
                (void)odx_link_cmd_send(
                    n1.link().raw(), 3U, 88, true, 1000U,
                    [](void *ctx, const odx_cmd_result_t *res) {
                        if (res->status == ODX_OK) {
                            static_cast<Core1Handler *>(ctx)->cmd_ok.store(true, std::memory_order_release);
                        }
                    },
                    &h1);
            }
            if (h1.param_ok.load(std::memory_order_acquire) && h1.cmd_ok.load(std::memory_order_acquire) &&
                h1.got_log.load(std::memory_order_acquire) && (h1.stream_cnt.load(std::memory_order_acquire) >= 32U)) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });

    core1.join();
    stop_c0.store(true, std::memory_order_release);
    core0.join();

    EXPECT_TRUE(h1.param_ok.load(std::memory_order_acquire));
    EXPECT_TRUE(h1.cmd_ok.load(std::memory_order_acquire));
    EXPECT_TRUE(h1.got_log.load(std::memory_order_acquire));
    EXPECT_GE(h1.stream_cnt.load(std::memory_order_acquire), 32U);
    EXPECT_NEAR(h1.last_val.load(std::memory_order_acquire), 32.0F, 1e-4F);
    EXPECT_NEAR(kp, 14.25F, 1e-4F);
    EXPECT_EQ(last_cmd.load(std::memory_order_acquire), 88);
}

} /* namespace */
