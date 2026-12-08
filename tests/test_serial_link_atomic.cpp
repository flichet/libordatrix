/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <thread>

#include "ordatrix/odx_serial.hpp"

namespace {

template <typename L, typename T>
concept HasRawParamRef = requires(L &l, T &v) { l.param(uint16_t{1U}, "x", v); };

template <typename L, typename T>
concept HasRawParamRangeRef = requires(L &l, T &v, T lo, T hi) { l.param(uint16_t{1U}, "x", v, lo, hi); };

template <typename L, typename T>
concept HasRawStreamBindRef = requires(L &l, T &v) { l.stream_bind(uint16_t{1U}, "x", v, 10U); };

template <typename L, typename T>
concept HasRawStreamBindRxRef = requires(L &l, T &v) { l.stream_bind_rx(uint16_t{1U}, "x", v); };

template <typename L>
concept HasThreadSafeLocalApi = requires(L &l, std::atomic<int32_t> &ai, std::atomic<float> &af, int32_t &out_i) {
    l.param(uint16_t{1U}, "ai", ai);
    l.param(uint16_t{2U}, "air", ai, int32_t{0}, int32_t{10});
    l.param_val(uint16_t{3U}, "pv", int32_t{5});
    l.local_param_set(uint16_t{3U}, int32_t{6});
    l.local_param_set("pv", int32_t{7});
    l.local_param_get(uint16_t{3U}, out_i);
    l.stream_reg(uint16_t{4U}, "sr", 10U, 1.5f);
    l.template stream_reg_rx<float>(uint16_t{5U}, "srx");
    l.stream_bind(uint16_t{6U}, "sb", af, 10U);
    l.stream_bind_rx(uint16_t{7U}, "sbrx", af);
    l.local_stream_set(uint16_t{4U}, 2.5f);
    l.local_stream_set("sr", 3.5f);
    l.with_lock([]() { return 42; });
};

static_assert(!HasRawParamRef<odx::SerialLink, int32_t>);
static_assert(!HasRawParamRef<odx::SerialLink, float>);
static_assert(!HasRawParamRef<odx::SerialLink, bool>);
static_assert(!HasRawParamRangeRef<odx::SerialLink, int32_t>);
static_assert(!HasRawParamRangeRef<odx::SerialLink, double>);
static_assert(!HasRawStreamBindRef<odx::SerialLink, float>);
static_assert(!HasRawStreamBindRef<odx::SerialLink, uint32_t>);
static_assert(!HasRawStreamBindRxRef<odx::SerialLink, float>);
static_assert(!HasRawStreamBindRxRef<odx::SerialLink, int32_t>);
static_assert(HasThreadSafeLocalApi<odx::SerialLink>);

template <typename Pred> bool wait_until(Pred &&pred, int max_ms = 1500) {
    for (int elapsed = 0; elapsed < max_ms; elapsed += 5) {
        if (pred()) { return true; }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return pred();
}

} // namespace

TEST(SerialLinkAtomic, AtomicBindingsLocalApiLogAtAndMtStress) {
    odx_serial_port_t pa{};
    odx_serial_port_t pb{};
    ASSERT_EQ(odx_serial_open_pair(&pa, &pb), ODX_OK);

    std::atomic<int32_t> a_param{10};
    std::atomic<float> a_tx{1.0f};
    std::atomic<float> a_rx{0.0f};

    odx::SerialLinkOptions sopt{};
    sopt.expected_node_id = 2U;
    odx::SerialLinkOptions copt{};
    copt.expected_node_id = 1U;

    odx::SerialLink srv(1U, 0xD001U, sopt);
    odx::SerialLink cli(2U, 0xD002U, copt);

    std::atomic<int> log_hits{0};
    std::string log_msg{};
    uint32_t log_tick = 0U;
    cli.on_log([&](odx::LogLevel, uint32_t tick_ms, std::string_view text) {
        if (log_hits.load() == 0) {
            log_tick = tick_ms;
            log_msg.assign(text.data(), text.size());
        }
        log_hits.fetch_add(1);
    });

    std::atomic<float> bad_nan{std::numeric_limits<float>::quiet_NaN()};
    std::atomic<int32_t> bad_rng{999};
    EXPECT_EQ(srv.param(10U, "bn", bad_nan, 0.0f, 10.0f), odx::Status::NotFinite);
    EXPECT_EQ(srv.stream_bind(11U, "bs", bad_nan, 10U), odx::Status::NotFinite);
    EXPECT_EQ(srv.param(12U, "br", bad_rng, int32_t{0}, int32_t{10}), odx::Status::OutOfRange);

    std::atomic<float> a_lim_f{12.5f};
    ASSERT_EQ(srv.param(6U, "af_lim", a_lim_f, 0.0f, 50.0f), odx::Status::Ok);
    ASSERT_EQ(srv.param(1U, "ap", a_param, int32_t{0}, int32_t{1000}), odx::Status::Ok);
    ASSERT_EQ(srv.param_val<uint32_t>(2U, "up", 7U, 1U, 50U), odx::Status::Ok);
    ASSERT_EQ(srv.stream_bind(3U, "atx", a_tx, 10U), odx::Status::Ok);
    ASSERT_EQ(srv.stream_reg<float>(4U, "stx", 10U, 2.0f), odx::Status::Ok);
    ASSERT_EQ(srv.stream_reg_rx<float>(5U, "srv_rx"), odx::Status::Ok);

    ASSERT_EQ(cli.stream_bind_rx(3U, "atx", a_rx), odx::Status::Ok);
    ASSERT_EQ(cli.stream_reg_rx<float>(4U, "stx"), odx::Status::Ok);
    ASSERT_EQ(cli.stream_reg<float>(5U, "cli_tx", 10U, 0.0f), odx::Status::Ok);

    EXPECT_EQ(srv.local_param_set<uint32_t>("up", 99U), odx::Status::OutOfRange);
    EXPECT_EQ(srv.local_param_set(1U, int32_t{55}), odx::Status::Ok);
    EXPECT_EQ(a_param.load(), 55);
    EXPECT_EQ(srv.local_stream_set<float>("stx", std::numeric_limits<float>::quiet_NaN()), odx::Status::NotFinite);
    const int chk = srv.with_lock([&]() {
        uint32_t uv = 0U;
        (void)srv.local_param_get("up", uv);
        return static_cast<int>(uv);
    });
    EXPECT_EQ(chk, 7);

    ASSERT_EQ(srv.attach_and_start(&pa, 2000U, false), odx::Status::Ok);
    ASSERT_EQ(cli.attach_and_start(&pb, 2000U, true), odx::Status::Ok);

    /* SerialLink::log_at with non-NUL string_view slice */
    const std::string backing = "ser-ok-tail";
    const uint32_t now_tick = odx_serial_now_ms();
    ASSERT_EQ(srv.log_at(odx::LogLevel::Info, now_tick, std::string_view(backing.data(), 6U)), odx::Status::Ok);
    ASSERT_TRUE(wait_until([&]() { return log_hits.load() >= 1; }));
    EXPECT_EQ(log_tick, now_tick);
    EXPECT_EQ(log_msg, "ser-ok");

    /* Concurrent read/write stress across serial threads */
    std::atomic<bool> failed{false};
    std::thread writer([&]() {
        for (int i = 1; i <= 150; ++i) {
            if (srv.local_param_set("ap", i) != odx::Status::Ok) { failed.store(true); }
            a_tx.store(static_cast<float>(i) * 0.25f, std::memory_order_relaxed);
            if (srv.local_stream_set(4U, static_cast<float>(i)) != odx::Status::Ok) { failed.store(true); }
        }
    });

    std::thread reader([&]() {
        for (int i = 1; i <= 40; ++i) {
            int32_t got = 0;
            if (cli.param_get("ap", got, 1000U) != odx::Status::Ok) { failed.store(true); }
            if (cli.local_stream_set("cli_tx", static_cast<float>(i)) != odx::Status::Ok) { failed.store(true); }
            (void)a_rx.load(std::memory_order_relaxed);
        }
    });

    writer.join();
    reader.join();
    EXPECT_FALSE(failed.load());

    ASSERT_EQ(cli.param_set("ap", int32_t{321}), odx::Status::Ok);
    EXPECT_EQ(a_param.load(), 321);

    /* Invalid out-of-range / NaN writes to bound atomics must NOT overwrite last valid storage */
    float got_f = 0.0f;
    ASSERT_EQ(cli.param_get("af_lim", got_f), odx::Status::Ok);
    EXPECT_FLOAT_EQ(got_f, 12.5f);
    a_lim_f.store(std::numeric_limits<float>::infinity(), std::memory_order_relaxed);
    ASSERT_EQ(cli.param_get("af_lim", got_f), odx::Status::Ok);
    EXPECT_FLOAT_EQ(got_f, 12.5f);
    a_lim_f.store(-10.0f, std::memory_order_relaxed);
    ASSERT_EQ(cli.param_get("af_lim", got_f), odx::Status::Ok);
    EXPECT_FLOAT_EQ(got_f, 12.5f);
    a_param.store(-5, std::memory_order_relaxed);
    int32_t got_i = 0;
    ASSERT_EQ(cli.param_get("ap", got_i), odx::Status::Ok);
    EXPECT_EQ(got_i, 321);

    a_tx.store(7.75f, std::memory_order_relaxed);
    ASSERT_TRUE(wait_until([&]() { return std::fabs(a_rx.load(std::memory_order_relaxed) - 7.75f) < 1e-3f; }));

    EXPECT_EQ(cli.close(), odx::Status::Ok);
    EXPECT_EQ(srv.close(), odx::Status::Ok);
    odx_serial_close(&pa);
    odx_serial_close(&pb);
}

TEST(SerialLinkAtomic, SelfDestroyInWorkerCallbackAndPreOpenDstId) {
    odx_serial_port_t pa{}, pb{};
    ASSERT_EQ(odx_serial_open_pair(&pa, &pb), ODX_OK);
    odx::SerialLinkOptions sopt{};
    sopt.expected_node_id = 2U;
    odx::SerialLink srv(1U, 0xE001U, sopt);
    ASSERT_EQ(srv.param_val<int32_t>(2U, "p", 0, 0, 1000), odx::Status::Ok);
    ASSERT_EQ(srv.stream_reg<float>(1U, "s", 0U, 0.0F), odx::Status::Ok);
    ASSERT_EQ(srv.attach_and_start(&pa, 2000U, false), odx::Status::Ok);

    odx::SerialLinkOptions copt{};
    copt.expected_node_id = 1U;
    std::atomic<bool> destroyed{false};
    std::unique_ptr<odx::SerialLink> cli = std::make_unique<odx::SerialLink>(2U, 0xE002U, copt);
    cli->set_dst_node_id(1U);
    ASSERT_EQ(cli->stream_reg_rx<float>(1U, "s"), odx::Status::Ok);
    cli->on_stream<float>("s", [&](float) {
        cli.reset();
        destroyed.store(true, std::memory_order_release);
    });
    ASSERT_EQ(cli->attach_and_start(&pb, 2000U, true), odx::Status::Ok);
    EXPECT_EQ(cli->dst_node_id(), 1U);
    EXPECT_EQ(cli->param_set("p", int32_t{77}), odx::Status::Ok);
    int32_t pv = 0;
    EXPECT_EQ(srv.local_param_get("p", pv), odx::Status::Ok);
    EXPECT_EQ(pv, 77);
    ASSERT_EQ(srv.stream(1U, 4.5F), odx::Status::Ok);
    ASSERT_TRUE(wait_until([&]() { return destroyed.load(std::memory_order_acquire); }, 1500));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_EQ(cli, nullptr);
    EXPECT_EQ(srv.close(), odx::Status::Ok);
    odx_serial_close(&pa);
    odx_serial_close(&pb);
}
