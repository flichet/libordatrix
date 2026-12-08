/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_serial_link_base.hpp
 * @brief Internal serial/pipe transport hooks for `SerialLink`.
 */
#ifndef ORDATRIX_DETAIL_SERIAL_LINK_BASE_HPP
#define ORDATRIX_DETAIL_SERIAL_LINK_BASE_HPP

#include <mutex>

#include "ordatrix/detail/odx_serial_link_types.hpp"
#include "ordatrix/detail/odx_threaded_link_core.hpp"

namespace odx {
/** @cond INTERNAL */
namespace serial_detail {

inline host_detail::ThreadedLinkCfg to_threaded_cfg(const SerialLinkOptions &opts) noexcept {
    host_detail::ThreadedLinkCfg cfg{};
    cfg.sbo_ttl_ms = opts.sbo_ttl_ms;
    cfg.req_timeout_ms = opts.req_timeout_ms;
    cfg.dgram_ttl_ms = opts.dgram_ttl_ms;
    cfg.dgram_flush_interval_ms = opts.dgram_flush_interval_ms;
    cfg.dgram_watchdog_ms = opts.dgram_watchdog_ms;
    cfg.hb_interval_ms = opts.hb_interval_ms;
    cfg.hb_timeout_ms = opts.hb_timeout_ms;
    cfg.expected_node_id = opts.expected_node_id;
    cfg.peer_node_id = opts.peer_node_id;
    cfg.dgram_max_frame = 0U;
    cfg.pipe_max_frame = opts.max_frame_size;
    cfg.transport_caps = ODX_TRANSPORT_CAP_NONE;
    cfg.crc_profile = opts.crc_profile;
    cfg.strict_hd6 = opts.strict_hd6;
    return cfg;
}

class SerialLinkCore : public host_detail::ThreadedLinkCoreBase {
protected:
    explicit SerialLinkCore(uint16_t node_id, uint32_t boot_id, const SerialLinkOptions &opts)
        : ThreadedLinkCoreBase(node_id, to_threaded_cfg(opts)), opts_(opts) {
        port_.rx_fd = -1;
        port_.tx_fd = -1;
        init_core_buffers(boot_id, odx_serial_generate_boot_id(), nullptr, nullptr, &pipe_io_, &port_, nullptr);
    }

    ~SerialLinkCore() = default;

    bool stream_ready_locked() const noexcept { return port_open_ && link_.has_dgram_tx; }
    bool is_io_active_locked() const noexcept { return port_open_; }
    bool is_pipe_open_locked() const noexcept { return port_open_; }
    static uint32_t transport_now_ms() noexcept { return odx_serial_now_ms(); }
    static Status after_hello_under_op_locked(const LinkHelloInfo &) noexcept { return Status::Ok; }
    static void poll_accept_locked() noexcept {}

    Status reinit_pipe_locked() noexcept {
        uint32_t prev_seq = 0U;
        uint32_t prev_frag_gid = 0U;
        odx_status_t st = reinit_pipe_begin_locked(&pipe_io_, &port_, prev_seq, prev_frag_gid);
        if ((st == ODX_OK) && link_.unified_mode) {
            reinit_dgram_finish_locked(st, link_.session.effective_max_frame, true, prev_seq, prev_frag_gid);
        } else {
            cv_.notify_all();
        }
        return to_status(st);
    }

    void close_all_locked() noexcept {
        if (port_open_) {
            odx_serial_close(&port_);
            port_open_ = false;
        }
        close_link_state_locked();
    }

    void wait_io_under_lock(std::unique_lock<std::recursive_mutex> &lk, uint32_t wait_ms) noexcept {
        odx_serial_port_t port_snap = port_;
        const bool wait_w = link_.has_pipe && (link_.session.tx_count > 0U);
        lk.unlock();
        (void)odx_serial_wait_io(&port_snap, wait_w, wait_ms);
        lk.lock();
    }

    void drain_rx_locked() noexcept {
        uint8_t rx_buf[2048];
        for (int iter = 0; port_open_ && (iter < 64); ++iter) {
            size_t got = 0U;
            odx_status_t st = odx_serial_read(&port_, rx_buf, sizeof(rx_buf), &got);
            if (st == ODX_OK) {
                if (got == 0U) { break; }
                (void)odx_link_feed_bytes(&link_, rx_buf, got);
            } else {
                if (st == ODX_ERR_IO) {
                    odx_serial_close(&port_);
                    port_open_ = false;
                    odx_link_on_disconnect(&link_);
                    if (link_.has_pipe) { odx_session_abort_txn(&link_.session, ODX_ERR_IO); }
                    odx_link_cancel_pending_schema(&link_, ODX_ERR_IO);
                    link_.has_pipe = false;
                    link_.has_dgram_tx = false;
                }
                break;
            }
        }
    }

    SerialLinkOptions opts_{};
    odx_serial_port_t port_{};
    odx_pipe_io_t pipe_io_{odx_serial_pipe_io()};
    bool port_open_{false};
};

} /* namespace serial_detail */
/** @endcond */
} /* namespace odx */

#endif /* ORDATRIX_DETAIL_SERIAL_LINK_BASE_HPP */
