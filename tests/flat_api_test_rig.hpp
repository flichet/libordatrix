/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ODX_FLAT_API_TEST_RIG_HPP
#define ODX_FLAT_API_TEST_RIG_HPP

#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include "ordatrix/ordatrix.hpp"

namespace flat_test {

enum class DriveMode : uint8_t { IDLE = 0U, MANUAL_TARGET = 1U, REGULATOR = 2U };
ODX_ENUM(DriveMode, IDLE, MANUAL_TARGET, REGULATOR);

enum class Valve : uint8_t { CLOSED = 1U, OPEN = 2U };
ODX_ENUM(Valve, CLOSED, OPEN);

static_assert(!odx::LinkScalar<odx::ModeFlags>);
static_assert(!odx::LinkScalar<odx::Access>);
static_assert(!odx::LinkScalar<odx::Qos>);
static_assert(!odx::LinkScalar<odx::LogLevel>);
static_assert(!odx::LinkScalar<odx::Unit>);
static_assert(!odx::LinkScalar<odx::SiPrefix>);
static_assert(!odx::LinkScalar<odx::LinkKind>);
static_assert(!odx::LinkScalar<odx::ValueType>);
static_assert(!odx::LinkScalar<odx::CrcProfile>);
static_assert(!odx::LinkScalar<odx::Status>);
static_assert(odx::LinkScalar<DriveMode>);
static_assert(odx::LinkScalar<Valve>);

inline odx_status_t c_flat_cmd(void *ctx, int64_t arg) {
    static_cast<std::atomic<int64_t> *>(ctx)->store(arg, std::memory_order_release);
    return ODX_OK;
}

template <bool UseAtomics> struct FlatState {
    template <typename T> using Slot = std::conditional_t<UseAtomics, std::atomic<T>, T>;
    Slot<float> vbus{24.0F};
    Slot<float> kp{1.5F};
    Slot<float> max_current{30.0F};
    Slot<DriveMode> current_mode{DriveMode::IDLE};
    Slot<DriveMode> mode_request{DriveMode::IDLE};
    Slot<DriveMode> rx_mode{DriveMode::IDLE};
    std::atomic<int64_t> drive_arg{0};
    std::atomic<int64_t> c_arg{0};
    std::atomic<uint32_t> ping_hits{0U};

    template <typename T> static T read(const T &v) noexcept { return v; }
    template <typename T> static T read(const std::atomic<T> &v) noexcept { return v.load(std::memory_order_acquire); }
};

template <bool UseAtomics, typename Node, typename Peer, typename PumpFn>
inline void verify_flat_async_pair(Node &node, Peer &peer, PumpFn &&pump) {
    FlatState<UseAtomics> st{};
    ASSERT_EQ(node.stream(st.vbus, "Bus voltage", 10U), odx::Status::Ok);
    ASSERT_EQ(node.stream(st.current_mode, "Current mode", odx::Reliable), odx::Status::Ok);
    ASSERT_EQ(node.param(st.mode_request, "Mode request"), odx::Status::Ok);
    ASSERT_EQ(node.param(st.kp, "Kp gain", 0.0F, 20.0F), odx::Status::Ok);
    ASSERT_EQ(node.param(st.max_current, "Max current", 0.0F, 50.0F, odx::DoubleConfirm), odx::Status::Ok);
    ASSERT_EQ(node.template param_val<Valve>("Valve", Valve::CLOSED, odx::ReadWrite), odx::Status::Ok);
    ASSERT_EQ(node.template param_val<float>("OwnedGain", 2.5F, 0.0F, 10.0F, odx::ReadWrite), odx::Status::Ok);
    ASSERT_EQ(node.cmd(
                  "Start drive",
                  [&](int64_t arg) {
                      st.drive_arg.store(arg, std::memory_order_release);
                      return odx::Status::Ok;
                  },
                  odx::DoubleConfirm),
              odx::Status::Ok);
    ASSERT_EQ(node.cmd("Ping",
                       [&]() {
                           st.ping_hits.fetch_add(1U, std::memory_order_release);
                           return odx::Status::Ok;
                       }),
              odx::Status::Ok);
    ASSERT_EQ(node.cmd("CFlat", &c_flat_cmd, &st.c_arg, odx::DoubleConfirm), odx::Status::Ok);
    ASSERT_EQ(node.set_unit("Bus voltage", odx::Unit::Volt), odx::Status::Ok);
    const uint16_t cur_mode_id = odx::name_id("Current mode");
    ASSERT_EQ(node.set_unit(cur_mode_id, ODX_UNIT_AMPERE, 0), odx::Status::Ok);
    ASSERT_EQ(peer.stream_rx(st.rx_mode, "Current mode"), odx::Status::Ok);

    /* Conflicting/invalid ModeFlags & ParamOpts rejection */
    float dummy = 0.0F;
    std::atomic<float> adummy{0.0F};
    auto &dref = [&]() -> auto & {
        if constexpr (UseAtomics) {
            return adummy;
        } else {
            return dummy;
        }
    }();
    EXPECT_EQ(node.param(dref, "Bad1", odx::ReadWrite | odx::ReadOnly), odx::Status::InvalidArg);
    EXPECT_EQ(node.param(dref, "Bad2", odx::ReadOnly | odx::DoubleConfirm), odx::Status::InvalidArg);
    EXPECT_EQ(node.param(dref, "Bad3", odx::Reliable), odx::Status::InvalidArg);
    EXPECT_EQ(node.param(dref, "BadOpts", odx::ParamOpts<float>{.sbo = true, .read_only = true}),
              odx::Status::InvalidArg);
    EXPECT_EQ(node.param(dref, "BadOpts2", odx::ParamOpts<float>{.double_confirm = true, .read_only = true}),
              odx::Status::InvalidArg);
    EXPECT_EQ(node.stream(dref, "Bad4", odx::DoubleConfirm), odx::Status::InvalidArg);
    EXPECT_EQ(node.cmd("Bad5", []() { return odx::Status::Ok; }, odx::Reliable), odx::Status::InvalidArg);
    EXPECT_EQ(node.push("Current mode", DriveMode::IDLE, odx::DoubleConfirm), odx::Status::InvalidArg);
    EXPECT_EQ(peer.param_set("Kp gain", 1.0F, odx::Reliable), odx::Status::InvalidArg);
    EXPECT_EQ(peer.cmd_send("Start drive", 1, odx::Reliable), odx::Status::InvalidArg);

    /* Telemetry push + enum RX + stream_last(name) & stream_last(id) */
    ASSERT_EQ(node.push("Current mode", DriveMode::REGULATOR), odx::Status::Ok);
    pump([&]() { return FlatState<UseAtomics>::read(st.rx_mode) == DriveMode::REGULATOR; });
    EXPECT_EQ(FlatState<UseAtomics>::read(st.rx_mode), DriveMode::REGULATOR);
    ASSERT_EQ(node.push("Current mode", DriveMode::MANUAL_TARGET, odx::Reliable), odx::Status::Ok);
    pump([&]() { return FlatState<UseAtomics>::read(st.rx_mode) == DriveMode::MANUAL_TARGET; });
    EXPECT_EQ(FlatState<UseAtomics>::read(st.rx_mode), DriveMode::MANUAL_TARGET);
    DriveMode last_name = DriveMode::IDLE;
    DriveMode last_id = DriveMode::IDLE;
    EXPECT_EQ(peer.stream_last("Current mode", last_name), odx::Status::Ok);
    EXPECT_EQ(peer.stream_last(cur_mode_id, last_id), odx::Status::Ok);
    EXPECT_EQ(last_name, DriveMode::MANUAL_TARGET);
    EXPECT_EQ(last_id, DriveMode::MANUAL_TARGET);

    /* Param write & DoubleConfirm enforcement + enum/typed param_get + 0-arg callback cmd_send */
    auto run_rpc = [&](auto &&launch, odx::Status exp_st) {
        bool done = false;
        odx::Status cb_st = odx::Status::Io;
        auto cb = [&](const odx::CmdResult &r) {
            cb_st = r.status;
            done = true;
        };
        ASSERT_EQ(launch(cb), odx::Status::Ok);
        pump([&]() { return done; });
        ASSERT_TRUE(done);
        EXPECT_EQ(cb_st, exp_st);
    };
    run_rpc([&](auto &cb) { return peer.param_set("Max current", 35.0F, cb, odx::Fast); }, odx::Status::SboNotArmed);
    run_rpc([&](auto &cb) { return peer.param_set("Max current", 35.0F, cb, odx::DoubleConfirm); }, odx::Status::Ok);
    EXPECT_FLOAT_EQ(FlatState<UseAtomics>::read(st.max_current), 35.0F);
    run_rpc([&](auto &cb) { return peer.param_set("Mode request", DriveMode::REGULATOR, cb); }, odx::Status::Ok);
    EXPECT_EQ(FlatState<UseAtomics>::read(st.mode_request), DriveMode::REGULATOR);

    bool pget_enum_done = false;
    DriveMode got_mode = DriveMode::IDLE;
    ASSERT_EQ(peer.template param_get<DriveMode>("Mode request",
                                                 [&](odx::Status s, DriveMode v) {
                                                     EXPECT_EQ(s, odx::Status::Ok);
                                                     got_mode = v;
                                                     pget_enum_done = true;
                                                 }),
              odx::Status::Ok);
    pump([&]() { return pget_enum_done; });
    EXPECT_TRUE(pget_enum_done);
    EXPECT_EQ(got_mode, DriveMode::REGULATOR);

    bool pget_f_done = false;
    float got_kp = 0.0F;
    ASSERT_EQ(peer.template param_get<float>("Kp gain",
                                             [&](odx::Status s, float v) {
                                                 EXPECT_EQ(s, odx::Status::Ok);
                                                 got_kp = v;
                                                 pget_f_done = true;
                                             }),
              odx::Status::Ok);
    pump([&]() { return pget_f_done; });
    EXPECT_TRUE(pget_f_done);
    EXPECT_FLOAT_EQ(got_kp, 1.5F);

    bool enum_done = false;
    uint8_t enum_items = 0U;
    ASSERT_EQ(peer.enum_get_async(
                  1U, 500U, [&](uint16_t, int64_t, std::string_view) { enum_items++; },
                  [&](odx::Status s, uint16_t, std::string_view, uint8_t) {
                      EXPECT_EQ(s, odx::Status::Ok);
                      enum_done = true;
                  }),
              odx::Status::Ok);
    pump([&]() { return enum_done; });
    EXPECT_TRUE(enum_done);
    EXPECT_GT(enum_items, 0U);

    run_rpc([&](auto &cb) { return peer.cmd_send("Start drive", 7, cb, odx::DoubleConfirm); }, odx::Status::Ok);
    EXPECT_EQ(st.drive_arg.load(std::memory_order_acquire), 7);
    run_rpc([&](auto &cb) { return peer.cmd_send("Ping", cb, odx::Fast); }, odx::Status::Ok);
    EXPECT_EQ(st.ping_hits.load(std::memory_order_acquire), 1U);
    run_rpc([&](auto &cb) { return peer.cmd_send("CFlat", 19, cb, odx::DoubleConfirm); }, odx::Status::Ok);
    EXPECT_EQ(st.c_arg.load(std::memory_order_acquire), 19);
}

#if defined(ODX_TEST_HAS_SOCKET) || defined(ODX_TEST_HAS_SERIAL)
template <typename ThNode, typename ThPeer, typename ConnectFn>
inline void verify_threaded_flat_pair(ThNode &node, ThPeer &peer, ConnectFn &&connect_fn) {
    FlatState<true> st{};
    struct StopGuard {
        ThNode &n;
        ThPeer &p;
        ~StopGuard() {
            p.stop();
            n.stop();
        }
    } stop_guard{node, peer};
    ASSERT_EQ(node.stream(st.vbus, "Bus voltage", 10U), odx::Status::Ok);
    ASSERT_EQ(node.stream(st.current_mode, "Current mode", odx::Reliable), odx::Status::Ok);
    ASSERT_EQ(node.param(st.mode_request, "Mode request"), odx::Status::Ok);
    ASSERT_EQ(node.param(st.kp, "Kp gain", 0.0F, 20.0F), odx::Status::Ok);
    ASSERT_EQ(node.param(st.max_current, "Max current", 0.0F, 50.0F, odx::DoubleConfirm), odx::Status::Ok);
    ASSERT_EQ(node.template param_val<Valve>("Valve", Valve::CLOSED, odx::ReadWrite), odx::Status::Ok);
    ASSERT_EQ(node.cmd(
                  "Start drive",
                  [&](int64_t arg) {
                      st.drive_arg.store(arg, std::memory_order_release);
                      return odx::Status::Ok;
                  },
                  odx::DoubleConfirm),
              odx::Status::Ok);
    ASSERT_EQ(node.cmd("Ping",
                       [&]() {
                           st.ping_hits.fetch_add(1U, std::memory_order_release);
                           return odx::Status::Ok;
                       }),
              odx::Status::Ok);
    ASSERT_EQ(node.cmd("CFlat", &c_flat_cmd, &st.c_arg, odx::DoubleConfirm), odx::Status::Ok);
    ASSERT_EQ(node.set_unit("Bus voltage", odx::Unit::Volt), odx::Status::Ok);
    const uint16_t cur_mode_id = odx::name_id("Current mode");
    ASSERT_EQ(node.set_unit(cur_mode_id, ODX_UNIT_AMPERE, 0), odx::Status::Ok);
    ASSERT_EQ(peer.stream_rx(st.rx_mode, "Current mode"), odx::Status::Ok);

    EXPECT_EQ(node.param(st.kp, "Bad1", odx::ReadWrite | odx::ReadOnly), odx::Status::InvalidArg);
    EXPECT_EQ(node.param(st.kp, "BadOpts", odx::ParamOpts<float>{.sbo = true, .read_only = true}),
              odx::Status::InvalidArg);
    EXPECT_EQ(node.stream(st.kp, "Bad2", odx::DoubleConfirm), odx::Status::InvalidArg);
    EXPECT_EQ(node.cmd("Bad3", []() { return odx::Status::Ok; }, odx::Reliable), odx::Status::InvalidArg);
    EXPECT_EQ(node.push("Current mode", DriveMode::IDLE, odx::DoubleConfirm), odx::Status::InvalidArg);

    connect_fn();

    EXPECT_EQ(peer.param_set("Max current", 35.0F, odx::Fast), odx::Status::SboNotArmed);
    EXPECT_EQ(peer.param_set("Max current", 35.0F, odx::DoubleConfirm), odx::Status::Ok);
    EXPECT_EQ(peer.param_set("Kp gain", 4.25F), odx::Status::Ok);
    EXPECT_EQ(peer.param_set("Mode request", DriveMode::MANUAL_TARGET), odx::Status::Ok);
    EXPECT_EQ(st.mode_request.load(std::memory_order_acquire), DriveMode::MANUAL_TARGET);
    EXPECT_EQ(peer.param_set(odx::name_id("Mode request"), "REGULATOR", odx::RpcOpts{.double_confirm = false}),
              odx::Status::Ok);
    EXPECT_EQ(st.mode_request.load(std::memory_order_acquire), DriveMode::REGULATOR);
    DriveMode mode_got = DriveMode::IDLE;
    EXPECT_EQ(peer.param_get("Mode request", mode_got), odx::Status::Ok);
    EXPECT_EQ(mode_got, DriveMode::REGULATOR);
    float kp_got = 0.0F;
    EXPECT_EQ(peer.param_get("Kp gain", kp_got), odx::Status::Ok);
    EXPECT_FLOAT_EQ(kp_got, 4.25F);

    EXPECT_EQ(peer.cmd_send("Start drive", 1, odx::DoubleConfirm), odx::Status::Ok);
    EXPECT_EQ(st.drive_arg.load(std::memory_order_acquire), 1);
    EXPECT_EQ(peer.cmd("Ping", odx::Fast), odx::Status::Ok);
    EXPECT_EQ(st.ping_hits.load(std::memory_order_acquire), 1U);
    EXPECT_EQ(peer.cmd_send("CFlat", 99, odx::DoubleConfirm), odx::Status::Ok);
    EXPECT_EQ(st.c_arg.load(std::memory_order_acquire), 99);

    ASSERT_EQ(node.push("Current mode", DriveMode::REGULATOR, odx::Reliable), odx::Status::Ok);
    for (int i = 0; (i < 60) && (st.rx_mode.load(std::memory_order_acquire) != DriveMode::REGULATOR); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    EXPECT_EQ(st.rx_mode.load(std::memory_order_acquire), DriveMode::REGULATOR);
    DriveMode th_last = DriveMode::IDLE;
    DriveMode th_last_id = DriveMode::IDLE;
    EXPECT_EQ(peer.stream_last("Current mode", th_last), odx::Status::Ok);
    EXPECT_EQ(peer.stream_last(cur_mode_id, th_last_id), odx::Status::Ok);
    EXPECT_EQ(th_last, DriveMode::REGULATOR);
    EXPECT_EQ(th_last_id, DriveMode::REGULATOR);
}
#endif

} /* namespace flat_test */

#endif /* ODX_FLAT_API_TEST_RIG_HPP */
