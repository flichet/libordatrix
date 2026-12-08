/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_threaded_link_sync.hpp
 * @brief Shared synchronous RPC, parameter get/set, HELLO, and BROWSE synchronization mixin.
 */
#ifndef ORDATRIX_HOST_DETAIL_THREADED_LINK_SYNC_HPP
#define ORDATRIX_HOST_DETAIL_THREADED_LINK_SYNC_HPP

#include <chrono>
#include <mutex>
#include <utility>
#include <vector>

#include "ordatrix/detail/odx_threaded_link_poll.hpp"

namespace odx {
/** @cond INTERNAL */
namespace host_detail {

struct SyncEnumSchema {
    std::string name{};
    std::vector<EnumItem> items{};
};

inline void erase_stale_atomic_rx(std::unordered_map<uint16_t, AtomicBinding> &rx_streams, uint16_t old_id,
                                  const void *atomic_ptr) {
    if (auto ait = rx_streams.find(old_id); (ait != rx_streams.end()) && (ait->second.atomic_ptr == atomic_ptr)) {
        rx_streams.erase(ait);
    }
}

inline void rebind_atomic_rx_streams(std::unordered_map<std::string, AtomicBinding> &rx_by_name,
                                     std::unordered_map<uint16_t, AtomicBinding> &rx_streams,
                                     const std::unordered_map<std::string, size_t> &by_kind_name,
                                     const std::vector<LinkRemoteEntry> &catalog) {
    for (auto &[rname, binding] : rx_by_name) {
        auto it = by_kind_name.find(remote_name_key(rname, LinkKind::Stream));
        if (it == by_kind_name.end()) { continue; }
        const uint16_t remote_id = catalog[it->second].id;
        const uint16_t hash_id = odx::name_id(rname);
        if ((binding.id != 0U) && (binding.id != remote_id)) {
            erase_stale_atomic_rx(rx_streams, binding.id, binding.atomic_ptr);
        }
        if ((hash_id != 0U) && (hash_id != remote_id) && (hash_id != binding.id)) {
            erase_stale_atomic_rx(rx_streams, hash_id, binding.atomic_ptr);
        }
        binding.id = remote_id;
        rx_streams[remote_id] = binding;
    }
}

inline void apply_enum_schemas(std::vector<LinkRemoteEntry> &items,
                               const std::unordered_map<uint16_t, SyncEnumSchema> &schemas) {
    for (auto &it : items) {
        if (it.enum_id != 0U) {
            const auto &es = schemas.at(it.enum_id);
            it.enum_name = es.name;
            it.enum_items = es.items;
        }
    }
}

struct ParamGetWait {
    bool done{false};
    Status st{Status::Ok};
    odx_link_val_t val{};
    std::condition_variable_any *cv{nullptr};
};

inline void on_param_get_done_cb(void *ctx, odx_status_t cst, uint16_t, const odx_link_val_t *v) {
    auto *w = static_cast<ParamGetWait *>(ctx);
    w->st = to_status(cst);
    if (v != nullptr) { w->val = *v; }
    w->done = true;
    w->cv->notify_all();
}

inline void cache_remote_param_val(std::vector<LinkRemoteEntry> &catalog,
                                   const std::unordered_map<uint32_t, size_t> &by_id, uint16_t id,
                                   const odx_link_val_t &val) noexcept {
    if (auto it = by_id.find(remote_key(id, LinkKind::Param)); it != by_id.end()) {
        auto &e = catalog[it->second];
        odx_link_val_t coerced{};
        if (ok(convert_box_for(val, static_cast<uint8_t>(e.val_type), coerced))) {
            e.val = coerced;
            e.has_val = true;
        }
    }
}

inline bool hello_matches_cached_schema(const LinkHelloInfo &hello, const LinkHelloInfo &cached_hello,
                                        size_t cached_count) noexcept {
    odx_link_hello_info_t c_info{};
    c_info.node_id = hello.node_id;
    c_info.catalog_count = hello.catalog_count;
    c_info.catalog_hash = hello.catalog_hash;
    return odx_link_hello_matches_hash(&c_info, cached_hello.node_id, static_cast<uint16_t>(cached_count),
                                       cached_hello.catalog_hash);
}

struct HelloWait {
    bool done{false};
    Status st{Status::Ok};
    LinkHelloInfo info{};
    std::condition_variable_any *cv{nullptr};
};

inline void on_hello_done_cb(void *ctx, odx_status_t cst, const odx_link_hello_info_t *ci) {
    auto *w = static_cast<HelloWait *>(ctx);
    w->st = to_status(cst);
    if (ci != nullptr) {
        w->info = {ci->node_id,
                   ci->dgram_ep,
                   ci->catalog_count,
                   ci->peer_dgram_max_frame,
                   ci->peer_pipe_max_frame,
                   static_cast<CrcProfile>(ci->crc_profile),
                   ci->strict_hd6,
                   ci->catalog_hash};
    }
    w->done = true;
    w->cv->notify_all();
}

struct BrowseWait {
    bool done{false};
    Status st{Status::Ok};
    uint16_t total{0U};
    uint16_t next{0U};
    std::vector<LinkRemoteEntry> *items{nullptr};
    std::condition_variable_any *cv{nullptr};
};

inline void on_browse_item_cb(void *ctx, const odx_link_remote_item_t *it) {
    auto *w = static_cast<BrowseWait *>(ctx);
    if (it != nullptr) { w->items->push_back(LinkRemoteEntry::from_c(*it)); }
}

inline void on_browse_done_cb(void *ctx, odx_status_t cst, uint16_t total, uint16_t next) {
    auto *w = static_cast<BrowseWait *>(ctx);
    w->st = to_status(cst);
    w->total = total;
    w->next = next;
    w->done = true;
    w->cv->notify_all();
}

struct EnumWait {
    bool done{false};
    Status st{Status::Ok};
    std::string *name{nullptr};
    std::vector<EnumItem> *items{nullptr};
    std::condition_variable_any *cv{nullptr};
};

inline void on_enum_item_cb(void *ctx, uint16_t, int64_t val, const char *name, size_t nlen) {
    auto *w = static_cast<EnumWait *>(ctx);
    w->items->push_back(EnumItem{val, std::string(name, nlen)});
}

inline void on_enum_done_cb(void *ctx, odx_status_t cst, uint16_t, const char *tname, size_t tlen, uint8_t) {
    auto *w = static_cast<EnumWait *>(ctx);
    w->st = to_status(cst);
    if (ok(w->st) && (tname != nullptr)) { w->name->assign(tname, tlen); }
    w->done = true;
    w->cv->notify_all();
}

template <typename PollFn>
inline Status tl_acquire_op_lock(std::unique_lock<std::mutex> &op_lk, bool in_cb, bool in_worker,
                                 std::recursive_mutex &mtx, const std::atomic<bool> &stop_req, PollFn &&poll_step) {
    if (in_cb) { return Status::TxBusy; }
    if (!in_worker) {
        op_lk.lock();
        return Status::Ok;
    }
    while (!op_lk.try_lock()) {
        std::unique_lock<std::recursive_mutex> lk(mtx);
        if (stop_req.load(std::memory_order_acquire) || !poll_step(lk)) { return Status::Io; }
    }
    return Status::Ok;
}

struct TlWaitCtx {
    const std::atomic<bool> &stop_req;
    const std::atomic<bool> &worker_run;
    bool in_worker;
    std::condition_variable_any &cv;
};

template <typename Pred, typename StepFn>
inline Status tl_wait_done_locked(std::unique_lock<std::recursive_mutex> &lk, Pred &&is_done, uint32_t timeout_ms,
                                  const TlWaitCtx &wctx, StepFn &&step) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (!is_done()) {
        if (wctx.stop_req.load(std::memory_order_acquire) || !step(lk, false)) { return Status::Io; }
        if (std::chrono::steady_clock::now() >= deadline) { return Status::Timeout; }
        if (wctx.worker_run.load(std::memory_order_acquire) && !wctx.in_worker) {
            (void)wctx.cv.wait_for(lk, std::chrono::milliseconds(5));
        } else {
            (void)step(lk, true);
        }
    }
    return Status::Ok;
}

inline void tl_cache_remote_param_if_ok(Status st, std::recursive_mutex &mtx,
                                        const std::unordered_map<uint32_t, size_t> &remote_by_id,
                                        std::vector<LinkRemoteEntry> &remote_catalog, uint16_t id,
                                        const odx_link_val_t &wire) {
    if (!ok(st)) { return; }
    std::lock_guard<std::recursive_mutex> lk(mtx);
    if (auto it = remote_by_id.find(remote_key(id, LinkKind::Param)); it != remote_by_id.end()) {
        auto &e = remote_catalog[it->second];
        e.val = wire;
        e.has_val = true;
    }
}

template <typename TransportBase> class ThreadedLinkSync : public ThreadedLinkPoll<TransportBase> {
protected:
    using Base = ThreadedLinkPoll<TransportBase>;
    using Base::Base;

    struct CmdSyncState {
        bool done{false};
        Status status{Status::Ok};
        std::condition_variable_any *cv{nullptr};
    };

    static void on_sync_cmd_done(void *ctx, const odx_cmd_result_t *res) {
        auto *s = static_cast<CmdSyncState *>(ctx);
        s->status = to_status(res->status);
        s->done = true;
        s->cv->notify_all();
    }

    Status acquire_op_lock(std::unique_lock<std::mutex> &op_lk) {
        return tl_acquire_op_lock(op_lk, this->in_sync_cb(), this->in_worker_thread(), this->mtx_,
                                  this->stop_requested_, [&](std::unique_lock<std::recursive_mutex> &lk) {
                                      if (!this->is_pipe_open_locked()) { return false; }
                                      (void)this->poll_io_step_locked(lk, true, 2U);
                                      return true;
                                  });
    }

    template <typename Pred>
    Status wait_done_locked(std::unique_lock<std::recursive_mutex> &lk, Pred &&is_done, uint32_t timeout_ms) {
        const TlWaitCtx wctx{this->stop_requested_, this->worker_running_, this->in_worker_thread(), this->cv_};
        return tl_wait_done_locked(lk, std::forward<Pred>(is_done), timeout_ms, wctx,
                                   [&](std::unique_lock<std::recursive_mutex> &l, bool do_poll) {
                                       if (!this->is_pipe_open_locked()) { return false; }
                                       if (do_poll) { (void)this->poll_io_step_locked(l, true, 2U); }
                                       return true;
                                   });
    }

    template <typename LaunchFn> Status run_cmd_txn_under_op(uint32_t timeout_ms, LaunchFn &&launch) {
        CmdSyncState ws{false, Status::Ok, &this->cv_};
        std::unique_lock<std::recursive_mutex> lk(this->mtx_);
        if (!this->is_pipe_open_locked()) { return Status::Io; }
        odx_status_t st = launch(&ThreadedLinkSync::on_sync_cmd_done, &ws);
        if (st != ODX_OK) { return to_status(st); }
        Status wst = wait_done_locked(lk, [&]() { return ws.done; }, timeout_ms);
        if (!ws.done) {
            odx_session_abort_txn(&this->link_.session, static_cast<odx_status_t>(wst));
            return wst;
        }
        return ws.status;
    }

    template <typename LaunchFn> Status run_cmd_txn(uint32_t timeout_ms, LaunchFn &&launch) {
        std::unique_lock<std::mutex> op_lk(this->op_mtx_, std::defer_lock);
        Status ast = acquire_op_lock(op_lk);
        if (!ok(ast)) { return ast; }
        return run_cmd_txn_under_op(timeout_ms, std::forward<LaunchFn>(launch));
    }

    Status param_set_wire(uint16_t id, const odx_link_val_t &wire, bool use_sbo, uint32_t timeout_ms) {
        Status st = run_cmd_txn(timeout_ms, [&](odx_cmd_done_fn_t cb, void *ctx) {
            return odx_link_param_set_val(&this->link_, id, &wire, use_sbo, timeout_ms, cb, ctx);
        });
        tl_cache_remote_param_if_ok(st, this->mtx_, this->remote_by_id_, this->remote_catalog_, id, wire);
        return st;
    }

    Status cmd_wire(uint16_t id, int64_t arg, bool use_sbo, uint32_t timeout_ms) {
        return run_cmd_txn(timeout_ms, [&](odx_cmd_done_fn_t cb, void *ctx) {
            return odx_link_cmd_send(&this->link_, id, arg, use_sbo, timeout_ms, cb, ctx);
        });
    }

    Status param_get_wire(uint16_t id, odx_link_val_t &out, uint32_t timeout_ms) {
        ParamGetWait ws{false, Status::Ok, {}, &this->cv_};
        std::unique_lock<std::mutex> op_lk(this->op_mtx_, std::defer_lock);
        Status ast = acquire_op_lock(op_lk);
        if (!ok(ast)) { return ast; }
        std::unique_lock<std::recursive_mutex> lk(this->mtx_);
        if (!this->is_pipe_open_locked()) { return Status::Io; }
        odx_status_t st = odx_link_param_get_async(&this->link_, id, timeout_ms, &on_param_get_done_cb, &ws);
        if (st != ODX_OK) { return to_status(st); }
        Status wst = wait_done_locked(lk, [&]() { return ws.done; }, timeout_ms);
        if (!ws.done) {
            odx_link_cancel_pending_schema(&this->link_, static_cast<odx_status_t>(wst));
            return wst;
        }
        if (ok(ws.st)) { cache_remote_param_val(this->remote_catalog_, this->remote_by_id_, id, ws.val); }
        out = ws.val;
        return ws.st;
    }

    Status hello_req_under_op(LinkHelloInfo &out, uint32_t timeout_ms) {
        HelloWait ws{false, Status::Ok, {}, &this->cv_};
        std::unique_lock<std::recursive_mutex> lk(this->mtx_);
        if (!this->is_pipe_open_locked()) { return Status::Io; }
        odx_status_t st = odx_link_connect_async(&this->link_, timeout_ms, &on_hello_done_cb, &ws);
        if (st != ODX_OK) { return to_status(st); }
        Status wst = wait_done_locked(lk, [&]() { return ws.done; }, timeout_ms);
        if (!ws.done) {
            odx_link_cancel_pending_schema(&this->link_, static_cast<odx_status_t>(wst));
            return wst;
        }
        out = ws.info;
        return ws.st;
    }

    Status browse_page_under_op(uint16_t cursor, uint32_t timeout_ms, std::vector<LinkRemoteEntry> &items,
                                uint16_t &out_total, uint16_t &out_next) {
        BrowseWait ws{false, Status::Ok, 0U, 0U, &items, &this->cv_};
        std::unique_lock<std::recursive_mutex> lk(this->mtx_);
        if (!this->is_pipe_open_locked()) { return Status::Io; }
        odx_status_t st =
            odx_link_browse_async(&this->link_, cursor, timeout_ms, &on_browse_item_cb, &on_browse_done_cb, &ws);
        if (st != ODX_OK) { return to_status(st); }
        Status wst = wait_done_locked(lk, [&]() { return ws.done; }, timeout_ms);
        if (!ws.done) {
            odx_link_cancel_pending_schema(&this->link_, static_cast<odx_status_t>(wst));
            return wst;
        }
        out_total = ws.total;
        out_next = ws.next;
        return ws.st;
    }

    Status enum_get_under_op(uint16_t enum_id, uint32_t timeout_ms, std::string &out_name,
                             std::vector<EnumItem> &out_items) {
        EnumWait ws{false, Status::Ok, &out_name, &out_items, &this->cv_};
        out_name.clear();
        out_items.clear();

        std::unique_lock<std::recursive_mutex> lk(this->mtx_);
        if (!this->is_pipe_open_locked()) { return Status::Io; }
        odx_status_t st =
            odx_link_enum_get_async(&this->link_, enum_id, timeout_ms, &on_enum_item_cb, &on_enum_done_cb, &ws);
        if (st != ODX_OK) { return to_status(st); }
        Status wst = wait_done_locked(lk, [&]() { return ws.done; }, timeout_ms);
        if (!ws.done) {
            odx_link_cancel_pending_schema(&this->link_, static_cast<odx_status_t>(wst));
            return wst;
        }
        return ws.st;
    }

    Status fetch_enum_schemas_under_op(const std::vector<LinkRemoteEntry> &items, uint32_t timeout_ms,
                                       std::unordered_map<uint16_t, SyncEnumSchema> &schemas) {
        for (const auto &it : items) {
            if ((it.enum_id == 0U) || schemas.contains(it.enum_id)) { continue; }
            SyncEnumSchema fetched{};
            Status est = enum_get_under_op(it.enum_id, timeout_ms, fetched.name, fetched.items);
            if (!ok(est)) { return est; }
            schemas.emplace(it.enum_id, std::move(fetched));
        }
        return Status::Ok;
    }

    Status browse_and_commit_under_op(const LinkHelloInfo &hello, uint32_t timeout_ms) {
        std::vector<LinkRemoteEntry> items;
        items.reserve(hello.catalog_count);
        uint16_t cursor = 0U;
        for (;;) {
            uint16_t total = 0U;
            uint16_t next = 0U;
            Status bst = browse_page_under_op(cursor, timeout_ms, items, total, next);
            if (!ok(bst)) { return bst; }
            if ((next == 0U) || (next >= total) || (next <= cursor)) { break; }
            cursor = next;
        }
        std::unordered_map<uint16_t, SyncEnumSchema> enum_schemas;
        Status est = fetch_enum_schemas_under_op(items, timeout_ms, enum_schemas);
        if (!ok(est)) { return est; }
        apply_enum_schemas(items, enum_schemas);
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        this->remote_discovered_ = true;
        this->remote_hello_ = hello;
        this->remote_catalog_ = std::move(items);
        rebuild_remote_indexes(this->remote_catalog_, this->remote_by_id_, this->remote_by_name_,
                               this->remote_by_kind_name_, this->remote_stream_names_);
        rebind_atomic_rx_streams(this->atomic_rx_by_name_, this->atomic_rx_streams_, this->remote_by_kind_name_,
                                 this->remote_catalog_);
        return Status::Ok;
    }

    Status hello_handshake_under_op(uint32_t timeout_ms, LinkHelloInfo &out_info) {
        Status hst = hello_req_under_op(out_info, timeout_ms);
        if (!ok(hst)) { return hst; }
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        return this->after_hello_under_op_locked(out_info);
    }

    Status abort_connect_locked(std::unique_lock<std::mutex> &op_lk, Status st) {
        if (op_lk.owns_lock()) { op_lk.unlock(); }
        this->stop_for_lifecycle_locked();
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        this->clear_catalog_cache_locked();
        return st;
    }

    Status finish_discovery_under_op(const LinkHelloInfo &hello, uint32_t timeout_ms, bool auto_discover) {
        bool cache_hit = false;
        {
            std::lock_guard<std::recursive_mutex> lk(this->mtx_);
            const bool same_schema =
                hello_matches_cached_schema(hello, this->remote_hello_, this->remote_catalog_.size());
            if (auto_discover) {
                cache_hit = !this->remote_catalog_.empty() && same_schema;
                if (cache_hit) {
                    this->remote_discovered_ = true;
                    this->remote_hello_ = hello;
                    for (auto &e : this->remote_catalog_) {
                        e.has_val = false;
                    }
                    this->catalog_cache_hits_++;
                } else {
                    this->clear_catalog_cache_locked();
                }
            } else {
                if (!same_schema) { this->clear_catalog_cache_locked(); }
                this->remote_hello_ = hello;
            }
        }
        if (!auto_discover || cache_hit) { return Status::Ok; }
        return browse_and_commit_under_op(hello, timeout_ms);
    }
};

} /* namespace host_detail */
/** @endcond */
} /* namespace odx */

#endif /* ORDATRIX_HOST_DETAIL_THREADED_LINK_SYNC_HPP */
