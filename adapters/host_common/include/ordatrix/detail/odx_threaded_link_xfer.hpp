/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_threaded_link_xfer.hpp
 * @brief Shared synchronous buffer/BLOB transfer and locked raw-link access mixin for threaded links.
 */
#ifndef ORDATRIX_HOST_DETAIL_THREADED_LINK_XFER_HPP
#define ORDATRIX_HOST_DETAIL_THREADED_LINK_XFER_HPP

#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "ordatrix/detail/odx_threaded_link_stream.hpp"
#include "ordatrix/odx_link.h"
#include "ordatrix/odx_link_opts.h"

namespace odx {
namespace host_detail {

/** @cond INTERNAL */

struct XferWait {
    bool done{false};
    Status status{Status::Ok};
    std::condition_variable_any *cv{nullptr};
};

inline void on_xfer_wait_done(void *ctx, const odx_cmd_result_t *res) {
    auto *w = static_cast<XferWait *>(ctx);
    w->status = to_status(res->status);
    w->done = true;
    w->cv->notify_all();
}

inline void apply_xfer_timeout(odx_link_t &link, const XferWait *ws, uint32_t eff_to) noexcept {
    if ((link.tx_xfer.on_done == &on_xfer_wait_done) && (link.tx_xfer.user_ctx == ws)) {
        link.tx_xfer.timeout_ms = eff_to;
    }
    for (size_t i = 0U; i < ODX_LINK_MAX_PENDING_SINGLE; ++i) {
        if ((link.pending_singles[i].on_done == &on_xfer_wait_done) && (link.pending_singles[i].user_ctx == ws)) {
            link.pending_singles[i].timeout_ms = eff_to;
        }
    }
}

inline void cleanup_timed_out_xfer(odx_link_t &link, const XferWait *ws, bool pipe_open, Status wst) noexcept {
    if ((link.tx_xfer.on_done == &on_xfer_wait_done) && (link.tx_xfer.user_ctx == ws)) {
        const uint16_t eid = link.tx_xfer.entry_id;
        std::memset(&link.tx_xfer, 0, sizeof(link.tx_xfer));
        if (pipe_open && link.has_pipe) {
            (void)odx_session_send_blob_abort(&link.session, eid, static_cast<odx_status_t>(wst), nullptr);
        }
    }
    for (size_t i = 0U; i < ODX_LINK_MAX_PENDING_SINGLE; ++i) {
        if ((link.pending_singles[i].on_done == &on_xfer_wait_done) && (link.pending_singles[i].user_ctx == ws)) {
            std::memset(&link.pending_singles[i], 0, sizeof(link.pending_singles[i]));
        }
    }
}

/** @endcond */

/** @brief Shared synchronous buffer/BLOB transfer and locked raw-link access mixin for threaded links. */
template <typename ControlBase> class ThreadedLinkXfer : public ThreadedLinkStream<ControlBase> {
    using StreamBase = ThreadedLinkStream<ControlBase>;

public:
    using StreamBase::stream;
    using StreamBase::StreamBase;

    /** @brief Bind static receive buffer target (`ODX_LINK_KIND_BUF`) under explicit `id` and `name`. */
    Status buf_bind(uint16_t id, std::string_view name, std::span<uint8_t> rx_buf, uint8_t flags = ODX_RW,
                    odx_buf_ready_fn_t on_ready = nullptr, void *ctx = nullptr) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        char cname[ODX_LINK_NAME_MAX]{};
        if (!detail::copy_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        this->ensure_entry_capacity_locked();
        return to_status(odx_buf_bind(&this->link_, id, cname, rx_buf.data(), rx_buf.size(), flags, on_ready, ctx));
    }

    /** @brief Bind static receive buffer target (`ODX_LINK_KIND_BUF`) under symbolic `name`. */
    Status buf_bind(std::string_view name, std::span<uint8_t> rx_buf, ModeFlags flags = ModeFlags::ReadWrite,
                    odx_buf_ready_fn_t on_ready = nullptr, void *ctx = nullptr) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        char cname[ODX_LINK_NAME_MAX]{};
        if (!detail::copy_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        this->ensure_entry_capacity_locked();
        return to_status(odx_buf(&this->link_, cname, rx_buf.data(), rx_buf.size(),
                                 static_cast<odx_mode_flags_t>(flags), on_ready, ctx));
    }

    /** @brief Bind streaming zero-RAM BLOB sink (`ODX_LINK_KIND_BLOB`) under explicit `id` and `name`. */
    Status blob_bind_sink(uint16_t id, std::string_view name, odx_blob_chunk_fn_t on_chunk,
                          odx_blob_commit_fn_t on_commit = nullptr, odx_blob_abort_fn_t on_abort = nullptr,
                          void *ctx = nullptr, uint8_t flags = ODX_RW) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        char cname[ODX_LINK_NAME_MAX]{};
        if (!detail::copy_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        this->ensure_entry_capacity_locked();
        return to_status(odx_blob_bind_sink(&this->link_, id, cname, flags, on_chunk, on_commit, on_abort, ctx));
    }

    /** @brief Bind streaming zero-RAM BLOB sink (`ODX_LINK_KIND_BLOB`) under symbolic `name`. */
    Status blob_bind_sink(std::string_view name, odx_blob_chunk_fn_t on_chunk, odx_blob_commit_fn_t on_commit = nullptr,
                          odx_blob_abort_fn_t on_abort = nullptr, void *ctx = nullptr,
                          ModeFlags flags = ModeFlags::ReadWrite) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        char cname[ODX_LINK_NAME_MAX]{};
        if (!detail::copy_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        this->ensure_entry_capacity_locked();
        return to_status(
            odx_blob(&this->link_, cname, static_cast<odx_mode_flags_t>(flags), on_chunk, on_commit, on_abort, ctx));
    }

    /** @brief Synchronously send byte buffer to remote target `target_id` over reliable channel. */
    Status send_buf(uint16_t target_id, std::span<const uint8_t> data, uint32_t timeout_ms = 30000U,
                    uint8_t qos = ODX_QOS_BULK) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        if ((target_id < ODX_LINK_MIN_USER_ID) || (target_id > ODX_LINK_MAX_USER_ID)) { return Status::InvalidArg; }
        if (data.size() > ODX_MAX_BLOB_SIZE) { return Status::MtuExceeded; }
        if ((data.data() == nullptr) && !data.empty()) { return Status::InvalidArg; }
        const uint32_t len = static_cast<uint32_t>(data.size());
        return run_sync_xfer(timeout_ms, [&](odx_cmd_done_fn_t cb, void *ctx) {
            return odx_send_buf(&this->link_, target_id, data.data(), len, qos, cb, ctx);
        });
    }

    /** @brief Synchronously stream byte buffer to `target_id` via zero-RAM pull reader callback. */
    Status send_buf_reader(uint16_t target_id, uint32_t total_len, odx_buf_reader_fn_t reader, void *reader_ctx,
                           uint32_t timeout_ms = 30000U, uint8_t qos = ODX_QOS_BULK) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        if ((target_id < ODX_LINK_MIN_USER_ID) || (target_id > ODX_LINK_MAX_USER_ID) || (reader == nullptr)) {
            return Status::InvalidArg;
        }
        if (total_len > ODX_MAX_BLOB_SIZE) { return Status::MtuExceeded; }
        return run_sync_xfer(timeout_ms, [&](odx_cmd_done_fn_t cb, void *ctx) {
            return odx_send_buf_reader(&this->link_, target_id, total_len, reader, reader_ctx, qos, cb, ctx);
        });
    }

    /** @brief Synchronously send byte buffer/BLOB to remote symbolic target `name`. */
    Status send(std::string_view name, std::span<const uint8_t> data, uint32_t timeout_ms = 30000U,
                uint8_t qos = ODX_QOS_BULK) {
        uint16_t tid = 0U;
        Status rst = resolve_remote_xfer_target(name, tid);
        return ok(rst) ? send_buf(tid, data, timeout_ms, qos) : rst;
    }

    /** @brief Synchronously stream byte buffer/BLOB to remote symbolic target `name` via pull reader. */
    Status send_buf_reader(std::string_view name, uint32_t total_len, odx_buf_reader_fn_t reader, void *reader_ctx,
                           uint32_t timeout_ms = 30000U, uint8_t qos = ODX_QOS_BULK) {
        uint16_t tid = 0U;
        Status rst = resolve_remote_xfer_target(name, tid);
        return ok(rst) ? send_buf_reader(tid, total_len, reader, reader_ctx, timeout_ms, qos) : rst;
    }

    /** @brief Alias for `send_buf_reader(name, ...)` matching C11 `odx_send_reader`. */
    Status send_reader(std::string_view name, uint32_t total_len, odx_buf_reader_fn_t reader, void *reader_ctx,
                       uint32_t timeout_ms = 30000U, uint8_t qos = ODX_QOS_BULK) {
        return send_buf_reader(name, total_len, reader, reader_ctx, timeout_ms, qos);
    }

    /** @brief Invoke `fn(raw_link)` while holding the link's internal mutex (thread-safe adapter hook). */
    template <typename Fn> decltype(auto) with_raw_link(Fn &&fn) {
        using Ret = decltype(std::forward<Fn>(fn)(this->link_));
        if constexpr (std::is_same_v<Ret, Status>) {
            if (this->in_sync_cb()) { return Status::TxBusy; }
        }
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        if (!this->in_sync_cb()) {
            this->ensure_entry_capacity_locked();
            sync_atomics_locked(this->link_, this->atomic_params_, ODX_LINK_KIND_PARAM);
        }
        struct PullGuard {
            odx_link_t &link;
            const std::unordered_map<uint16_t, AtomicBinding> &bindings;
            std::vector<AtomicSnapshotItem> snapshot{};
            PullGuard(odx_link_t &l, const std::unordered_map<uint16_t, AtomicBinding> &b) : link(l), bindings(b) {
                capture_atomic_storage_locked(link, bindings, ODX_LINK_KIND_PARAM, snapshot);
            }
            ~PullGuard() noexcept { pull_changed_atomics_locked(link, bindings, ODX_LINK_KIND_PARAM, snapshot); }
        } guard{this->link_, this->atomic_params_};
        return std::forward<Fn>(fn)(this->link_);
    }

    /** @brief Invoke `fn(const raw_link)` while holding the link's internal mutex without atomic writeback. */
    template <typename Fn> decltype(auto) with_raw_link(Fn &&fn) const {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        if (!this->in_sync_cb()) { sync_atomics_locked(this->link_, this->atomic_params_, ODX_LINK_KIND_PARAM); }
        return std::forward<Fn>(fn)(static_cast<const odx_link_t &>(this->link_));
    }

    /** @cond INTERNAL */
    [[nodiscard]] bool is_in_sync_cb() const noexcept { return this->in_sync_cb(); }

private:
    Status resolve_remote_xfer_target(std::string_view name, uint16_t &out_id) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        std::optional<LinkRemoteEntry> entry = this->find_remote(name, LinkKind::Blob);
        if (!entry) { entry = this->find_remote(name, LinkKind::Buf); }
        if (entry) {
            out_id = entry->id;
            return Status::Ok;
        }
        bool discovered = false;
        {
            std::lock_guard<std::recursive_mutex> lk(this->mtx_);
            discovered = this->remote_discovered_;
        }
        if (discovered) { return Status::SchemaUnknown; }
        const uint16_t fid = odx::name_id(name);
        if (fid == 0U) { return Status::InvalidArg; }
        out_id = fid;
        return Status::Ok;
    }

    template <typename LaunchFn> Status run_sync_xfer(uint32_t timeout_ms, LaunchFn &&launch) {
        std::unique_lock<std::mutex> op_lk(this->op_mtx_, std::defer_lock);
        Status ast = this->acquire_op_lock(op_lk);
        if (!ok(ast)) { return ast; }
        XferWait ws{false, Status::Ok, &this->cv_};
        std::unique_lock<std::recursive_mutex> lk(this->mtx_);
        if (!this->is_pipe_open_locked()) { return Status::Io; }
        const uint32_t eff_to =
            (timeout_ms > 0U) ? timeout_ms
                              : ((this->link_.session.cfg.req_timeout_ms > 0U) ? this->link_.session.cfg.req_timeout_ms
                                                                               : ODX_DEFAULT_REQ_TIMEOUT_MS);
        odx_status_t st = launch(&on_xfer_wait_done, &ws);
        if (st != ODX_OK) { return to_status(st); }
        apply_xfer_timeout(this->link_, &ws, eff_to);
        Status wst = this->wait_done_locked(lk, [&]() { return ws.done; }, eff_to);
        if (!ws.done) {
            cleanup_timed_out_xfer(this->link_, &ws, this->is_pipe_open_locked(), wst);
            return wst;
        }
        return ws.status;
    }
    /** @endcond */
};

} /* namespace host_detail */
} /* namespace odx */

#endif /* ORDATRIX_HOST_DETAIL_THREADED_LINK_XFER_HPP */
