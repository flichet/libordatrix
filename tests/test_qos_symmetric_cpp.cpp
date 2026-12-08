/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "ordatrix/odx_amp_shm.hpp"
#include "ordatrix/odx_rs485.hpp"
#include "ordatrix/odx_serial.hpp"
#include "ordatrix/odx_socket.hpp"
#include "ordatrix/ordatrix.hpp"

namespace {

struct SimUartEp {
    std::vector<uint8_t> active_tx;
    std::vector<std::vector<uint8_t>> tx_history;
    bool de_high = false;
    bool dma_active = false;
    uint32_t now_ms = 100U;
};

void sim_set_de(void *ctx, bool de_high) { static_cast<SimUartEp *>(ctx)->de_high = de_high; }

odx_status_t sim_dma_start(void *ctx, const uint8_t *data, uint16_t len) {
    auto *ep = static_cast<SimUartEp *>(ctx);
    if (ep->dma_active || (len == 0U)) { return ODX_ERR_TX_BUSY; }
    ep->active_tx.assign(data, data + len);
    ep->tx_history.push_back(ep->active_tx);
    ep->dma_active = true;
    return ODX_OK;
}

uint32_t sim_now_ms(void *ctx) { return static_cast<const SimUartEp *>(ctx)->now_ms; }

struct EventHandler {
    std::atomic<uint32_t> stream_hits{0U};
    std::atomic<uint32_t> log_hits{0U};
    std::string last_log{};
    uint32_t last_tick{0U};
    float last_f32{0.0F};

    void on_stream(uint16_t, uint32_t tick_ms, const odx_link_val_t &v) {
        stream_hits.fetch_add(1U, std::memory_order_relaxed);
        last_tick = tick_ms;
        if (v.type == ODX_VAL_F32) { last_f32 = v.v.f32; }
    }
    void on_log(odx::LogLevel, uint32_t, std::string_view text) {
        log_hits.fetch_add(1U, std::memory_order_relaxed);
        last_log.assign(text.data(), text.size());
    }
};

struct SymWorkflowState {
    int32_t gain = 10;
    float fast_sig = 0.0F;
    float crit_sig = 0.0F;
    std::atomic<float> atomic_rx{0.0F};
    int64_t cmd_arg = 0;
};

template <typename NodeA, typename NodeB, typename PumpFn>
void verify_symmetric_workflow(NodeA &mcu, NodeB &host, SymWorkflowState &st, PumpFn &&pump) {
    ASSERT_EQ(mcu.param(st.gain, "gain", {.min = 0, .max = 100, .sbo = true}), odx::Status::Ok);
    ASSERT_EQ(mcu.stream(st.fast_sig, "fast", {.qos = odx::Qos::BestEffort}), odx::Status::Ok);
    ASSERT_EQ(mcu.stream(st.crit_sig, "crit", {.qos = odx::Qos::Reliable}), odx::Status::Ok);
    ASSERT_EQ(mcu.cmd("zero",
                      [&](int64_t arg) {
                          st.cmd_arg = arg;
                          return odx::Status::Ok;
                      },
                      {.sbo = true}),
              odx::Status::Ok);
    ASSERT_EQ(host.stream_rx(st.atomic_rx, "crit"), odx::Status::Ok);

    ASSERT_EQ(mcu.push("crit", 42.5), odx::Status::Ok); /* Clockless push + double -> float */
    ASSERT_EQ(mcu.log(odx::LogLevel::Warn, "fault_ok", odx::Qos::Reliable), odx::Status::Ok);
    pump([&]() { return st.atomic_rx.load(std::memory_order_acquire) == 42.5F; });
    EXPECT_FLOAT_EQ(st.atomic_rx.load(std::memory_order_acquire), 42.5F);

    float out_v = 0.0F;
    uint32_t out_tick = 0U;
    ASSERT_EQ(host.stream_last("crit", out_v, &out_tick), odx::Status::Ok);
    EXPECT_FLOAT_EQ(out_v, 42.5F);

    /* Explicit sbo=false must be rejected on SBO param; omitted sbo auto-upgrades cleanly */
    odx::CmdResult fail_res{};
    bool fail_done = false;
    ASSERT_EQ(host.param_set("gain", 66,
                             [&](const odx::CmdResult &r) {
                                 fail_res = r;
                                 fail_done = true;
                             },
                             {.sbo = false}),
              odx::Status::Ok);
    pump([&]() { return fail_done; });
    ASSERT_TRUE(fail_done);
    EXPECT_EQ(fail_res.status, odx::Status::SboNotArmed);

    odx::CmdResult p_res{};
    bool p_done = false;
    ASSERT_EQ(host.param_set("gain", 77,
                             [&](const odx::CmdResult &r) {
                                 p_res = r;
                                 p_done = true;
                             }),
              odx::Status::Ok);
    pump([&]() { return p_done; });
    ASSERT_TRUE(p_done);
    EXPECT_EQ(p_res.status, odx::Status::Ok);
    EXPECT_EQ(st.gain, 77);

    odx::CmdResult c_res{};
    bool c_done = false;
    ASSERT_EQ(host.cmd_send("zero", 99,
                            [&](const odx::CmdResult &r) {
                                c_res = r;
                                c_done = true;
                            }),
              odx::Status::Ok);
    pump([&]() { return c_done; });
    ASSERT_TRUE(c_done);
    EXPECT_EQ(c_res.status, odx::Status::Ok);
    EXPECT_EQ(st.cmd_arg, 99);
}

TEST(QosSymmetricCpp, SocketLinkDgramOver100PlusReliableAndSbo) {
    odx::SocketLinkOptions srv_o{};
    srv_o.node_id = 1U;
    srv_o.boot_id = 0x101U;
    srv_o.enable_udp = true;
    srv_o.auto_worker = false;

    odx::SocketLinkOptions cli_o = srv_o;
    cli_o.node_id = 2U;
    cli_o.boot_id = 0x202U;
    cli_o.auto_worker = true;

    odx::SocketLink srv(srv_o);
    odx::SocketLink cli(cli_o);

    std::atomic<int32_t> kp{10};
    std::atomic<float> ki{2.5F};
    std::atomic<float> fast_v{0.0F};
    std::atomic<float> crit_v{0.0F};
    std::atomic<float> cli_rx_crit{0.0F};
    std::atomic<float> cli_adhoc_rx{0.0F};
    std::atomic<int64_t> cal_arg{0};
    std::atomic<uint32_t> log_hits{0U};

    ASSERT_EQ(srv.param(kp, "kp", {.min = 0, .max = 100, .sbo = true}), odx::Status::Ok);
    ASSERT_EQ(srv.param(ki, "ki"), odx::Status::Ok);
    ASSERT_EQ(srv.stream(fast_v, "fast", {.qos = odx::Qos::BestEffort}), odx::Status::Ok);
    ASSERT_EQ(srv.stream(crit_v, "crit", {.qos = odx::Qos::Reliable}), odx::Status::Ok);
    ASSERT_EQ(srv.cmd("calibrate",
                      [&](int64_t arg) {
                          cal_arg.store(arg, std::memory_order_release);
                          return odx::Status::Ok;
                      },
                      {.sbo = true}),
              odx::Status::Ok);

    cli.on_log([&](odx::LogLevel, uint32_t, std::string_view text) {
        if (text == "rel_alarm") { log_hits.fetch_add(1U, std::memory_order_release); }
    });
    ASSERT_EQ(cli.stream_rx(cli_rx_crit, "crit"), odx::Status::Ok);
    ASSERT_EQ(cli.stream_rx(cli_adhoc_rx, "adhoc_sig"), odx::Status::Ok);

    ASSERT_EQ(srv.listen_and_start("127.0.0.1", 0U, 0U), odx::Status::Ok);
    const uint16_t lport = srv.tcp_port();
    ASSERT_NE(lport, 0U);
    ASSERT_EQ(cli.connect("127.0.0.1", lport, 0U, 3000U, true), odx::Status::Ok);

    ASSERT_FALSE(cli.remote_catalog().empty());
    const auto kp_e = cli.find_remote("kp", odx::LinkKind::Param);
    const auto ki_e = cli.find_remote("ki", odx::LinkKind::Param);
    const auto fast_e = cli.find_remote("fast", odx::LinkKind::Stream);
    const auto crit_e = cli.find_remote("crit", odx::LinkKind::Stream);
    const auto cal_e = cli.find_remote("calibrate", odx::LinkKind::Cmd);
    ASSERT_TRUE(kp_e.has_value() && ki_e.has_value() && fast_e.has_value() && crit_e.has_value() && cal_e.has_value());
    EXPECT_TRUE(kp_e->is_sbo());
    EXPECT_FALSE(fast_e->is_reliable());
    EXPECT_EQ(fast_e->qos(), odx::Qos::BestEffort);
    EXPECT_TRUE(crit_e->is_reliable());
    EXPECT_EQ(crit_e->qos(), odx::Qos::Reliable);
    int32_t kp_init = 0;
    float ki_init = 0.0F;
    float miss_f = 0.0F;
    int32_t miss_c = 0;
    EXPECT_EQ(kp_e->val_as<int32_t>(kp_init), odx::Status::Ok);
    EXPECT_EQ(kp_init, 10);
    EXPECT_DOUBLE_EQ(kp_e->val_f64(-1.0), -1.0);
    EXPECT_EQ(ki_e->val_as<float>(ki_init), odx::Status::Ok);
    EXPECT_FLOAT_EQ(ki_init, 2.5F);
    EXPECT_DOUBLE_EQ(ki_e->val_f64(), 2.5);
    EXPECT_DOUBLE_EQ(fast_e->val_f64(-9.0), -9.0);
    EXPECT_EQ(fast_e->val_as<float>(miss_f), odx::Status::CborMissing);
    EXPECT_DOUBLE_EQ(cal_e->val_f64(-7.0), -7.0);
    EXPECT_EQ(cal_e->val_as<int32_t>(miss_c), odx::Status::CborMissing);

    for (uint32_t i = 1U; i <= 115U; ++i) {
        ASSERT_EQ(srv.push("fast", static_cast<float>(i), 2000U + i, odx::Qos::BestEffort), odx::Status::Ok);
    }
    ASSERT_EQ(srv.push("crit", 73.5F, odx::Qos::Reliable), odx::Status::Ok); /* Clockless 3-arg Qos push */
    ASSERT_EQ(srv.push("adhoc_sig", 12.5F), odx::Status::Ok);                /* Ad-hoc name_id push fallback */
    ASSERT_EQ(srv.log(odx::LogLevel::Error, "rel_alarm", odx::Qos::Reliable), odx::Status::Ok);

    auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(3000);
    while ((cli_rx_crit.load(std::memory_order_acquire) != 73.5F ||
            cli_adhoc_rx.load(std::memory_order_acquire) != 12.5F || log_hits.load(std::memory_order_acquire) < 1U) &&
           (std::chrono::steady_clock::now() < dl)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    EXPECT_FLOAT_EQ(cli_rx_crit.load(std::memory_order_acquire), 73.5F);
    EXPECT_FLOAT_EQ(cli_adhoc_rx.load(std::memory_order_acquire), 12.5F);
    EXPECT_EQ(log_hits.load(std::memory_order_acquire), 1U);

    ASSERT_EQ(cli.param_set("kp", 55), odx::Status::Ok);
    EXPECT_EQ(kp.load(std::memory_order_acquire), 55);
    ASSERT_EQ(cli.cmd("calibrate", 321), odx::Status::Ok);
    EXPECT_EQ(cal_arg.load(std::memory_order_acquire), 321);

    cli.stop();
    srv.stop();
}

TEST(QosSymmetricCpp, Rs422NodeMixedOxAqUnderNoiseAndScenario1) {
    const odx_rs485_hw_t hw{sim_set_de, sim_dma_start, sim_now_ms, nullptr};
    SimUartEp ep1{}, ep2{};
    EventHandler h2{};

    odx::Rs422NodeOptions o1{};
    o1.node_id = 1U;
    o1.boot_id = 11U;
    o1.peer_node_id = 2U;
    o1.hw = &hw;
    o1.hw_ctx = &ep1;
    o1.arq_initial_rto_ms = 25U;
    o1.arq_min_rto_ms = 15U;
    o1.arq_ack_delay_ms = 0U;

    odx::Rs422NodeOptions o2 = o1;
    o2.node_id = 2U;
    o2.boot_id = 22U;
    o2.peer_node_id = 1U;
    o2.hw = nullptr;

    SymWorkflowState st{};
    odx::Rs422Node<> mcu(o1), host{};
    ASSERT_NE(mcu.raw()->has_pipe, false);
    ASSERT_EQ(host.init(hw, &ep2, h2, o2), odx::Status::Ok);

    uint32_t clk = 100U;
    uint32_t aq_pkt_idx = 0U;
    auto pump = [&](auto &&pred) {
        for (int step = 0; step < 80 && !pred(); ++step) {
            clk += 10U;
            ep1.now_ms = ep2.now_ms = clk;
            if (ep1.dma_active) {
                auto wire = ep1.active_tx;
                ep1.dma_active = false;
                EXPECT_EQ(mcu.on_uart_tc(clk), odx::Status::Ok);
                if ((wire.size() >= 10U) && (wire[0] == 'A') && (++aq_pkt_idx == 2U)) {
                    wire[6] ^= 0x5AU; /* Corrupt second ARQ packet once */
                }
                EXPECT_EQ(host.on_uart_rx(wire), odx::Status::Ok);
            }
            if (ep2.dma_active) {
                auto wire = ep2.active_tx;
                ep2.dma_active = false;
                EXPECT_EQ(host.on_uart_tc(clk), odx::Status::Ok);
                EXPECT_EQ(mcu.on_uart_rx(wire), odx::Status::Ok);
            }
            EXPECT_EQ(mcu.poll(clk), odx::Status::Ok);
            EXPECT_EQ(host.poll(clk), odx::Status::Ok);
        }
    };

    verify_symmetric_workflow(mcu, host, st, pump);
    EXPECT_GE(h2.log_hits.load(std::memory_order_relaxed), 1U);
    EXPECT_GE(mcu.arq().stats().data_retx_timeout + mcu.arq().stats().data_retx_fast_sack, 1U);
}

TEST(QosSymmetricCpp, Rs485MasterSlaveEventPushRetryDedupAndScenario2) {
    const odx_rs485_hw_t hw{sim_set_de, sim_dma_start, sim_now_ms, nullptr};
    SimUartEp epm{}, eps{};
    EventHandler hm{};

    odx::Rs485NodeOptions om{};
    om.mode = ODX_RS485_MODE_RS485_MASTER;
    om.node_id = 10U;
    om.boot_id = 100U;
    om.peer_node_id = 1U;
    om.link.pipe_req_timeout_ms = 40U;
    om.echo_suppress = true;

    odx::Rs485NodeOptions os{};
    os.mode = ODX_RS485_MODE_RS485_SLAVE;
    os.node_id = 1U;
    os.boot_id = 200U;
    os.peer_node_id = 10U;
    os.hw = &hw;
    os.hw_ctx = &eps;
    os.link.pipe_req_timeout_ms = 40U;
    os.echo_suppress = true;

    SymWorkflowState st{};
    odx::Rs485Node<> master{}, slave(os);
    ASSERT_EQ(master.init(hw, &epm, hm, om), odx::Status::Ok);

    std::atomic<int32_t> aparam{12};
    ASSERT_EQ(slave.param(aparam, "aparam", {.min = 0, .max = 50, .sbo = true}), odx::Status::Ok);

    bool drop_master_ack_once = false;
    bool drop_slave_event_once = false;
    uint32_t clk = 100U;
    auto pump = [&](auto &&pred) {
        for (int step = 0; step < 120 && !pred(); ++step) {
            clk += 5U;
            epm.now_ms = eps.now_ms = clk;
            if (epm.dma_active) {
                auto wire = epm.active_tx;
                epm.dma_active = false;
                EXPECT_EQ(master.on_uart_tc(clk), odx::Status::Ok);
                EXPECT_EQ(master.on_uart_rx(wire), odx::Status::Ok);
                if (drop_master_ack_once && (wire.size() >= 4U) && (wire[3] == ODX_MSG_ACK)) {
                    drop_master_ack_once = false;
                } else {
                    EXPECT_EQ(slave.on_uart_rx(wire), odx::Status::Ok);
                }
            }
            if (eps.dma_active) {
                auto wire = eps.active_tx;
                eps.dma_active = false;
                EXPECT_EQ(slave.on_uart_tc(clk), odx::Status::Ok);
                EXPECT_EQ(slave.on_uart_rx(wire), odx::Status::Ok);
                if (drop_slave_event_once && (wire.size() >= 8U) && (wire[3] == ODX_MSG_CMD_EXEC) &&
                    (wire[6] == 0x03U) && (wire[7] == 0xFFU)) {
                    drop_slave_event_once = false;
                } else {
                    EXPECT_EQ(master.on_uart_rx(wire), odx::Status::Ok);
                }
            }
            EXPECT_EQ(master.poll(clk), odx::Status::Ok);
            EXPECT_EQ(slave.poll(clk), odx::Status::Ok);
        }
    };

    drop_master_ack_once = true;
    verify_symmetric_workflow(slave, master, st, pump);
    EXPECT_EQ(hm.stream_hits.load(std::memory_order_relaxed), 1U);
    EXPECT_EQ(hm.log_hits.load(std::memory_order_relaxed), 1U);
    EXPECT_GE(master.raw()->session.stats.idempotent_hits, 1U);

    /* Drop outbound EVENT_PUSH(0xFF03) on RS-485 bus: slave must retry cleanly + test atomic param */
    drop_slave_event_once = true;
    ASSERT_EQ(slave.push("crit", 55.5F), odx::Status::Ok);
    float rx_crit2 = 0.0F;
    pump([&]() { return (master.stream_last("crit", rx_crit2) == odx::Status::Ok) && (rx_crit2 == 55.5F); });
    EXPECT_FLOAT_EQ(rx_crit2, 55.5F);
    EXPECT_EQ(hm.stream_hits.load(std::memory_order_relaxed), 2U);

    bool ap_done = false;
    odx::CmdResult ap_res{};
    ASSERT_EQ(master.param_set("aparam", 39,
                               [&](const odx::CmdResult &r) {
                                   ap_res = r;
                                   ap_done = true;
                               }),
              odx::Status::Ok);
    pump([&]() { return ap_done; });
    ASSERT_TRUE(ap_done);
    EXPECT_EQ(ap_res.status, odx::Status::Ok);
    EXPECT_EQ(aparam.load(std::memory_order_acquire), 39);
}

TEST(QosSymmetricCpp, AmpShmAndSerialSymmetricScenarioParity) {
    alignas(64) std::array<uint8_t, 8192> sram{};
    ASSERT_EQ(odx::AmpShmEndpoint::format(sram.data(), static_cast<uint32_t>(sram.size())), odx::Status::Ok);

    SymWorkflowState st{};
    odx::AmpShmLink<> a{}, b{};
    odx::AmpShmLinkOptions ao{};
    ao.req_timeout_ms = 500U;
    ASSERT_EQ(a.init(sram.data(), static_cast<uint32_t>(sram.size()), ODX_AMP_ROLE_CORE0, 1U, 10U, ao),
              odx::Status::Ok);
    ASSERT_EQ(b.init(sram.data(), static_cast<uint32_t>(sram.size()), ODX_AMP_ROLE_CORE1, 2U, 20U, ao),
              odx::Status::Ok);

    uint32_t clk = 10U;
    verify_symmetric_workflow(a, b, st, [&](auto &&pred) {
        for (int step = 0; step < 30 && !pred(); ++step) {
            clk += 2U;
            EXPECT_EQ(a.poll(clk), odx::Status::Ok);
            EXPECT_EQ(b.poll(clk), odx::Status::Ok);
        }
    });

    odx_serial_port_t pa{}, pb{};
    ASSERT_EQ(odx_serial_open_pair(&pa, &pb), ODX_OK);
    odx::SerialLinkOptions sa_o{}, sb_o{};
    sa_o.node_id = 1U;
    sa_o.boot_id = 31U;
    sb_o.node_id = 2U;
    sb_o.boot_id = 32U;
    sb_o.auto_worker = false;
    odx::SerialLink sa(sa_o), sb(sb_o);

    std::atomic<int32_t> sp_gain{5};
    std::atomic<float> sp_crit{0.0F};
    std::atomic<float> sb_rx{0.0F};
    ASSERT_EQ(sa.param(sp_gain, "gain", {.min = 0, .max = 50, .sbo = true}), odx::Status::Ok);
    ASSERT_EQ(sa.stream(sp_crit, "crit", {.qos = odx::Qos::Reliable}), odx::Status::Ok);
    ASSERT_EQ(sb.stream_rx(sb_rx, "crit"), odx::Status::Ok);

    ASSERT_EQ(sa.attach_and_start(&pa, 2000U, false), odx::Status::Ok);
    ASSERT_EQ(sb.attach_and_start(&pb, 2000U, true), odx::Status::Ok);

    ASSERT_EQ(sa.push("crit", 19.75), odx::Status::Ok);
    auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
    while ((sb_rx.load(std::memory_order_acquire) != 19.75F) && (std::chrono::steady_clock::now() < dl)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    EXPECT_FLOAT_EQ(sb_rx.load(std::memory_order_acquire), 19.75F);
    ASSERT_EQ(sb.param_set("gain", 33), odx::Status::Ok);
    EXPECT_EQ(sp_gain.load(std::memory_order_acquire), 33);

    sb.stop();
    sa.stop();
}

} // namespace
