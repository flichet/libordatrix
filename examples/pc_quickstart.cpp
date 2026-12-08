/* SPDX-License-Identifier: Apache-2.0 */
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>

#include "ordatrix/odx_socket.hpp"

enum class DriveMode : uint8_t { IDLE = 0U, MANUAL_TARGET = 1U, REGULATOR = 2U };
ODX_ENUM(DriveMode, IDLE, MANUAL_TARGET, REGULATOR);

int main() {
    odx::SocketLink node(1U);
    std::atomic<int64_t> cmd_arg{0};
    std::atomic<float> kp{1.5F};
    std::atomic<float> temp_c{25.0F};
    std::atomic<DriveMode> cur_mode{DriveMode::IDLE};
    std::atomic<DriveMode> req_mode{DriveMode::IDLE};

    if (!odx::ok(node.param(kp, "kp", 0.0F, 20.0F, odx::Sbo)) || !odx::ok(node.param(req_mode, "mode_req")) ||
        !odx::ok(node.stream(temp_c, "temp_c", 0U)) || !odx::ok(node.stream(cur_mode, "cur_mode", odx::Reliable)) ||
        !odx::ok(node.set_unit("temp_c", odx::Unit::Celsius)) ||
        !odx::ok(node.cmd(
            "calibrate",
            [&](int64_t arg) {
                cmd_arg.store(arg, std::memory_order_release);
                return odx::Status::Ok;
            },
            odx::Sbo)) ||
        !odx::ok(node.listen_and_start("127.0.0.1", 0U))) {
        return 1;
    }

    odx::SocketLink host(2U);
    std::atomic<bool> got_stream{false};
    std::atomic<bool> got_log{false};
    std::atomic<float> last_temp{0.0F};
    std::atomic<DriveMode> rx_mode{DriveMode::IDLE};

    host.on_stream<float>("temp_c", [&](float val, uint32_t) {
        last_temp.store(val, std::memory_order_release);
        got_stream.store(true, std::memory_order_release);
    });
    host.on_log([&](odx::LogLevel, uint32_t, std::string_view msg) {
        if (msg == "calibration ok") { got_log.store(true, std::memory_order_release); }
    });
    if (!odx::ok(host.stream_rx(rx_mode, "cur_mode")) ||
        !odx::ok(host.connect_and_start("127.0.0.1", node.tcp_port()))) {
        node.stop();
        return 1;
    }

    for (const auto &e : host.remote_catalog()) {
        const auto lbl = e.current_enum_label();
        std::printf("entry id=%u kind=%u name=%s [%.*s]\n", static_cast<unsigned>(e.id), static_cast<unsigned>(e.kind),
                    e.name.c_str(), static_cast<int>(lbl.size()), lbl.data());
    }

    if (!odx::ok(host.set("kp", 4.25F))) {
        host.stop();
        node.stop();
        return 1;
    }
    const auto kp_res = host.get<float>("kp");
    float kp_local = 0.0F;
    if (!kp_res.ok() || !odx::ok(node.local_param_get("kp", kp_local)) || (std::fabs(kp_res.value - 4.25F) > 1e-4F) ||
        (std::fabs(kp_local - 4.25F) > 1e-4F) || !odx::ok(host.set("mode_req", "REGULATOR")) ||
        (req_mode.load(std::memory_order_acquire) != DriveMode::REGULATOR) || !odx::ok(host.call("calibrate", 7)) ||
        (cmd_arg.load(std::memory_order_acquire) != 7)) {
        host.stop();
        node.stop();
        return 1;
    }

    if (!odx::ok(node.push("temp_c", 36.5F)) || !odx::ok(node.push("cur_mode", DriveMode::REGULATOR)) ||
        !odx::ok(node.log("calibration ok"))) {
        host.stop();
        node.stop();
        return 1;
    }

    for (int i = 0;
         (i < 50) && (!got_stream.load(std::memory_order_acquire) || !got_log.load(std::memory_order_acquire) ||
                      (rx_mode.load(std::memory_order_acquire) != DriveMode::REGULATOR));
         ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    float cached_temp = 0.0F;
    bool ok_all = got_stream.load(std::memory_order_acquire) && got_log.load(std::memory_order_acquire) &&
                  (rx_mode.load(std::memory_order_acquire) == DriveMode::REGULATOR) &&
                  (std::fabs(last_temp.load(std::memory_order_acquire) - 36.5F) < 1e-4F) &&
                  odx::ok(host.stream_last("temp_c", cached_temp)) && (std::fabs(cached_temp - 36.5F) < 1e-4F);

    host.stop();
    node.stop();
    return ok_all ? 0 : 1;
}
