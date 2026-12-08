/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_serial_link_ctrl.hpp
 * @brief Serial port and pipe lifecycle controls built on `ThreadedLinkCommonControl`.
 */
#ifndef ORDATRIX_DETAIL_SERIAL_LINK_CTRL_HPP
#define ORDATRIX_DETAIL_SERIAL_LINK_CTRL_HPP

#include <mutex>

#include "ordatrix/detail/odx_serial_link_base.hpp"
#include "ordatrix/detail/odx_threaded_link_ctrl.hpp"

namespace odx {
namespace serial_detail {

/** @brief Serial-specific port/pipe attachment and open state controls for `SerialLink`. */
class SerialLinkControl : public host_detail::ThreadedLinkCommonControl<SerialLinkCore> {
public:
    SerialLinkControl(const SerialLinkControl &) = delete;
    SerialLinkControl &operator=(const SerialLinkControl &) = delete;

    /** @brief Open OS serial device `device_path` at `baud_rate` (spawns worker if `auto_worker`). */
    Status open(const char *device_path, uint32_t baud_rate = 115200U, uint32_t timeout_ms = 2000U,
                bool auto_discover = true) {
        if (in_sync_cb() || in_worker_thread()) { return Status::TxBusy; }
        std::lock_guard<std::mutex> life_lk(life_mtx_);
        Status st = open_under_life_locked(device_path, baud_rate, timeout_ms, auto_discover);
        if (ok(st) && opts_.auto_worker) {
            std::lock_guard<std::recursive_mutex> lk(mtx_);
            start_worker_locked();
        }
        return st;
    }

    /** @brief Open OS serial device `device_path` and start background I/O worker thread. */
    Status open_and_start(const char *device_path, uint32_t baud_rate = 115200U, uint32_t timeout_ms = 2000U,
                          bool auto_discover = true) {
        if (in_sync_cb() || in_worker_thread()) { return Status::TxBusy; }
        std::lock_guard<std::mutex> life_lk(life_mtx_);
        Status st = open_under_life_locked(device_path, baud_rate, timeout_ms, auto_discover);
        if (!ok(st)) { return st; }
        std::lock_guard<std::recursive_mutex> lk(mtx_);
        start_worker_locked();
        return Status::Ok;
    }

    /** @brief Attach an already-open `odx_serial_port_t *` handle (takes ownership, spawns worker if
     * `auto_worker`). */
    Status attach(odx_serial_port_t *port, uint32_t timeout_ms = 2000U, bool auto_discover = false) {
        if (in_sync_cb() || in_worker_thread()) { return Status::TxBusy; }
        std::lock_guard<std::mutex> life_lk(life_mtx_);
        Status st = attach_under_life_locked(port, timeout_ms, auto_discover);
        if (ok(st) && opts_.auto_worker) {
            std::lock_guard<std::recursive_mutex> lk(mtx_);
            start_worker_locked();
        }
        return st;
    }

    /** @brief Attach an already-open `odx_serial_port_t &` handle without starting worker thread.
     */
    Status attach(odx_serial_port_t &port, uint32_t timeout_ms = 2000U, bool auto_discover = false) {
        return attach(&port, timeout_ms, auto_discover);
    }

    /** @brief Attach an already-open `odx_serial_port_t *` handle and start background I/O worker
     * thread. */
    Status attach_and_start(odx_serial_port_t *port, uint32_t timeout_ms = 2000U, bool auto_discover = false) {
        if (in_sync_cb() || in_worker_thread()) { return Status::TxBusy; }
        std::lock_guard<std::mutex> life_lk(life_mtx_);
        Status st = attach_under_life_locked(port, timeout_ms, auto_discover);
        if (!ok(st)) { return st; }
        std::lock_guard<std::recursive_mutex> lk(mtx_);
        start_worker_locked();
        return Status::Ok;
    }

    /** @brief Attach an already-open `odx_serial_port_t &` handle and start background I/O worker
     * thread. */
    Status attach_and_start(odx_serial_port_t &port, uint32_t timeout_ms = 2000U, bool auto_discover = false) {
        return attach_and_start(&port, timeout_ms, auto_discover);
    }

    /** @brief Return true when port/pipe handle is open. */
    bool is_open() const noexcept {
        std::lock_guard<std::recursive_mutex> lk(mtx_);
        return port_open_ && odx_serial_is_open(&port_);
    }

protected:
    using host_detail::ThreadedLinkCommonControl<SerialLinkCore>::ThreadedLinkCommonControl;
    ~SerialLinkControl() = default;

private:
    Status finish_attach_or_open_under_op(std::unique_lock<std::mutex> &op_lk, uint32_t timeout_ms,
                                          bool auto_discover) {
        if (!auto_discover) {
            std::lock_guard<std::recursive_mutex> lk(mtx_);
            clear_catalog_cache_locked();
            return Status::Ok;
        }
        LinkHelloInfo hello{};
        Status hst = hello_req_under_op(hello, timeout_ms);
        if (!ok(hst)) { return abort_connect_locked(op_lk, hst); }
        Status dst = finish_discovery_under_op(hello, timeout_ms, true);
        if (!ok(dst)) { return abort_connect_locked(op_lk, dst); }
        return Status::Ok;
    }

    Status activate_open_port_locked() {
        port_open_ = true;
        stop_requested_.store(false, std::memory_order_release);
        Status rst = reinit_pipe_locked();
        if (!ok(rst)) {
            close_all_locked();
            clear_catalog_cache_locked();
            return rst;
        }
        return Status::Ok;
    }

    Status open_under_life_locked(const char *device_path, uint32_t baud_rate, uint32_t timeout_ms,
                                  bool auto_discover) {
        if ((device_path == nullptr) || (device_path[0] == '\0') || (baud_rate == 0U)) { return Status::InvalidArg; }
        stop_for_lifecycle_locked();
        if (!ok(init_st_)) { return init_st_; }
        std::unique_lock<std::mutex> op_lk(op_mtx_);
        {
            std::lock_guard<std::recursive_mutex> lk(mtx_);
            clear_live_rx_locked();
            odx_status_t ost = odx_serial_open(&port_, device_path, baud_rate);
            if (ost != ODX_OK) {
                clear_catalog_cache_locked();
                return to_status(ost);
            }
            Status rst = activate_open_port_locked();
            if (!ok(rst)) { return rst; }
        }
        return finish_attach_or_open_under_op(op_lk, timeout_ms, auto_discover);
    }

    Status attach_under_life_locked(odx_serial_port_t *port, uint32_t timeout_ms, bool auto_discover) {
        if ((port == nullptr) || !odx_serial_is_open(port)) { return Status::InvalidArg; }
        stop_for_lifecycle_locked();
        if (!ok(init_st_)) { return init_st_; }
        std::unique_lock<std::mutex> op_lk(op_mtx_);
        {
            std::lock_guard<std::recursive_mutex> lk(mtx_);
            clear_live_rx_locked();
            port_ = *port;
            port->rx_fd = static_cast<intptr_t>(-1);
            port->tx_fd = static_cast<intptr_t>(-1);
            port->is_open = false;
            port->is_pipe = false;
            Status rst = activate_open_port_locked();
            if (!ok(rst)) { return rst; }
        }
        return finish_attach_or_open_under_op(op_lk, timeout_ms, auto_discover);
    }
};

} /* namespace serial_detail */
} /* namespace odx */

#endif /* ORDATRIX_DETAIL_SERIAL_LINK_CTRL_HPP */
