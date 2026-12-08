/* SPDX-License-Identifier: Apache-2.0 */
#ifndef _WIN32
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#endif

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#if !defined(MAP_ANONYMOUS) && defined(MAP_ANON)
#define MAP_ANONYMOUS MAP_ANON
#endif
#endif

#include "ordatrix/odx_amp_shm.h"
#include "ordatrix/odx_socket.h"
#include "ordatrix/odx_socket.hpp"

namespace {

class SharedShmRegion {
public:
    explicit SharedShmRegion(size_t bytes) : size_(bytes) {
#ifdef _WIN32
        mapping_ =
            CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0U, static_cast<DWORD>(bytes), nullptr);
        if (mapping_ != nullptr) { ptr_ = MapViewOfFile(mapping_, FILE_MAP_ALL_ACCESS, 0U, 0U, bytes); }
#else
        void *p = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
        if (p != MAP_FAILED) { ptr_ = p; }
#endif
    }

    SharedShmRegion(const SharedShmRegion &) = delete;
    SharedShmRegion &operator=(const SharedShmRegion &) = delete;

    ~SharedShmRegion() {
#ifdef _WIN32
        if (ptr_ != nullptr) { (void)UnmapViewOfFile(ptr_); }
        if (mapping_ != nullptr) { (void)CloseHandle(mapping_); }
#else
        if (ptr_ != nullptr) { (void)munmap(ptr_, size_); }
#endif
    }

    void *ptr() noexcept { return ptr_; }
    uint32_t size() const noexcept { return static_cast<uint32_t>(size_); }

private:
#ifdef _WIN32
    HANDLE mapping_{nullptr};
#endif
    void *ptr_{nullptr};
    size_t size_{0U};
};

class BridgeSockGuard {
public:
    BridgeSockGuard() noexcept : ok_(odx_sock_runtime_init() == ODX_OK) {}
    BridgeSockGuard(const BridgeSockGuard &) = delete;
    BridgeSockGuard &operator=(const BridgeSockGuard &) = delete;
    ~BridgeSockGuard() {
        if (ok_) { odx_sock_runtime_shutdown(); }
    }
    bool ok() const noexcept { return ok_; }

private:
    bool ok_{false};
};

class ThreadStopJoinGuard {
public:
    ThreadStopJoinGuard(std::atomic<bool> &stop_bridge, std::thread &bridge, std::atomic<bool> &stop_rt,
                        std::thread &rt) noexcept
        : stop_bridge_(stop_bridge), bridge_(bridge), stop_rt_(stop_rt), rt_(rt) {}
    ThreadStopJoinGuard(const ThreadStopJoinGuard &) = delete;
    ThreadStopJoinGuard &operator=(const ThreadStopJoinGuard &) = delete;
    ~ThreadStopJoinGuard() { finish(); }

    void finish() noexcept {
        stop_bridge_.store(true, std::memory_order_release);
        if (bridge_.joinable()) { bridge_.join(); }
        stop_rt_.store(true, std::memory_order_release);
        if (rt_.joinable()) { rt_.join(); }
    }

private:
    std::atomic<bool> &stop_bridge_;
    std::thread &bridge_;
    std::atomic<bool> &stop_rt_;
    std::thread &rt_;
};

uint32_t now_tick_ms() noexcept {
    using clock = std::chrono::steady_clock;
    static const clock::time_point t0 = clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - t0).count();
    return static_cast<uint32_t>(ms);
}

uint32_t shm_tick_cb(void *) { return now_tick_ms(); }

struct RtDriveState {
    float pwm_duty{15.0F};
    float phase_current_a{0.0F};
    uint32_t seen_peer_boot_id{0U};
    std::atomic<bool> drive_enabled{false};
};

odx_status_t on_enable_drive_cmd(void *ctx, int64_t arg) {
    auto *st = static_cast<RtDriveState *>(ctx);
    st->phase_current_a = (arg != 0) ? 18.75F : 0.0F;
    st->drive_enabled.store(arg != 0, std::memory_order_release);
    return ODX_OK;
}

bool forward_all_tcp(odx_sock_tcp_t *tcp, const uint8_t *buf, size_t len, const std::atomic<bool> &stop) {
    size_t off = 0U;
    while ((off < len) && !stop.load(std::memory_order_acquire)) {
        size_t chunk = ((len - off) > 1024U) ? 1024U : (len - off);
        int32_t wr = odx_sock_tcp_send(tcp, buf + off, static_cast<uint16_t>(chunk));
        if (wr < 0) { return false; }
        if (wr == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        off += static_cast<size_t>(wr);
    }
    return off == len;
}

bool forward_all_shm(odx_amp_shm_ep_t *ep, const uint8_t *buf, size_t len, const std::atomic<bool> &stop) {
    size_t off = 0U;
    while ((off < len) && !stop.load(std::memory_order_acquire)) {
        size_t chunk = ((len - off) > 1024U) ? 1024U : (len - off);
        int32_t wr = odx_amp_shm_write(ep, buf + off, static_cast<uint16_t>(chunk));
        if (wr < 0) { return false; }
        if (wr == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        off += static_cast<size_t>(wr);
    }
    return off == len;
}

} /* namespace */

int main() {
    constexpr uint32_t kShmBytes = 16384U;
    constexpr uint32_t kCore0BootId = 0xA001U;
    constexpr uint32_t kClientBootId = 0xB001U;
    SharedShmRegion shm(kShmBytes);
    if ((shm.ptr() == nullptr) || (odx_amp_shm_format(shm.ptr(), shm.size()) != ODX_OK)) { return 1; }

    std::atomic<bool> stop_rt{false};
    std::atomic<bool> stop_bridge{false};
    std::atomic<bool> rt_ready{false};
    std::atomic<bool> init_failed{false};
    std::atomic<uint16_t> bridge_port{0U};
    RtDriveState rt_state{};

    /* Thread 1: Simulated real-time Cortex-M Core 0 running pure C11 odx_link_t over AMP SHM */
    std::thread rt_thread([&]() {
        odx_amp_shm_ops_t ops{};
        ops.get_tick_ms = &shm_tick_cb;
        odx_amp_shm_ep_t ep0{};
        if (odx_amp_shm_attach(&ep0, shm.ptr(), shm.size(), ODX_AMP_ROLE_CORE0, &ops) != ODX_OK) {
            init_failed.store(true, std::memory_order_release);
            return;
        }

        const odx_pipe_io_t pio = odx_amp_shm_make_pipe_io(&ep0);
        uint8_t dtx[512]{}, rx[1024]{}, tx[1024]{};
        odx_link_entry_t entries[8]{};
        odx_link_cfg_t cfg{};
        odx_link_cfg_init(&cfg, 1U, kCore0BootId);
        cfg.pipe_io = &pio;
        cfg.pipe_io_ctx = &ep0;
        cfg.dgram_tx_buf = dtx;
        cfg.dgram_tx_buf_cap = static_cast<uint16_t>(sizeof(dtx));
        cfg.pipe_rx_buf = rx;
        cfg.pipe_rx_buf_cap = sizeof(rx);
        cfg.pipe_tx_buf = tx;
        cfg.pipe_tx_buf_cap = sizeof(tx);
        cfg.pipe_max_frame = 512U;
        cfg.entries = entries;
        cfg.entries_cap = 8U;
        cfg.expected_node_id = 2U;

        odx_link_t rt_link{};
        if ((odx_link_init(&rt_link, &cfg) != ODX_OK) ||
            (odx_link_param_bind_f32(&rt_link, 1U, "pwm_duty", &rt_state.pwm_duty, 0.0F, 100.0F, ODX_ACCESS_RW_SBO) !=
             ODX_OK) ||
            (odx_link_stream_bind_f32(&rt_link, 2U, "phase_current_a", &rt_state.phase_current_a, 0U) != ODX_OK) ||
            (odx_link_cmd_bind(&rt_link, 3U, "enable_drive", &on_enable_drive_cmd, &rt_state, ODX_ACCESS_RW_SBO) !=
             ODX_OK)) {
            init_failed.store(true, std::memory_order_release);
            odx_amp_shm_detach(&ep0);
            return;
        }

        rt_ready.store(true, std::memory_order_release);
        bool stream_sent = false;
        while (!stop_rt.load(std::memory_order_acquire)) {
            (void)odx_amp_shm_step(&ep0, &rt_link, now_tick_ms());
            if (!stream_sent && rt_state.drive_enabled.load(std::memory_order_acquire)) {
                if ((odx_link_stream_f32(&rt_link, 2U, rt_state.phase_current_a, now_tick_ms()) == ODX_OK) &&
                    (odx_link_stream_flush(&rt_link) == ODX_OK)) {
                    stream_sent = true;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        rt_state.seen_peer_boot_id = rt_link.session.has_peer ? rt_link.session.peer_boot_id : 0U;
        odx_amp_shm_detach(&ep0);
    });

    /* Thread 2: Simulated Cortex-A Core 1 transparent AMP SHM <-> TCP gateway */
    std::thread bridge_thread([&]() {
        BridgeSockGuard sock_rt;
        if (!sock_rt.ok()) {
            init_failed.store(true, std::memory_order_release);
            return;
        }
        odx_amp_shm_ep_t ep1{};
        if (odx_amp_shm_attach(&ep1, shm.ptr(), shm.size(), ODX_AMP_ROLE_CORE1, nullptr) != ODX_OK) {
            init_failed.store(true, std::memory_order_release);
            return;
        }
        odx_sock_tcp_listener_t lst{};
        lst.fd = -1;
        if (odx_sock_tcp_listen(&lst, "127.0.0.1", 0U, 1) != ODX_OK) {
            init_failed.store(true, std::memory_order_release);
            odx_amp_shm_detach(&ep1);
            return;
        }
        bridge_port.store(odx_sock_tcp_listener_port(&lst), std::memory_order_release);

        odx_sock_tcp_t conn{};
        conn.fd = -1;
        while (!stop_bridge.load(std::memory_order_acquire)) {
            if ((odx_sock_tcp_listener_wait(&lst, 5U) == ODX_OK) && (odx_sock_tcp_accept(&lst, &conn) == ODX_OK)) {
                break;
            }
        }

        uint8_t buf[1024]{};
        while (!stop_bridge.load(std::memory_order_acquire) && conn.is_open) {
            bool moved = false;
            size_t got = 0U;
            if ((odx_amp_shm_read(&ep1, buf, sizeof(buf), &got) == ODX_OK) && (got > 0U)) {
                if (!forward_all_tcp(&conn, buf, got, stop_bridge)) { break; }
                moved = true;
            }
            got = 0U;
            odx_status_t rst = odx_sock_tcp_recv(&conn, buf, sizeof(buf), &got);
            if (rst == ODX_OK) {
                if (got > 0U) {
                    if (!forward_all_shm(&ep1, buf, got, stop_bridge)) { break; }
                    moved = true;
                }
            } else {
                break;
            }
            if (!moved) { (void)odx_sock_wait_io(nullptr, &conn, false, 2U); }
        }

        odx_sock_tcp_close(&conn);
        odx_sock_tcp_listener_close(&lst);
        odx_amp_shm_detach(&ep1);
    });

    ThreadStopJoinGuard join_guard(stop_bridge, bridge_thread, stop_rt, rt_thread);

    for (int i = 0; (i < 500) && !init_failed.load(std::memory_order_acquire) &&
                    (!rt_ready.load(std::memory_order_acquire) || (bridge_port.load(std::memory_order_acquire) == 0U));
         ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    bool client_ok = false;
    uint16_t seen_catalog_cnt = 0U;
    float duty_rb = 0.0F;
    std::atomic<bool> got_current{false};
    std::atomic<float> current_val{0.0F};
    if (!init_failed.load(std::memory_order_acquire) && rt_ready.load(std::memory_order_acquire) &&
        (bridge_port.load(std::memory_order_acquire) != 0U)) {
        odx::SocketLinkOptions opts{};
        opts.enable_udp = false;
        opts.max_frame_size = 512U;
        opts.expected_node_id = 1U;
        odx::SocketLink client(2U, kClientBootId, opts);

        client.on_stream<float>("phase_current_a", [&](float v, uint32_t) {
            current_val.store(v, std::memory_order_release);
            got_current.store(true, std::memory_order_release);
        });

        if (odx::ok(
                client.connect_and_start("127.0.0.1", bridge_port.load(std::memory_order_acquire), 0U, 2000U, true))) {
            seen_catalog_cnt = client.remote_hello().catalog_count;
            if ((client.remote_hello().node_id == 1U) && (seen_catalog_cnt == 3U) &&
                odx::ok(client.param_set("pwm_duty", 42.5F)) && odx::ok(client.param_get("pwm_duty", duty_rb)) &&
                odx::ok(client.cmd("enable_drive", 1))) {
                for (int i = 0; (i < 200) && !got_current.load(std::memory_order_acquire); ++i) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                client_ok = got_current.load(std::memory_order_acquire) && (std::fabs(duty_rb - 42.5F) < 1e-4F) &&
                            (std::fabs(current_val.load(std::memory_order_acquire) - 18.75F) < 1e-4F);
            }
        }
        client.stop();
    }

    join_guard.finish();
    bool ok_all = client_ok && !init_failed.load(std::memory_order_acquire) && (seen_catalog_cnt == 3U) &&
                  (rt_state.seen_peer_boot_id == kClientBootId) && (std::fabs(rt_state.pwm_duty - 42.5F) < 1e-4F) &&
                  (std::fabs(rt_state.phase_current_a - 18.75F) < 1e-4F) &&
                  rt_state.drive_enabled.load(std::memory_order_acquire);

    std::printf("amp_linux_bridge: ok=%d peer_boot=0x%04X pwm_duty=%.2f current=%.2f enabled=%d\n", ok_all ? 1 : 0,
                rt_state.seen_peer_boot_id, static_cast<double>(rt_state.pwm_duty),
                static_cast<double>(rt_state.phase_current_a),
                rt_state.drive_enabled.load(std::memory_order_acquire) ? 1 : 0);
    return ok_all ? 0 : 1;
}
