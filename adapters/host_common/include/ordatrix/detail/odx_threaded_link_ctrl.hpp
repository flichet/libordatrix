/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_threaded_link_ctrl.hpp
 * @brief Shared lifecycle, discovery, catalog lookup, and event hook base for threaded links.
 */
#ifndef ORDATRIX_HOST_DETAIL_THREADED_LINK_CTRL_HPP
#define ORDATRIX_HOST_DETAIL_THREADED_LINK_CTRL_HPP

#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ordatrix/detail/odx_threaded_link_local.hpp"

namespace odx {
namespace host_detail {

/** @brief Shared lifecycle, catalog inspection, discovery, and callback hooks for threaded links.
 */
template <typename TransportBase> class ThreadedLinkCommonControl : public ThreadedLinkLocal<TransportBase> {
public:
    ThreadedLinkCommonControl(const ThreadedLinkCommonControl &) = delete;
    ThreadedLinkCommonControl &operator=(const ThreadedLinkCommonControl &) = delete;

    /** @brief Stop background worker thread (if running) and close transport handles (`TxBusy` from
     * callback). */
    Status close() {
        if (this->in_sync_cb() || this->in_worker_thread()) { return Status::TxBusy; }
        this->stop_impl();
        return Status::Ok;
    }

    /** @brief Stop background worker thread and close underlying transport handles. */
    void stop() { this->stop_impl(); }

    /** @brief Manually advance link I/O and protocol timers when worker thread is stopped. */
    Status poll(uint32_t wait_ms = 0U) {
        if (this->in_sync_cb() || this->worker_running_.load(std::memory_order_acquire)) { return Status::TxBusy; }
        return this->poll_step(true, wait_ms);
    }

    /** @brief Return configured local node identifier. */
    uint16_t node_id() const noexcept { return this->node_id_; }

    /** @brief Set outbound multi-drop `dst_node_id` (`0` disables addressing, `0xFFFF` broadcasts).
     */
    void set_dst_node_id(uint16_t id) noexcept {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        odx_link_set_dst_node_id(&this->link_, id);
    }

    /** @brief Return current outbound multi-drop `dst_node_id` (`0` = unaddressed). */
    uint16_t dst_node_id() const noexcept {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        return odx_link_get_dst_node_id(&this->link_);
    }

    /** @brief Switch active multi-drop peer, clearing cached remote catalog on node change. */
    void select_peer(uint16_t peer_node_id) noexcept {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        if ((this->remote_hello_.node_id != 0U) && (this->remote_hello_.node_id != peer_node_id)) {
            this->clear_remote_state_locked();
        } else if (peer_node_id == ODX_NODE_ID_BROADCAST) {
            this->clear_live_rx_locked();
        }
        odx_link_select_peer(&this->link_, peer_node_id);
        this->cv_.notify_all();
    }

    /** @brief Return accumulated lost datagram telemetry packet count. */
    uint64_t dgram_packets_lost() const noexcept {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        return this->link_.dgram_rx.stats.packets_lost;
    }

    /** @brief Return cached `LinkHelloInfo` from last peer discovery. */
    LinkHelloInfo remote_hello() const noexcept {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        return this->remote_hello_;
    }

    /** @brief Assign raw `unit_code` and `si_prefix` to local catalog entry `id`. */
    Status set_unit(uint16_t id, uint16_t unit_code, int8_t si_prefix = 0) noexcept {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        return to_status(odx_link_set_unit(&this->link_, id, unit_code, si_prefix));
    }

    /** @brief Assign strongly-typed `Unit` and `SiPrefix` to local catalog entry `id`. */
    Status set_unit(uint16_t id, Unit unit, SiPrefix prefix = SiPrefix::None) noexcept {
        return set_unit(id, static_cast<uint16_t>(unit), static_cast<int8_t>(prefix));
    }

    /** @brief Assign raw `unit_code` and `si_prefix` to local catalog entry matching `name`. */
    Status set_unit(std::string_view name, uint16_t unit_code, int8_t si_prefix = 0) noexcept {
        char cname[ODX_LINK_NAME_MAX]{};
        if (!detail::copy_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        return to_status(odx_set_unit_name(&this->link_, cname, unit_code, si_prefix));
    }

    /** @brief Assign strongly-typed `Unit` and `SiPrefix` to local catalog entry matching `name`. */
    Status set_unit(std::string_view name, Unit unit, SiPrefix prefix = SiPrefix::None) noexcept {
        return set_unit(name, static_cast<uint16_t>(unit), static_cast<int8_t>(prefix));
    }

    /** @brief Assign raw `unit_code` and `si_prefix` to local entry matching `(id, kind)`. */
    Status set_kind_unit(uint16_t id, LinkKind kind, uint16_t unit_code, int8_t si_prefix = 0) noexcept {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        return to_status(odx_link_set_kind_unit(
            &this->link_, id, static_cast<odx_link_kind_t>(static_cast<uint8_t>(kind)), unit_code, si_prefix));
    }

    /** @brief Assign strongly-typed `Unit` and `SiPrefix` to local entry matching `(id, kind)`. */
    Status set_kind_unit(uint16_t id, LinkKind kind, Unit unit, SiPrefix prefix = SiPrefix::None) noexcept {
        return set_kind_unit(id, kind, static_cast<uint16_t>(unit), static_cast<int8_t>(prefix));
    }

    /** @brief Return deterministic 64-bit FNV-1a catalog schema hash. */
    uint64_t catalog_hash() const noexcept {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        return odx_link_catalog_hash(&this->link_);
    }

    /** @brief Return count of `0-RTT` reconnects that reused cached catalog without `BROWSE`. */
    uint32_t catalog_cache_hits() const noexcept {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        return this->catalog_cache_hits_;
    }

    /** @brief Clear locally cached remote catalog metadata so next reconnect forces `BROWSE`. */
    void clear_catalog_cache() noexcept {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        this->clear_catalog_cache_locked();
    }

    /** @brief Return snapshot of underlying pipe session counters. */
    odx_session_stats_t session_stats() const noexcept {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        return this->link_.session.stats;
    }

    /** @brief Return a snapshot copy of discovered remote catalog entries. */
    std::vector<LinkRemoteEntry> remote_catalog() const {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        std::vector<LinkRemoteEntry> out = this->remote_catalog_;
        for (auto &e : out) {
            overlay_live_rx_locked(e);
        }
        return out;
    }

    /** @brief Look up a discovered remote catalog entry by exact name. */
    std::optional<LinkRemoteEntry> find_remote(std::string_view name) const {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        if (auto it = this->remote_by_name_.find(std::string(name)); it != this->remote_by_name_.end()) {
            LinkRemoteEntry e = this->remote_catalog_[it->second];
            overlay_live_rx_locked(e);
            return e;
        }
        return std::nullopt;
    }

    /** @brief Look up a discovered remote catalog entry by `(name, kind)`. */
    std::optional<LinkRemoteEntry> find_remote(std::string_view name, LinkKind kind) const {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        if (auto it = this->remote_by_kind_name_.find(remote_name_key(name, kind));
            it != this->remote_by_kind_name_.end()) {
            LinkRemoteEntry e = this->remote_catalog_[it->second];
            overlay_live_rx_locked(e);
            return e;
        }
        return std::nullopt;
    }

    /** @brief Look up a discovered remote catalog entry by numeric `(id, kind)`. */
    std::optional<LinkRemoteEntry> find_remote(uint16_t id, LinkKind kind) const {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        if (auto it = this->remote_by_id_.find(remote_key(id, kind)); it != this->remote_by_id_.end()) {
            LinkRemoteEntry e = this->remote_catalog_[it->second];
            overlay_live_rx_locked(e);
            return e;
        }
        return std::nullopt;
    }

    /** @brief Synchronously query peer HELLO and fetch all remote catalog pages. */
    Status discover(uint32_t timeout_ms = 2000U) {
        std::unique_lock<std::mutex> op_lk(this->op_mtx_, std::defer_lock);
        Status ast = this->acquire_op_lock(op_lk);
        if (!ok(ast)) { return ast; }
        LinkHelloInfo hello{};
        Status hst = this->hello_handshake_under_op(timeout_ms, hello);
        if (!ok(hst)) {
            std::lock_guard<std::recursive_mutex> lk(this->mtx_);
            this->clear_catalog_cache_locked();
            return hst;
        }
        {
            std::lock_guard<std::recursive_mutex> lk(this->mtx_);
            odx_link_hello_info_t c_info{};
            c_info.node_id = hello.node_id;
            c_info.catalog_count = hello.catalog_count;
            c_info.catalog_hash = hello.catalog_hash;
            if (!odx_link_hello_matches_hash(&c_info, this->remote_hello_.node_id,
                                             static_cast<uint16_t>(this->remote_catalog_.size()),
                                             this->remote_hello_.catalog_hash)) {
                this->clear_catalog_cache_locked();
            }
        }
        return this->browse_and_commit_under_op(hello, timeout_ms);
    }

    /** @brief Register catch-all callback invoked for incoming telemetry stream samples. */
    void on_stream(std::function<void(uint16_t, uint32_t, const odx_link_val_t &)> cb) {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        this->on_stream_cb_ = std::move(cb);
    }
    /** @brief Register typed callback `cb(tick_ms, val)` for incoming stream `id`. */
    template <LinkScalar T, typename Fn> void on_stream(uint16_t id, Fn &&cb) {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        assign_typed_stream_cb<T>(this->typed_stream_id_cbs_, id, std::forward<Fn>(cb));
    }
    /** @brief Register typed callback `cb(tick_ms, val)` for incoming stream named `name`. */
    template <LinkScalar T, typename Fn> void on_stream(std::string_view name, Fn &&cb) {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        assign_typed_stream_cb<T>(this->typed_stream_name_cbs_, std::string(name), std::forward<Fn>(cb));
    }
    /** @brief Register callback receiving peer diagnostic log frames. */
    void on_log(std::function<void(LogLevel, uint32_t, std::string_view)> cb) {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        this->on_log_cb_ = std::move(cb);
    }
    /** @brief Register validation callback invoked prior to applying remote parameter writes. */
    void on_param_write(std::function<Status(uint16_t, const odx_link_val_t &)> cb) {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        this->on_param_write_cb_ = std::move(cb);
    }
    /** @brief Register notification callback invoked after a parameter value changes. */
    void on_param_changed(std::function<void(uint16_t, const odx_link_val_t &)> cb) {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        this->on_param_changed_cb_ = std::move(cb);
    }
    /** @brief Register callback notified when a remote peer restarts with a new `boot_id`. */
    void on_peer_reboot(std::function<void(uint16_t, uint32_t, uint32_t)> cb) {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        this->on_reboot_cb_ = std::move(cb);
    }
    /** @brief Register callback invoked on transport, framing, or CRC communication errors. */
    void on_comm_error(std::function<void(Status)> cb) {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        this->on_err_cb_ = std::move(cb);
    }

protected:
    using ThreadedLinkLocal<TransportBase>::ThreadedLinkLocal;
    ~ThreadedLinkCommonControl() = default;

private:
    void overlay_live_rx_locked(LinkRemoteEntry &e) const noexcept {
        if (e.kind == LinkKind::Stream) {
            if (auto it = this->rx_map_.find(e.id); it != this->rx_map_.end()) {
                e.val = it->second.value;
                e.has_val = true;
            }
        }
    }
};

} /* namespace host_detail */
} /* namespace odx */

#endif /* ORDATRIX_HOST_DETAIL_THREADED_LINK_CTRL_HPP */
