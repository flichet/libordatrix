/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include "ordatrix/odx_socket.hpp"

#include <atomic>
#include <cstring>
#include <limits>
#include <thread>
#include <vector>

namespace {

constexpr uint16_t kCmdStreamCfg = 0x0001U;
constexpr uint16_t kCmdSetPoint = 0x0010U;
constexpr uint16_t kCmdReject = 0xDEADU;

struct StreamCfg {
    uint16_t udp_port;

    ODX_FIELDS(StreamCfg, odx::field<1>("udp_port", &StreamCfg::udp_port))
};

struct DriveTelemetry {
    uint32_t seq;
    float torque_nm;
    float temp_c;
    uint16_t status_bits;

    ODX_FIELDS(DriveTelemetry, odx::field<1>("seq", &DriveTelemetry::seq),
               odx::field<2>("torque_nm", &DriveTelemetry::torque_nm), odx::field<3>("temp_c", &DriveTelemetry::temp_c),
               odx::field<4>("status_bits", &DriveTelemetry::status_bits, odx::FieldType::Bitmask))
};

struct DriveSetpoint {
    float target_torque;
    float max_current;
    bool enable;
    std::array<char, 12> profile;

    ODX_FIELDS(DriveSetpoint, odx::field<1>("target_torque", &DriveSetpoint::target_torque),
               odx::field<2>("max_current", &DriveSetpoint::max_current),
               odx::field<3>("enable", &DriveSetpoint::enable), odx::field<4>("profile", &DriveSetpoint::profile))
};

struct NodeApp {
    odx::SchemaDef<DriveTelemetry> schema{};
    uint16_t host_udp_port{0U};
    bool stream_requested{false};
    DriveSetpoint pending{};
    DriveSetpoint active{};
    uint32_t commit_cnt{0U};

    odx::Status on_schema_read(uint16_t sid, std::span<uint8_t> out, uint16_t &out_len) {
        if (sid != schema.schema_id) { return odx::Status::SchemaUnknown; }
        return schema.encode_cbor(out, out_len);
    }

    odx::Status on_cmd_exec(uint16_t cmd_id, std::span<const uint8_t> payload) {
        if (cmd_id == kCmdStreamCfg) {
            StreamCfg cfg{};
            odx::Status st = odx::decode_cbor(payload, cfg);
            if (odx::ok(st)) {
                host_udp_port = cfg.udp_port;
                stream_requested = true;
            }
            return st;
        }
        if (cmd_id == kCmdReject) { return odx::Status::Rejected; }
        return odx::Status::NotSupported;
    }

    odx::Status on_cmd_prepare(uint16_t cmd_id, std::span<const uint8_t> payload) {
        if (cmd_id != kCmdSetPoint) { return odx::Status::NotSupported; }
        DriveSetpoint sp{};
        odx::Status st = odx::decode_cbor(payload, sp);
        if (!odx::ok(st)) { return st; }
        if ((sp.max_current <= 0.0F) || (sp.max_current > 100.0F)) { return odx::Status::Rejected; }
        pending = sp;
        return odx::Status::Ok;
    }

    odx::Status on_cmd_commit(uint16_t cmd_id) {
        if (cmd_id != kCmdSetPoint) { return odx::Status::NotSupported; }
        active = pending;
        commit_cnt++;
        return odx::Status::Ok;
    }
};

TEST(SocketAdapter, RealLoopbackTelemetrySchemaAndSbo) {
    odx::SocketRuntime rt{};
    ASSERT_TRUE(rt.ok());
    ASSERT_NE(odx_sock_generate_boot_id(), 0U);

    odx::TcpListener listener{};
    ASSERT_TRUE(odx::ok(listener.listen("127.0.0.1", 0U, 4)));
    ASSERT_NE(listener.port(), 0U);

    std::atomic<bool> stop{false};
    std::atomic<bool> node_ok{true};
    NodeApp node_app{};
    odx::HostClient host(0x0100U);

    std::thread node_thread([&]() {
        odx::SocketPeer<8192U, 8192U, 4096U> node(1U, 0U, 0x0100U);
        if (!odx::ok(node.open_udp(node_app, "127.0.0.1", 0U))) {
            node_ok = false;
            return;
        }

        uint32_t start_ms = odx_sock_now_ms();
        odx_sock_tcp_t conn{};
        conn.fd = static_cast<intptr_t>(-1);
        while (!stop.load()) {
            if (odx::ok(listener.accept(conn))) { break; }
            if ((odx_sock_now_ms() - start_ms) >= 3000U) {
                node_ok = false;
                return;
            }
            (void)listener.wait(5U);
        }
        if (stop.load() || !odx::ok(node.attach_tcp(node_app, conn))) {
            odx_sock_tcp_close(&conn);
            if (!stop.load()) { node_ok = false; }
            return;
        }

        bool streamed = false;
        while (!stop.load()) {
            (void)node.poll(5U);
            if (!streamed && node_app.stream_requested && (node_app.host_udp_port != 0U)) {
                if (!odx::ok(node.set_udp_peer("127.0.0.1", node_app.host_udp_port))) {
                    node_ok = false;
                    break;
                }
                for (uint32_t i = 1U; i <= 5U; ++i) {
                    DriveTelemetry sample{i, 4.5F * static_cast<float>(i), 35.0F + static_cast<float>(i),
                                          static_cast<uint16_t>(0x0100U | i)};
                    (void)node.udp_tx().push(100U + i * 10U, sample);
                }
                (void)node.udp_tx().flush();
                streamed = true;
            }
        }
    });

    struct ScopeGuard {
        std::atomic<bool> &stop_ref;
        odx::HostClient &host_ref;
        odx::TcpListener &lst_ref;
        std::thread &worker_ref;
        ~ScopeGuard() {
            stop_ref.store(true);
            host_ref.close();
            lst_ref.close();
            if (worker_ref.joinable()) { worker_ref.join(); }
        }
    } guard{stop, host, listener, node_thread};

    ASSERT_TRUE(odx::ok(host.connect("127.0.0.1", listener.port(), 0U, 1U, 2000U)));
    EXPECT_NE(host.udp_local_port(), 0U);
    EXPECT_TRUE(host.is_connected());

    std::vector<DriveTelemetry> rx_samples{};
    host.on_telemetry<DriveTelemetry>([&](uint32_t, const DriveTelemetry &s) { rx_samples.push_back(s); });

    odx::SchemaView view{};
    ASSERT_TRUE(odx::ok(host.fetch_schema_sync(odx::schema_id_v<DriveTelemetry>, view, 2000U)));
    EXPECT_EQ(view.desc().schema_id, odx::schema_id_v<DriveTelemetry>);
    EXPECT_EQ(view.desc().field_count, 4U);

    odx::CmdResult res{};
    ASSERT_TRUE(odx::ok(host.exec_sync(kCmdStreamCfg, StreamCfg{host.udp_local_port()}, 2000U, &res)));
    EXPECT_TRUE(res.ok());

    uint32_t wait_start = odx_sock_now_ms();
    while ((rx_samples.size() < 5U) && ((odx_sock_now_ms() - wait_start) < 2000U)) {
        (void)host.poll(10U);
    }
    ASSERT_EQ(rx_samples.size(), 5U);
    EXPECT_EQ(rx_samples[0].seq, 1U);
    EXPECT_EQ(rx_samples[4].seq, 5U);
    EXPECT_FLOAT_EQ(rx_samples[4].torque_nm, 22.5F);

    DriveSetpoint good_sp{12.5F, 30.0F, true, {"torque"}};
    ASSERT_TRUE(odx::ok(host.exec_critical_sync(kCmdSetPoint, good_sp, 2000U, &res)));
    EXPECT_TRUE(res.ok());

    DriveSetpoint bad_sp{-5.0F, 999.0F, true, {"over"}};
    EXPECT_EQ(host.exec_critical_sync(kCmdSetPoint, bad_sp, 2000U, &res), odx::Status::Rejected);
    EXPECT_EQ(res.nack_reason, odx::NackReason::Rejected);

    EXPECT_EQ(host.exec_sync(kCmdReject, 2000U, &res), odx::Status::Rejected);
    EXPECT_EQ(res.nack_reason, odx::NackReason::Rejected);

    DriveSetpoint nan_sp{std::numeric_limits<float>::quiet_NaN(), 10.0F, false, {"nan"}};
    EXPECT_EQ(host.exec_critical_sync(kCmdSetPoint, nan_sp, 2000U, &res), odx::Status::NotFinite);

    stop = true;
    host.close();
    node_thread.join();

    EXPECT_TRUE(node_ok.load());
    EXPECT_EQ(node_app.commit_cnt, 1U);
    EXPECT_FLOAT_EQ(node_app.active.target_torque, 12.5F);
    EXPECT_STREQ(node_app.active.profile.data(), "torque");
}

TEST(SocketAdapter, PeerEofDisconnectDoesNotHangOrTriggerSigpipe) {
    odx::SocketRuntime rt{};
    ASSERT_TRUE(rt.ok());
    odx::TcpListener listener{};
    ASSERT_TRUE(odx::ok(listener.listen("127.0.0.1", 0U, 4)));
    const uint16_t port = listener.port();
    ASSERT_NE(port, 0U);

    std::atomic<bool> stop{false};
    std::atomic<bool> client_ready{false};
    std::atomic<bool> peer_closed{false};
    std::atomic<bool> second_closed{false};
    odx::HostClient host(0x0100U);

    std::thread srv([&]() {
        for (int idx = 0; idx < 2; ++idx) {
            odx_sock_tcp_t conn{};
            conn.fd = static_cast<intptr_t>(-1);
            uint32_t t0 = odx_sock_now_ms();
            while (!stop.load()) {
                if (odx::ok(listener.accept(conn))) { break; }
                if ((odx_sock_now_ms() - t0) >= 3000U) { return; }
                (void)listener.wait(5U);
            }
            if (stop.load()) {
                odx_sock_tcp_close(&conn);
                return;
            }
            if (idx == 0) {
                while (!stop.load() && !client_ready.load()) {
                    std::this_thread::yield();
                }
                odx_sock_tcp_close(&conn);
                peer_closed.store(true);
            } else {
                odx_sock_tcp_close(&conn);
                second_closed.store(true);
            }
        }
    });

    struct SrvGuard {
        std::atomic<bool> &stop_ref;
        odx::HostClient &host_ref;
        odx::TcpListener &lst_ref;
        std::thread &thr_ref;
        ~SrvGuard() {
            stop_ref.store(true);
            host_ref.close();
            lst_ref.close();
            if (thr_ref.joinable()) { thr_ref.join(); }
        }
    } guard{stop, host, listener, srv};

    ASSERT_TRUE(odx::ok(host.connect("127.0.0.1", port, 0U, 1U, 2000U)));
    client_ready.store(true);
    uint32_t w0 = odx_sock_now_ms();
    while (!peer_closed.load() && ((odx_sock_now_ms() - w0) < 2000U)) {
        std::this_thread::yield();
    }
    ASSERT_TRUE(peer_closed.load());

    odx::CmdResult res{};
    EXPECT_EQ(host.exec_sync(kCmdStreamCfg, 1000U, &res), odx::Status::Io);
    EXPECT_FALSE(host.is_connected());
    EXPECT_EQ(host.exec_critical_sync(kCmdSetPoint, 1000U, &res), odx::Status::Io);

    /* Direct raw TCP send against peer-closed socket must fail cleanly without SIGPIPE */
    odx_sock_tcp_t raw{};
    ASSERT_EQ(odx_sock_tcp_connect(&raw, "127.0.0.1", port, 2000U), ODX_OK);
    w0 = odx_sock_now_ms();
    while (!second_closed.load() && ((odx_sock_now_ms() - w0) < 2000U)) {
        std::this_thread::yield();
    }
    ASSERT_TRUE(second_closed.load());

    const uint8_t probe[16] = {0x4FU, 0x58U, 0x01U, 0x00U};
    int32_t sret = 0;
    for (int attempt = 0; attempt < 32; ++attempt) {
        (void)odx_sock_wait_readable(nullptr, &raw, 15U);
        sret = odx_sock_tcp_send(&raw, probe, sizeof(probe));
        if (sret < 0) { break; }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_EQ(sret, static_cast<int32_t>(ODX_ERR_IO));
    odx_sock_tcp_close(&raw);
}

TEST(SocketAdapter, NonBlockingConnectRefusedTwiceStaysFailed) {
    odx::SocketRuntime rt{};
    ASSERT_TRUE(rt.ok());
    odx::TcpListener listener{};
    ASSERT_TRUE(odx::ok(listener.listen("127.0.0.1", 0U, 4)));
    const uint16_t closed_port = listener.port();
    ASSERT_NE(closed_port, 0U);
    listener.close();

    odx_sock_tcp_t sock{};
    odx_status_t cst = odx_sock_tcp_connect(&sock, "127.0.0.1", closed_port, 0U);
    ASSERT_TRUE((cst == ODX_ERR_INCOMPLETE) || (cst == ODX_ERR_IO));
    if (cst == ODX_ERR_INCOMPLETE) {
        odx_status_t p1 = odx_sock_tcp_poll_connect(&sock, 5000U);
        EXPECT_NE(p1, ODX_OK);
        EXPECT_EQ(p1, ODX_ERR_IO);
    }
    EXPECT_EQ(odx_sock_tcp_poll_connect(&sock, 50U), ODX_ERR_IO);
    EXPECT_FALSE(odx_sock_tcp_is_connected(&sock));
    odx_sock_tcp_close(&sock);
}

TEST(SocketAdapter, FetchSchemaSyncUnknownReturnsNack) {
    odx::SocketRuntime rt{};
    ASSERT_TRUE(rt.ok());
    odx::TcpListener listener{};
    ASSERT_TRUE(odx::ok(listener.listen("127.0.0.1", 0U, 4)));

    std::atomic<bool> stop{false};
    NodeApp node_app{};
    odx::HostClient host(0x0100U);
    std::thread node_thread([&]() {
        odx::SocketPeer<4096U, 4096U, 2048U> node(1U, 0U, 0x0100U);
        odx_sock_tcp_t conn{};
        conn.fd = static_cast<intptr_t>(-1);
        uint32_t t0 = odx_sock_now_ms();
        while (!stop.load()) {
            if (odx::ok(listener.accept(conn))) { break; }
            if ((odx_sock_now_ms() - t0) >= 3000U) { return; }
            (void)listener.wait(5U);
        }
        if (stop.load() || !odx::ok(node.attach_tcp(node_app, conn))) {
            odx_sock_tcp_close(&conn);
            return;
        }
        while (!stop.load()) {
            (void)node.poll(5U);
        }
    });

    struct Guard {
        std::atomic<bool> &stop_ref;
        odx::HostClient &host_ref;
        odx::TcpListener &lst_ref;
        std::thread &thr_ref;
        ~Guard() {
            stop_ref.store(true);
            host_ref.close();
            lst_ref.close();
            if (thr_ref.joinable()) { thr_ref.join(); }
        }
    } guard{stop, host, listener, node_thread};

    ASSERT_TRUE(odx::ok(host.connect("127.0.0.1", listener.port(), 0U, 1U, 2000U)));
    odx::SchemaView view{};
    ASSERT_NE(odx::schema_id_v<DriveTelemetry>, 0x9999U);
    EXPECT_EQ(host.fetch_schema_sync(0x9999U, view, 1000U), odx::Status::SchemaUnknown);
}

} /* namespace */
