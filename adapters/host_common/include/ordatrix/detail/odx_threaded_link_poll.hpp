/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_threaded_link_poll.hpp
 * @brief Shared polling, worker thread lifecycle, and event-batch dispatch mixin.
 */
#ifndef ORDATRIX_HOST_DETAIL_THREADED_LINK_POLL_HPP
#define ORDATRIX_HOST_DETAIL_THREADED_LINK_POLL_HPP

#include <chrono>
#include <mutex>
#include <thread>

#include "ordatrix/detail/odx_threaded_link_core.hpp"

namespace odx {
/** @cond INTERNAL */
namespace host_detail {

template <typename TransportBase> class ThreadedLinkPoll : public TransportBase {
protected:
    using TransportBase::TransportBase;

    ~ThreadedLinkPoll() {
        stop_impl();
        if (this->worker_.joinable() && this->in_worker_thread()) {
            if (tl_worker_destroyed_flag() != nullptr) { *tl_worker_destroyed_flag() = true; }
            {
                std::lock_guard<std::recursive_mutex> lk(this->mtx_);
                this->worker_running_.store(false, std::memory_order_release);
                this->close_all_locked();
            }
            this->worker_.detach();
        }
    }

    void stop_for_lifecycle_locked() {
        {
            std::lock_guard<std::recursive_mutex> lk(this->mtx_);
            this->stop_requested_.store(true, std::memory_order_release);
            this->cv_.notify_all();
        }
        if (this->worker_.joinable()) { this->worker_.join(); }
        std::lock_guard<std::mutex> op_lk(this->op_mtx_);
        std::unique_lock<std::recursive_mutex> lk(this->mtx_);
        this->worker_running_.store(false, std::memory_order_release);
        while (this->active_polls_ > 0U) {
            this->cv_.wait(lk);
        }
        this->close_all_locked();
    }

    void stop_impl() {
        if (this->in_sync_cb() || this->in_worker_thread()) {
            this->stop_requested_.store(true, std::memory_order_release);
            if (this->in_worker_thread() && !this->in_sync_cb()) {
                std::lock_guard<std::recursive_mutex> lk(this->mtx_);
                this->close_all_locked();
            }
            this->cv_.notify_all();
            return;
        }
        std::lock_guard<std::mutex> life_lk(this->life_mtx_);
        stop_for_lifecycle_locked();
    }

    void start_worker_locked() {
        this->worker_running_.store(true, std::memory_order_release);
        this->stop_requested_.store(false, std::memory_order_release);
        this->worker_ = std::thread([this]() {
            bool self_destroyed = false;
            ScopedOwnerGuard wguard(tl_worker_owner(), this);
            ScopedDestroyedFlagGuard dguard(&self_destroyed);
            while (!self_destroyed && !this->stop_requested_.load(std::memory_order_acquire)) {
                Status pst = poll_step(true, 2U);
                if (self_destroyed) { return; }
                if (!ok(pst) && !this->stop_requested_.load(std::memory_order_acquire)) {
                    std::unique_lock<std::recursive_mutex> lk(this->mtx_);
                    (void)this->cv_.wait_for(lk, std::chrono::milliseconds(2), [this]() {
                        return this->stop_requested_.load(std::memory_order_acquire);
                    });
                }
            }
            if (self_destroyed) { return; }
            {
                std::lock_guard<std::recursive_mutex> lk(this->mtx_);
                this->worker_running_.store(false, std::memory_order_release);
                if (this->stop_requested_.load(std::memory_order_acquire)) { this->close_all_locked(); }
                this->cv_.notify_all();
            }
        });
    }

    struct ScopedActivePoll {
        ThreadedLinkPoll *self;
        std::unique_lock<std::recursive_mutex> &lk;
        explicit ScopedActivePoll(ThreadedLinkPoll *s, std::unique_lock<std::recursive_mutex> &l) : self(s), lk(l) {
            self->active_polls_++;
        }
        ~ScopedActivePoll() {
            if (!lk.owns_lock()) { lk.lock(); }
            if (self->active_polls_ > 0U) {
                self->active_polls_--;
                if (self->active_polls_ == 0U) { self->cv_.notify_all(); }
            }
        }
    };

    void sync_and_poll_link_locked() {
        sync_atomics_locked(this->link_, this->atomic_params_, ODX_LINK_KIND_PARAM);
        this->drain_rx_locked();
        sync_atomics_locked(this->link_, this->atomic_tx_streams_, ODX_LINK_KIND_STREAM);
        if (this->stream_ready_locked() && (this->link_.dgram_tx.pending_rec_count > 0U) &&
            (this->base_cfg_.dgram_flush_interval_ms == 0U)) {
            (void)odx_link_stream_flush(&this->link_);
        }
        (void)odx_link_poll(&this->link_, this->transport_now_ms());
        if (!this->is_pipe_open_locked() && this->link_.has_pipe && odx_session_txn_busy(&this->link_.session)) {
            odx_session_abort_txn(&this->link_.session, ODX_ERR_IO);
        }
    }

    Status poll_io_step_locked(std::unique_lock<std::recursive_mutex> &lk, bool allow_wait, uint32_t wait_ms) {
        if (!this->is_io_active_locked()) { return Status::Io; }
        if (this->stop_requested_.load(std::memory_order_acquire)) { return Status::Ok; }

        ScopedActivePoll poll_guard(this, lk);
        if (allow_wait && (wait_ms > 0U)) { this->wait_io_under_lock(lk, wait_ms); }
        if (!this->is_io_active_locked()) { return Status::Io; }
        if (this->stop_requested_.load(std::memory_order_acquire)) { return Status::Ok; }
        this->poll_accept_locked();
        sync_and_poll_link_locked();
        if (this->stop_requested_.load(std::memory_order_acquire)) { this->close_all_locked(); }
        this->cv_.notify_all();
        return Status::Ok;
    }

    Status poll_step(bool allow_wait, uint32_t wait_ms) {
        LinkEventBatch batch{};
        {
            std::unique_lock<std::recursive_mutex> lk(this->mtx_);
            Status io_st = poll_io_step_locked(lk, allow_wait, wait_ms);
            if (!ok(io_st)) { return io_st; }
            batch.stream.swap(this->ev_stream_);
            batch.log.swap(this->ev_log_);
            batch.param.swap(this->ev_param_);
            batch.reboot.swap(this->ev_reboot_);
            batch.err.swap(this->ev_err_);
            batch.s_cb = this->on_stream_cb_;
            batch.l_cb = this->on_log_cb_;
            batch.p_cb = this->on_param_changed_cb_;
            batch.r_cb = this->on_reboot_cb_;
            batch.e_cb = this->on_err_cb_;
            const TypedDispatchCtx dctx{this->link_,
                                        this->typed_stream_id_cbs_,
                                        this->typed_stream_name_cbs_,
                                        this->remote_stream_names_,
                                        this->local_rx_stream_names_,
                                        this->remote_discovered_};
            collect_typed_dispatches(dctx, batch.stream, batch.typed);
        }
        dispatch_link_events(batch, this->in_worker_thread() ? tl_worker_destroyed_flag() : nullptr);
        return Status::Ok;
    }
};

} /* namespace host_detail */
/** @endcond */
} /* namespace odx */

#endif /* ORDATRIX_HOST_DETAIL_THREADED_LINK_POLL_HPP */
