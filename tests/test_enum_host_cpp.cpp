/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include "fixtures/shared_cpp_enum.hpp"
#include "fixtures/shared_enum_defs.h"
#include "mock_io.h"
#include "ordatrix/ordatrix.hpp"

const odx_enum_desc_t *tu2_valve_enum_desc() noexcept;
const odx_enum_desc_t *tu2_collision_enum_desc() noexcept;
#ifdef ODX_TEST_HAS_AMP_SHM
#include "ordatrix/odx_amp_shm.hpp"
#endif
#ifdef ODX_TEST_HAS_SOCKET
#include "ordatrix/odx_socket.hpp"
#endif

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>

namespace custom_ns {

enum class DriveMode : uint8_t { OFF = 0U, READY = 1U, REGULATOR = 2U, FAULT = 3U };
ODX_ENUM(DriveMode, OFF, READY, REGULATOR, FAULT);

enum class SignedMini : int16_t { NEG = -10, ZERO = 0, POS = 10 };
ODX_ENUM(SignedMini, NEG, ZERO, POS);

} /* namespace custom_ns */

namespace {

static_assert(odx::LinkScalar<custom_ns::DriveMode>);
static_assert(odx::LinkValueTraits<custom_ns::DriveMode>::bound_size == 1U);
static_assert(odx::LinkValueTraits<custom_ns::DriveMode>::type == odx::ValueType::U32);
static_assert(odx::LinkValueTraits<custom_ns::DriveMode>::enum_desc() != nullptr);
static_assert(odx::LinkValueTraits<custom_ns::SignedMini>::bound_size == 2U);
static_assert(odx::LinkValueTraits<custom_ns::SignedMini>::type == odx::ValueType::I32);
static_assert(odx::LinkScalar<shared_motor_mode_t>);
static_assert(odx::LinkValueTraits<shared_motor_mode_t>::enum_desc() != nullptr);

struct CanaryEnumRam {
    uint32_t pre0{0xAABBCCDDU};
    custom_ns::DriveMode p_mode{custom_ns::DriveMode::OFF};
    uint8_t pad0{0x55U};
    custom_ns::SignedMini p_mini{custom_ns::SignedMini::ZERO};
    uint16_t pad1{0xAA55U};
    custom_ns::DriveMode s_mode{custom_ns::DriveMode::READY};
    uint8_t pad2{0x77U};
    custom_ns::DriveMode rx_mode{custom_ns::DriveMode::OFF};
    uint32_t post0{0x11223344U};
};

TEST(EnumHostCpp, ZeroHeapCanaryGuardedLinkAndAmpShm) {
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);

    CanaryEnumRam ram{};
    odx::Link<16U, 8U, 1024U, 1024U> dev;
    odx::Link<16U, 8U, 1024U, 1024U> cli;
    ASSERT_EQ(dev.init(bus.dgram_io_a, &bus.ctx_a, bus.pipe_io_a, &bus.ctx_a, 1U, 1U, 2U), odx::Status::Ok);
    ASSERT_EQ(cli.init(bus.dgram_io_b, &bus.ctx_b, bus.pipe_io_b, &bus.ctx_b, 2U, 1U, 1U), odx::Status::Ok);

    ASSERT_EQ(dev.param(ram.p_mode, "dmode"), odx::Status::Ok);
    ASSERT_EQ(dev.param(ram.p_mini, "mini"), odx::Status::Ok);
    ASSERT_EQ(dev.param_val<shared_cpp::Valve>("valve"), odx::Status::Ok);
    ASSERT_EQ(dev.param_val<shared_cpp::CollisionEnum>("coll"), odx::Status::Ok);
    ASSERT_EQ(dev.stream(ram.s_mode, "smode", odx::StreamOpts{.period_ms = 10U}), odx::Status::Ok);
    ASSERT_EQ(cli.stream_rx(ram.rx_mode, "smode", odx::StreamRxOpts{.id = odx::name_id("smode")}), odx::Status::Ok);

    EXPECT_EQ(odx::LinkValueTraits<shared_cpp::Valve>::enum_desc(), tu2_valve_enum_desc());
    EXPECT_EQ(odx::LinkValueTraits<shared_cpp::CollisionEnum>::enum_desc(), tu2_collision_enum_desc());
    odx_link_val_t rv_c{};
    EXPECT_EQ(odx_link_entry_read_val(&dev.raw()->cfg.entries[2], &rv_c), ODX_OK);
    EXPECT_EQ(rv_c.v.u32, static_cast<uint32_t>(shared_cpp::Valve::CLOSED));
    EXPECT_EQ(odx_link_entry_read_val(&dev.raw()->cfg.entries[3], &rv_c), ODX_OK);
    EXPECT_EQ(rv_c.v.u32, static_cast<uint32_t>(shared_cpp::CollisionEnum::items));

    odx::Status cb_st = odx::Status::Io;
    bool cb_done = false;
    ASSERT_EQ(cli.param_set(odx::name_id("dmode"), static_cast<custom_ns::DriveMode>(99U), false, 500U,
                            [&](const odx::CmdResult &r) {
                                cb_st = r.status;
                                cb_done = true;
                            }),
              odx::Status::Ok);
    for (int i = 0; i < 20; ++i) {
        odx_mock_bus_advance_ms(&bus, 2U);
        (void)dev.poll(bus.now_ms);
        (void)cli.poll(bus.now_ms);
        uint8_t tmp[ODX_MAX_FRAME_SIZE + 16U];
        size_t n = 0U;
        while ((n = odx_mock_pipe_pop(&bus.pipe_a_to_b, tmp, sizeof(tmp))) > 0U) {
            (void)cli.feed_bytes({tmp, n});
        }
        while ((n = odx_mock_pipe_pop(&bus.pipe_b_to_a, tmp, sizeof(tmp))) > 0U) {
            (void)dev.feed_bytes({tmp, n});
        }
    }
    ASSERT_TRUE(cb_done);
    EXPECT_EQ(cb_st, odx::Status::OutOfRange);

    cb_done = false;
    ASSERT_EQ(cli.param_set(odx::name_id("dmode"), custom_ns::DriveMode::REGULATOR, false, 500U,
                            [&](const odx::CmdResult &r) {
                                cb_st = r.status;
                                cb_done = true;
                            }),
              odx::Status::Ok);
    for (int i = 0; i < 20; ++i) {
        odx_mock_bus_advance_ms(&bus, 2U);
        (void)dev.poll(bus.now_ms);
        (void)cli.poll(bus.now_ms);
        uint8_t pkt[ODX_MAX_FRAME_SIZE + 16U];
        uint16_t plen = 0U;
        size_t n = 0U;
        while ((n = odx_mock_pipe_pop(&bus.pipe_a_to_b, pkt, sizeof(pkt))) > 0U) {
            (void)cli.feed_bytes({pkt, n});
        }
        while ((n = odx_mock_pipe_pop(&bus.pipe_b_to_a, pkt, sizeof(pkt))) > 0U) {
            (void)dev.feed_bytes({pkt, n});
        }
        while (odx_mock_dgram_pop(&bus.dgram_a_to_b, pkt, &plen)) {
            (void)cli.feed_dgram({pkt, plen}, bus.now_ms);
        }
    }
    ASSERT_TRUE(cb_done);
    EXPECT_EQ(cb_st, odx::Status::Ok);
    EXPECT_EQ(ram.p_mode, custom_ns::DriveMode::REGULATOR);
    EXPECT_EQ(ram.rx_mode, custom_ns::DriveMode::READY);
    EXPECT_EQ(ram.pre0, 0xAABBCCDDU);
    EXPECT_EQ(ram.pad0, 0x55U);
    EXPECT_EQ(ram.pad1, 0xAA55U);
    EXPECT_EQ(ram.pad2, 0x77U);
    EXPECT_EQ(ram.post0, 0x11223344U);

    bool eg_done = false;
    odx::Status eg_st = odx::Status::Io;
    uint8_t eg_cnt = 0U;
    std::string eg_type;
    std::string eg_first;
    ASSERT_EQ(cli.enum_get_async(
                  1U, 500U,
                  [&](uint16_t eid, int64_t val, std::string_view name) {
                      if ((eid == 1U) && (val == 0)) { eg_first = std::string(name); }
                  },
                  [&](odx::Status st, uint16_t, std::string_view tname, uint8_t cnt) {
                      eg_st = st;
                      eg_cnt = cnt;
                      eg_type = std::string(tname);
                      eg_done = true;
                  }),
              odx::Status::Ok);
    for (int i = 0; i < 20 && !eg_done; ++i) {
        odx_mock_bus_advance_ms(&bus, 2U);
        (void)dev.poll(bus.now_ms);
        (void)cli.poll(bus.now_ms);
        uint8_t pkt[ODX_MAX_FRAME_SIZE + 16U];
        size_t n = 0U;
        while ((n = odx_mock_pipe_pop(&bus.pipe_a_to_b, pkt, sizeof(pkt))) > 0U) {
            (void)cli.feed_bytes({pkt, n});
        }
        while ((n = odx_mock_pipe_pop(&bus.pipe_b_to_a, pkt, sizeof(pkt))) > 0U) {
            (void)dev.feed_bytes({pkt, n});
        }
    }
    ASSERT_TRUE(eg_done);
    EXPECT_EQ(eg_st, odx::Status::Ok);
    EXPECT_EQ(eg_type, "DriveMode");
    EXPECT_EQ(eg_cnt, 4U);
    EXPECT_EQ(eg_first, "OFF");

#ifdef ODX_TEST_HAS_AMP_SHM
    alignas(64) std::array<uint8_t, 16384U> shm{};
    ASSERT_EQ(odx::AmpShmEndpoint::format(shm.data(), static_cast<uint32_t>(shm.size())), odx::Status::Ok);
    odx::AmpShmLink<8U, 8U, 1024U, 1024U> a_dev;
    odx::AmpShmLink<8U, 8U, 1024U, 1024U> a_cli;
    ASSERT_EQ(a_dev.init(shm.data(), static_cast<uint32_t>(shm.size()), ODX_AMP_ROLE_CORE0, 1U, 10U), odx::Status::Ok);
    ASSERT_EQ(a_cli.init(shm.data(), static_cast<uint32_t>(shm.size()), ODX_AMP_ROLE_CORE1, 2U, 20U), odx::Status::Ok);

    CanaryEnumRam shm_ram{};
    ASSERT_EQ(a_dev.param(1U, "dm", shm_ram.p_mode), odx::Status::Ok);
    ASSERT_EQ(a_dev.stream_bind(2U, "sm", shm_ram.s_mode, 5U), odx::Status::Ok);
    ASSERT_EQ(a_cli.stream_bind_rx(2U, "sm", shm_ram.rx_mode), odx::Status::Ok);

    bool shm_done = false;
    odx::Status shm_st = odx::Status::Io;
    ASSERT_EQ(a_cli.param_set(1U, custom_ns::DriveMode::FAULT, false, 500U,
                              [&](const odx::CmdResult &r) {
                                  shm_st = r.status;
                                  shm_done = true;
                              }),
              odx::Status::Ok);
    for (uint32_t t = 0U; t < 20U; ++t) {
        (void)a_dev.step(t * 2U);
        (void)a_cli.step(t * 2U);
    }
    ASSERT_TRUE(shm_done);
    EXPECT_EQ(shm_st, odx::Status::Ok);
    EXPECT_EQ(shm_ram.p_mode, custom_ns::DriveMode::FAULT);
    EXPECT_EQ(shm_ram.rx_mode, custom_ns::DriveMode::READY);
    EXPECT_EQ(shm_ram.pre0, 0xAABBCCDDU);
    EXPECT_EQ(shm_ram.pad0, 0x55U);
    EXPECT_EQ(shm_ram.pad2, 0x77U);
    EXPECT_EQ(shm_ram.post0, 0x11223344U);

    bool aeg_done = false;
    odx::Status aeg_st = odx::Status::Io;
    uint8_t aeg_cnt = 0U;
    std::string aeg_type;
    ASSERT_EQ(a_cli.enum_get_async(
                  1U, 500U, [&](uint16_t, int64_t, std::string_view) {},
                  [&](odx::Status st, uint16_t, std::string_view tname, uint8_t cnt) {
                      aeg_st = st;
                      aeg_cnt = cnt;
                      aeg_type = std::string(tname);
                      aeg_done = true;
                  }),
              odx::Status::Ok);
    for (uint32_t t = 20U; t < 40U && !aeg_done; ++t) {
        (void)a_dev.step(t * 2U);
        (void)a_cli.step(t * 2U);
    }
    ASSERT_TRUE(aeg_done);
    EXPECT_EQ(aeg_st, odx::Status::Ok);
    EXPECT_EQ(aeg_type, "DriveMode");
    EXPECT_EQ(aeg_cnt, 4U);
#endif
}

#ifdef ODX_TEST_HAS_SOCKET
TEST(EnumHostCpp, SocketDiscoveryZeroRttAndStringParamSet) {
    auto run_device_server = [](odx::SocketLink &dev, std::atomic<custom_ns::DriveMode> &mode_req,
                                std::atomic<custom_ns::DriveMode> &mode_cur, std::atomic<int32_t> &plain,
                                std::atomic<bool> &stop, std::thread &thr) {
        EXPECT_EQ(dev.param(mode_req, "Mode request", odx::ParamOpts<custom_ns::DriveMode>{.sbo = true}),
                  odx::Status::Ok);
        EXPECT_EQ(dev.stream(mode_cur, "Mode active", odx::StreamOpts{.period_ms = 20U}), odx::Status::Ok);
        EXPECT_EQ(dev.param(plain, "Plain"), odx::Status::Ok);
        ASSERT_EQ(dev.listen("127.0.0.1", 0U), odx::Status::Ok);
        thr = std::thread([&]() {
            while (!stop.load(std::memory_order_acquire)) {
                (void)dev.poll(2U);
            }
        });
    };

    odx::SocketLink dev1(10U);
    std::atomic<custom_ns::DriveMode> mode_req{custom_ns::DriveMode::OFF};
    std::atomic<custom_ns::DriveMode> mode_cur{custom_ns::DriveMode::OFF};
    std::atomic<shared_motor_mode_t> motor_tx{ODX_SM_IDLE};
    std::atomic<int32_t> plain{5};
    ASSERT_EQ(dev1.param_val<shared_cpp::Valve>("ValvePos"), odx::Status::Ok);
    ASSERT_EQ(dev1.stream(motor_tx, "MotorMode", odx::StreamOpts{.period_ms = 20U}), odx::Status::Ok);
    std::atomic<bool> stop1{false};
    std::thread thr1;
    run_device_server(dev1, mode_req, mode_cur, plain, stop1, thr1);

    EXPECT_EQ(dev1.local_param_set("Mode request", static_cast<custom_ns::DriveMode>(77U)), odx::Status::OutOfRange);

    odx::SocketLink host(20U);
    std::atomic<shared_motor_mode_t> motor_rx{ODX_SM_IDLE};
    ASSERT_EQ(host.stream_rx(motor_rx, "MotorMode"), odx::Status::Ok);
    ASSERT_EQ(host.connect("127.0.0.1", dev1.tcp_port(), 0U, 2000U, true), odx::Status::Ok);

    auto ev = host.find_remote("ValvePos", odx::LinkKind::Param);
    ASSERT_TRUE(ev.has_value());
    EXPECT_EQ(ev->current_enum_label(), "CLOSED");
    EXPECT_EQ(host.param_set("ValvePos", "OPEN"), odx::Status::Ok);
    shared_cpp::Valve rv = shared_cpp::Valve::CLOSED;
    EXPECT_EQ(host.param_get("ValvePos", rv), odx::Status::Ok);
    EXPECT_EQ(rv, shared_cpp::Valve::OPEN);

    motor_tx.store(ODX_SM_FAULT, std::memory_order_release);
    for (int i = 0; i < 60; ++i) {
        (void)host.poll(5U);
        if (motor_rx.load(std::memory_order_acquire) == ODX_SM_FAULT) { break; }
    }
    EXPECT_EQ(motor_rx.load(std::memory_order_acquire), ODX_SM_FAULT);

    auto e = host.find_remote("Mode request", odx::LinkKind::Param);
    ASSERT_TRUE(e.has_value());
    EXPECT_TRUE(e->is_enum());
    EXPECT_EQ(e->enum_name, "DriveMode");
    ASSERT_EQ(e->enum_items.size(), 4U);
    EXPECT_EQ(e->current_enum_label(), "OFF");
    EXPECT_TRUE(e->enum_label(999).empty());
    EXPECT_NE(e->enum_label(999).data(), nullptr);

    auto pe = host.find_remote("Plain", odx::LinkKind::Param);
    ASSERT_TRUE(pe.has_value());
    EXPECT_FALSE(pe->is_enum());
    EXPECT_TRUE(pe->current_enum_label().empty());
    EXPECT_NE(pe->current_enum_label().data(), nullptr);

    EXPECT_EQ(host.param_set("Plain", "X"), odx::Status::InvalidArg);
    EXPECT_EQ(host.param_set("Mode request", "UNKNOWN_LABEL"), odx::Status::OutOfRange);
    EXPECT_EQ(host.param_set("Mode request", static_cast<const char *>(nullptr)), odx::Status::InvalidArg);
    EXPECT_EQ(host.param_set("NoSuch", "REGULATOR"), odx::Status::SchemaUnknown);

    EXPECT_EQ(host.param_set("Mode request", "REGULATOR"), odx::Status::Ok);
    EXPECT_EQ(mode_req.load(std::memory_order_acquire), custom_ns::DriveMode::REGULATOR);
    auto e2 = host.find_remote("Mode request", odx::LinkKind::Param);
    ASSERT_TRUE(e2.has_value());
    EXPECT_EQ(e2->current_enum_label(), "REGULATOR");

    mode_cur.store(custom_ns::DriveMode::REGULATOR, std::memory_order_release);
    std::optional<odx::LinkRemoteEntry> se;
    for (int i = 0; i < 60; ++i) {
        (void)host.poll(5U);
        se = host.find_remote("Mode active", odx::LinkKind::Stream);
        if (se && (se->current_enum_label() == "REGULATOR")) { break; }
    }
    ASSERT_TRUE(se.has_value());
    EXPECT_TRUE(se->is_enum());
    EXPECT_EQ(se->current_enum_label(), "REGULATOR");

    /* 0-RTT reconnect preserves enum schema without re-browsing */
    ASSERT_EQ(host.close(), odx::Status::Ok);
    ASSERT_EQ(host.connect("127.0.0.1", dev1.tcp_port(), 0U, 2000U, true), odx::Status::Ok);
    EXPECT_EQ(host.catalog_cache_hits(), 1U);
    auto e_rtt = host.find_remote("Mode request", odx::LinkKind::Param);
    ASSERT_TRUE(e_rtt.has_value());
    EXPECT_EQ(e_rtt->enum_name, "DriveMode");
    ASSERT_EQ(e_rtt->enum_items.size(), 4U);

    ASSERT_EQ(host.close(), odx::Status::Ok);
    stop1.store(true, std::memory_order_release);
    if (thr1.joinable()) { thr1.join(); }
    dev1.stop();

    /* Enum schema edit changes catalog_hash -> invalidates 0-RTT cache and refetches 0xFE01 */
    odx::SocketLink dev2(10U);
    std::atomic<shared_motor_mode_t> alt_req{ODX_SM_IDLE};
    ASSERT_EQ(dev2.param(alt_req, "Mode request"), odx::Status::Ok);
    ASSERT_EQ(dev2.listen("127.0.0.1", 0U), odx::Status::Ok);
    std::atomic<bool> stop2{false};
    std::thread thr2([&]() {
        while (!stop2.load(std::memory_order_acquire)) {
            (void)dev2.poll(2U);
        }
    });
    ASSERT_EQ(host.connect("127.0.0.1", dev2.tcp_port(), 0U, 2000U, true), odx::Status::Ok);
    EXPECT_EQ(host.catalog_cache_hits(), 1U);
    auto e_new = host.find_remote("Mode request", odx::LinkKind::Param);
    ASSERT_TRUE(e_new.has_value());
    EXPECT_EQ(e_new->enum_name, "shared_motor_mode_t");
    ASSERT_EQ(e_new->enum_items.size(), 3U);
    EXPECT_EQ(e_new->current_enum_label(), "ODX_SM_IDLE");

    EXPECT_EQ(host.close(), odx::Status::Ok);
    stop2.store(true, std::memory_order_release);
    if (thr2.joinable()) { thr2.join(); }
    dev2.stop();
}

TEST(EnumHostCpp, CrossAbiWidthConvertInvalidItemAndContradictoryRpcOpts) {
    /* Verify LinkValueTraits<T>::unbox converts mismatched int width and rejects invalid enum ordinals. */
    odx_link_val_t i64_valid{};
    i64_valid.type = static_cast<uint8_t>(odx::ValueType::I64);
    i64_valid.v.i64 = 2;
    custom_ns::DriveMode dm = custom_ns::DriveMode::OFF;
    EXPECT_EQ(odx::LinkValueTraits<custom_ns::DriveMode>::unbox(i64_valid, dm), odx::Status::Ok);
    EXPECT_EQ(dm, custom_ns::DriveMode::REGULATOR);

    odx_link_val_t u32_invalid{};
    u32_invalid.type = static_cast<uint8_t>(odx::ValueType::U32);
    u32_invalid.v.u32 = 99U;
    EXPECT_NE(odx::LinkValueTraits<custom_ns::DriveMode>::unbox(u32_invalid, dm), odx::Status::Ok);
    EXPECT_EQ(dm, custom_ns::DriveMode::REGULATOR);

    odx_link_val_t signed_valid{};
    signed_valid.type = static_cast<uint8_t>(odx::ValueType::I64);
    signed_valid.v.i64 = -10;
    custom_ns::SignedMini sm = custom_ns::SignedMini::ZERO;
    EXPECT_EQ(odx::LinkValueTraits<custom_ns::SignedMini>::unbox(signed_valid, sm), odx::Status::Ok);
    EXPECT_EQ(sm, custom_ns::SignedMini::NEG);

    /* Cross-width stream delivery: publisher sends U32 while subscriber binds std::atomic<DriveMode> (1 B). */
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);
    odx::Link<16U, 16U, 1024U, 512U> dev{};
    odx::Link<16U, 16U, 1024U, 512U> host{};
    ASSERT_EQ(dev.init(bus.dgram_io_a, &bus.ctx_a, bus.pipe_io_a, &bus.ctx_a, 1U, 101U, 2U), odx::Status::Ok);
    ASSERT_EQ(host.init(bus.dgram_io_b, &bus.ctx_b, bus.pipe_io_b, &bus.ctx_b, 2U, 202U, 1U), odx::Status::Ok);
    uint32_t wide_mode = 2U;
    std::atomic<custom_ns::DriveMode> narrow_rx{custom_ns::DriveMode::OFF};
    ASSERT_EQ(dev.stream(wide_mode, "ModeW"), odx::Status::Ok);
    ASSERT_EQ(host.stream_rx(narrow_rx, "ModeW"), odx::Status::Ok);

    odx::RpcOpts conflict{.sbo = true, .double_confirm = false};
    EXPECT_EQ(host.param_set("ModeW", 1U, conflict), odx::Status::InvalidArg);
    EXPECT_EQ(host.cmd_send("Reset", 0, conflict), odx::Status::InvalidArg);

    /* Deliver ModeW U32=2 to narrow_rx via dgram and verify receipt. */
    ASSERT_EQ(dev.push("ModeW", 2U, 10U), odx::Status::Ok);
    ASSERT_EQ(dev.poll(10U), odx::Status::Ok);
    std::array<uint8_t, ODX_MAX_FRAME_SIZE> wire{};
    uint16_t dlen = 0U;
    while (odx_mock_dgram_pop(&bus.dgram_a_to_b, wire.data(), &dlen)) {
        ASSERT_EQ(host.feed_dgram(std::span<const uint8_t>(wire.data(), dlen), 10U), odx::Status::Ok);
    }
    ASSERT_EQ(host.poll(10U), odx::Status::Ok);
    EXPECT_EQ(narrow_rx.load(), custom_ns::DriveMode::REGULATOR);

    odx::SocketLink sl(3U);
    EXPECT_EQ(sl.param_set("ModeW", 1U, conflict), odx::Status::InvalidArg);
    EXPECT_EQ(sl.param_set(1U, "READY", conflict), odx::Status::InvalidArg);
    EXPECT_EQ(sl.param_set("ModeW", "READY", conflict), odx::Status::InvalidArg);
    EXPECT_EQ(sl.cmd("Reset", 0, conflict), odx::Status::InvalidArg);
    EXPECT_EQ(sl.cmd_send("Reset", 0, conflict), odx::Status::InvalidArg);
}
#endif

} /* namespace */
