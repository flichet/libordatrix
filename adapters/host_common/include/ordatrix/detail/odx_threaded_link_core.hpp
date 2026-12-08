/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_threaded_link_core.hpp
 * @brief Shared transport-agnostic threaded `odx_link_t` state, callbacks, and session reset core.
 */
#ifndef ORDATRIX_HOST_DETAIL_THREADED_LINK_CORE_HPP
#define ORDATRIX_HOST_DETAIL_THREADED_LINK_CORE_HPP

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

#include "ordatrix/detail/odx_threaded_link_events.hpp"

namespace odx {
/** @cond INTERNAL */
namespace host_detail {

struct ThreadedLinkCfg {
    uint32_t sbo_ttl_ms{ODX_SBO_DEFAULT_TTL_MS};
    uint32_t req_timeout_ms{ODX_DEFAULT_REQ_TIMEOUT_MS};
    uint16_t dgram_ttl_ms{ODX_DEFAULT_DGRAM_TTL_MS};
    uint32_t dgram_flush_interval_ms{0U};
    uint32_t dgram_watchdog_ms{0U};
    uint32_t hb_interval_ms{0U};
    uint32_t hb_timeout_ms{0U};
    uint16_t expected_node_id{ODX_NODE_ID_ANY};
    uint16_t peer_node_id{ODX_NODE_ID_ANY};
    uint16_t dgram_max_frame{0U};
    uint16_t pipe_max_frame{0U};
    uint32_t transport_caps{ODX_TRANSPORT_CAP_NONE};
    CrcProfile crc_profile{CrcProfile::Crc32c};
    bool strict_hd6{false};
};

struct LinkInitBuffers {
    const odx_dgram_io_t *dgram_io{nullptr};
    void *dgram_ctx{nullptr};
    const odx_pipe_io_t *pipe_io{nullptr};
    void *pipe_ctx{nullptr};
    void (*hello_ep_cb)(void *, uint16_t){nullptr};
    uint8_t *dgram_tx_buf{nullptr};
    size_t dgram_tx_cap{0U};
    uint8_t *pipe_rx_buf{nullptr};
    size_t pipe_rx_cap{0U};
    uint8_t *pipe_tx_buf{nullptr};
    size_t pipe_tx_cap{0U};
    odx_link_entry_t *entries{nullptr};
    uint16_t entries_cap{0U};
};

inline void populate_link_cfg(odx_link_cfg_t &cfg, uint16_t node_id, uint32_t boot_id, const ThreadedLinkCfg &base_cfg,
                              const LinkInitBuffers &bufs, odx_link_callbacks_t *cbs, void *app_ctx) noexcept {
    odx_link_cfg_init(&cfg, node_id, boot_id);
    cfg.dgram_io = bufs.dgram_io;
    cfg.dgram_io_ctx = bufs.dgram_ctx;
    cfg.pipe_io = bufs.pipe_io;
    cfg.pipe_io_ctx = bufs.pipe_ctx;
    cfg.dgram_tx_buf = bufs.dgram_tx_buf;
    cfg.dgram_tx_buf_cap = static_cast<uint16_t>(bufs.dgram_tx_cap);
    cfg.pipe_rx_buf = bufs.pipe_rx_buf;
    cfg.pipe_rx_buf_cap = bufs.pipe_rx_cap;
    cfg.pipe_tx_buf = bufs.pipe_tx_buf;
    cfg.pipe_tx_buf_cap = bufs.pipe_tx_cap;
    cfg.entries = bufs.entries;
    cfg.entries_cap = bufs.entries_cap;
    cfg.rx_cache = nullptr;
    cfg.rx_cache_cap = 0U;
    cfg.callbacks = cbs;
    cfg.app_ctx = app_ctx;
    cfg.expected_node_id = base_cfg.expected_node_id;
    cfg.dgram_max_frame = base_cfg.dgram_max_frame;
    cfg.pipe_max_frame = base_cfg.pipe_max_frame;
    cfg.dgram_ttl_ms = base_cfg.dgram_ttl_ms;
    cfg.dgram_flush_interval_ms = base_cfg.dgram_flush_interval_ms;
    cfg.dgram_watchdog_timeout_ms = base_cfg.dgram_watchdog_ms;
    cfg.pipe_sbo_ttl_ms = base_cfg.sbo_ttl_ms;
    cfg.pipe_req_timeout_ms = base_cfg.req_timeout_ms;
    cfg.pipe_hb_interval_ms = base_cfg.hb_interval_ms;
    cfg.pipe_hb_timeout_ms = base_cfg.hb_timeout_ms;
    cfg.crc_profile = static_cast<odx_crc_profile_t>(base_cfg.crc_profile);
    cfg.strict_hd6 = base_cfg.strict_hd6;
    cfg.transport_caps = base_cfg.transport_caps;
}

inline odx_status_t reinit_dgram_tx_endpoint(odx_link_t &link, uint16_t d_mtu, bool allow_null_dgram_io) noexcept {
    odx_dgram_tx_cfg_t utx_cfg = link.dgram_tx.cfg;
    if ((utx_cfg.tx_buf == nullptr) || (!allow_null_dgram_io && (utx_cfg.io == nullptr))) { return ODX_OK; }
    odx_status_t st = odx_dgram_tx_init(&link.dgram_tx, &utx_cfg);
    if (st == ODX_OK) {
        st = odx_dgram_tx_configure_mtu(&link.dgram_tx, d_mtu, link.cfg.crc_profile, link.cfg.strict_hd6);
    }
    if (st == ODX_OK) {
        odx_dgram_tx_set_dst_node_id(&link.dgram_tx, link.dst_node_id);
        if (link.unified_mode) { link.has_dgram_tx = true; }
    }
    return st;
}

inline odx_status_t reinit_dgram_endpoints(odx_link_t &link, uint16_t node_id, uint16_t d_mtu, bool allow_null_dgram_io,
                                           uint32_t prev_seq, uint32_t prev_frag_gid) noexcept {
    odx_dgram_rx_cfg_t urx_cfg = link.dgram_rx.cfg;
    odx_status_t st = odx_dgram_rx_init(&link.dgram_rx, &urx_cfg);
    if (st == ODX_OK) {
        odx_dgram_rx_set_local_node_id(&link.dgram_rx, node_id);
        st = odx_dgram_rx_configure_mtu(&link.dgram_rx, d_mtu, link.cfg.crc_profile, link.cfg.strict_hd6);
    }
    if (st == ODX_OK) { st = reinit_dgram_tx_endpoint(link, d_mtu, allow_null_dgram_io); }
    if (st == ODX_OK) {
        link.dgram_tx.seq_num = prev_seq;
        link.dgram_tx.frag_group_id = prev_frag_gid;
        link.negotiated_dgram_mtu = link.dgram_rx.effective_max_frame;
    }
    return st;
}

struct PipeReinitArgs {
    const odx_pipe_io_t *pipe_io;
    void *pipe_ctx;
    uint8_t *pipe_rx_buf;
    size_t pipe_rx_cap;
    uint8_t *pipe_tx_buf;
    size_t pipe_tx_cap;
};

inline odx_status_t reinit_pipe_session(odx_link_t &link, const PipeReinitArgs &args, uint32_t &out_prev_seq,
                                        uint32_t &out_prev_frag_gid) noexcept {
    uint32_t prev_req_id = link.session.next_req_id;
    out_prev_seq = link.dgram_tx.seq_num;
    out_prev_frag_gid = link.dgram_tx.frag_group_id;
    odx_link_on_disconnect(&link);
    if (link.has_pipe) { odx_session_abort_txn(&link.session, ODX_ERR_IO); }
    odx_link_cancel_pending_schema(&link, ODX_ERR_IO);
    link.staged_param_valid = false;
    link.staged_cmd_valid = false;
    link.remote_dgram_ep = 0U;
    for (uint16_t i = 0U; i < link.entry_count; ++i) {
        if ((link.cfg.entries[i].flags & ODX_LINK_RX_BIND) != 0U) { link.cfg.entries[i].has_last_tx = false; }
    }
    odx_session_cfg_t scfg = link.session.cfg;
    scfg.io = args.pipe_io;
    scfg.io_ctx = args.pipe_ctx;
    scfg.rx_buf = args.pipe_rx_buf;
    scfg.rx_buf_cap = args.pipe_rx_cap;
    scfg.tx_buf = args.pipe_tx_buf;
    scfg.tx_buf_cap = args.pipe_tx_cap;
    odx_status_t st = odx_session_init(&link.session, &scfg);
    if (st == ODX_OK) {
        st = odx_session_configure_mtu(&link.session, link.cfg.pipe_max_frame, link.cfg.crc_profile,
                                       link.cfg.strict_hd6);
    }
    if (st == ODX_OK) {
        if (prev_req_id != 0U) { link.session.next_req_id = prev_req_id; }
        odx_session_set_dst_node_id(&link.session, link.dst_node_id);
        link.has_pipe = true;
        link.circuit_tripped = false;
        link.transport_ready = true;
        link.negotiated_pipe_mtu = link.session.effective_max_frame;
        link.active_crc_profile = link.cfg.crc_profile;
        link.active_strict_hd6 = link.cfg.strict_hd6;
        link.eff_transport_caps = link.cfg.transport_caps;
    }
    return st;
}

inline void handle_stream_sample_cb(const odx_link_t &link, std::unordered_map<uint16_t, LinkRxSample> &rx_map,
                                    const std::unordered_map<uint16_t, AtomicBinding> &atomic_rx, uint16_t id,
                                    uint32_t tick_ms, const odx_link_val_t &v) {
    auto it = rx_map.find(id);
    if (!link.rx_from_reliable && (it != rx_map.end()) &&
        (static_cast<uint32_t>(tick_ms - it->second.tick_ms) >= 0x80000000U)) {
        return;
    }
    rx_map[id] = LinkRxSample{id, v.type, tick_ms, v};
    if (auto ait = atomic_rx.find(id); ait != atomic_rx.end()) { ait->second.store_fn(ait->second.atomic_ptr, v); }
}

inline void ensure_entry_capacity_vec(odx_link_t &link, std::vector<odx_link_entry_t> &entries) {
    if (link.entry_count < link.cfg.entries_cap) { return; }
    size_t new_cap = (entries.size() < 32768U) ? (entries.size() * 2U) : 65535U;
    if (new_cap > entries.size()) {
        entries.resize(new_cap);
        link.cfg.entries = entries.data();
        link.cfg.entries_cap = static_cast<uint16_t>(new_cap);
    }
}

inline void close_link_state_raw(odx_link_t &link) noexcept {
    odx_link_on_disconnect(&link);
    if (link.has_pipe) {
        odx_session_abort_txn(&link.session, ODX_ERR_IO);
        odx_link_cancel_pending_schema(&link, ODX_ERR_IO);
    }
    link.has_pipe = false;
    link.has_dgram_tx = false;
}

inline void store_atomic_param_if_bound(const std::unordered_map<uint16_t, AtomicBinding> &atomic_params, uint16_t id,
                                        const odx_link_val_t &v) {
    if (auto it = atomic_params.find(id); (it != atomic_params.end()) && (v.type == it->second.val_type)) {
        it->second.store_fn(it->second.atomic_ptr, v);
    }
}

inline odx_status_t tl_invoke_cmd_binding(void *ctx, int64_t arg) {
    auto *b = static_cast<CmdBinding *>(ctx);
    ScopedOwnerGuard sguard(tl_sync_cb_owner(), b->owner);
    if (!b->fn) { return ODX_ERR_NOT_SUPPORTED; }
    return static_cast<odx_status_t>(b->fn(arg));
}

inline void tl_push_log_evt(std::vector<PendingLogEvt> &ev_log,
                            const std::function<void(LogLevel, uint32_t, std::string_view)> &cb, odx_log_level_t lvl,
                            uint32_t tick_ms, const char *text) {
    if (cb) {
        ev_log.push_back(
            PendingLogEvt{static_cast<LogLevel>(lvl), tick_ms, std::string((text != nullptr) ? text : "")});
    }
}

inline void tl_push_stream_evt(std::vector<PendingStreamEvt> &ev_stream, bool has_cb, uint16_t id, uint32_t tick_ms,
                               const odx_link_val_t &v) {
    if (has_cb) { ev_stream.push_back(PendingStreamEvt{id, tick_ms, v}); }
}

inline uint32_t tl_resolve_boot_id(uint32_t boot_id, uint32_t fallback_boot_id) noexcept {
    uint32_t eff = (boot_id != 0U) ? boot_id : fallback_boot_id;
    return (eff != 0U) ? eff : 1U;
}

inline void tl_push_reboot_evt(std::vector<PendingRebootEvt> &ev_reboot,
                               const std::function<void(uint16_t, uint32_t, uint32_t)> &cb, uint16_t nid,
                               uint32_t old_boot, uint32_t new_boot) {
    if (cb) { ev_reboot.push_back(PendingRebootEvt{nid, old_boot, new_boot}); }
}

inline void tl_push_err_evt(std::vector<PendingErrEvt> &ev_err, const std::function<void(Status)> &cb,
                            odx_status_t err) {
    if (cb) { ev_err.push_back(PendingErrEvt{to_status(err)}); }
}

inline Status tl_init_link_instance(odx_link_t &link, uint16_t node_id, uint32_t boot_id,
                                    const ThreadedLinkCfg &base_cfg, const LinkInitBuffers &bufs,
                                    odx_link_callbacks_t *cbs, void *owner) noexcept {
    odx_link_cfg_t cfg{};
    populate_link_cfg(cfg, node_id, boot_id, base_cfg, bufs, cbs, owner);
    Status st = to_status(odx_link_init(&link, &cfg));
    if (ok(st) && (base_cfg.peer_node_id != ODX_NODE_ID_ANY)) { odx_link_select_peer(&link, base_cfg.peer_node_id); }
    link.has_pipe = false;
    link.has_dgram_tx = false;
    return st;
}

class ThreadedLinkCoreBase;

inline odx_status_t tl_invoke_param_write_cb(const std::function<Status(uint16_t, const odx_link_val_t &)> &cb,
                                             const ThreadedLinkCoreBase *owner, uint16_t id, const odx_link_val_t *v) {
    if (!cb) { return ODX_OK; }
    ScopedOwnerGuard sguard(tl_sync_cb_owner(), owner);
    return static_cast<odx_status_t>(cb(id, *v));
}

inline void tl_handle_param_changed_cb(const std::unordered_map<uint16_t, AtomicBinding> &atomic_params,
                                       std::vector<PendingParamEvt> &ev_param, bool has_cb, uint16_t id,
                                       const odx_link_val_t *v) {
    if (v == nullptr) { return; }
    store_atomic_param_if_bound(atomic_params, id, *v);
    if (has_cb) { ev_param.push_back(PendingParamEvt{id, *v}); }
}

struct TlStreamCbCtx {
    const odx_link_t &link;
    std::unordered_map<uint16_t, LinkRxSample> &rx_map;
    const std::unordered_map<uint16_t, AtomicBinding> &atomic_rx;
    std::vector<PendingStreamEvt> &ev_stream;
};

inline void tl_handle_stream_cb(const TlStreamCbCtx &sctx,
                                const std::function<void(uint16_t, uint32_t, const odx_link_val_t &)> &on_stream,
                                bool no_id_cbs, bool no_name_cbs, uint16_t id, uint32_t tick_ms,
                                const odx_link_val_t *v) {
    if (v == nullptr) { return; }
    handle_stream_sample_cb(sctx.link, sctx.rx_map, sctx.atomic_rx, id, tick_ms, *v);
    bool has_cb = static_cast<bool>(on_stream) || !no_id_cbs || !no_name_cbs;
    tl_push_stream_evt(sctx.ev_stream, has_cb, id, tick_ms, *v);
}

inline void tl_reinit_dgram_if_ok(odx_status_t &st, odx_link_t &link, uint16_t node_id, uint16_t d_mtu,
                                  bool allow_null_dgram_io, uint32_t prev_seq, uint32_t prev_frag_gid) noexcept {
    if (st == ODX_OK) {
        st = reinit_dgram_endpoints(link, node_id, d_mtu, allow_null_dgram_io, prev_seq, prev_frag_gid);
    }
}

inline void tl_ensure_entry_capacity_if_allowed(odx_link_t &link, std::vector<odx_link_entry_t> &entries, bool in_cb) {
    if (!in_cb) { ensure_entry_capacity_vec(link, entries); }
}

class ThreadedLinkCoreBase {
protected:
    explicit ThreadedLinkCoreBase(uint16_t node_id, const ThreadedLinkCfg &cfg) : node_id_(node_id), base_cfg_(cfg) {}

    ~ThreadedLinkCoreBase() = default;

    void init_core_buffers(uint32_t boot_id, uint32_t fallback_boot_id, const odx_dgram_io_t *dgram_io, void *dgram_ctx,
                           const odx_pipe_io_t *pipe_io, void *pipe_ctx, void (*hello_ep_cb)(void *, uint16_t)) {
        if (node_id_ == ODX_NODE_ID_ANY) {
            init_st_ = Status::BadNodeId;
            return;
        }
        boot_id_ = tl_resolve_boot_id(boot_id, fallback_boot_id);
        dgram_tx_buf_.resize(ODX_MAX_FRAME_SIZE);
        pipe_rx_buf_.resize(2U * static_cast<size_t>(ODX_MAX_FRAME_SIZE));
        pipe_tx_buf_.resize(ODX_MAX_FRAME_SIZE);
        entries_.resize(128U);
        init_link_locked(dgram_io, dgram_ctx, pipe_io, pipe_ctx, hello_ep_cb);
    }

    void init_link_locked(const odx_dgram_io_t *dgram_io, void *dgram_ctx, const odx_pipe_io_t *pipe_io, void *pipe_ctx,
                          void (*hello_ep_cb)(void *, uint16_t)) noexcept {
        cbs_.on_param_write = &ThreadedLinkCoreBase::cb_param_write;
        cbs_.on_param_changed = &ThreadedLinkCoreBase::cb_param_changed;
        cbs_.on_stream = &ThreadedLinkCoreBase::cb_stream;
        cbs_.on_log = &ThreadedLinkCoreBase::cb_log;
        cbs_.on_hello_ep = hello_ep_cb;
        cbs_.on_peer_reboot = &ThreadedLinkCoreBase::cb_peer_reboot;
        cbs_.on_comm_error = &ThreadedLinkCoreBase::cb_comm_error;

        const LinkInitBuffers bufs{dgram_io,
                                   dgram_ctx,
                                   pipe_io,
                                   pipe_ctx,
                                   hello_ep_cb,
                                   dgram_tx_buf_.data(),
                                   dgram_tx_buf_.size(),
                                   pipe_rx_buf_.data(),
                                   pipe_rx_buf_.size(),
                                   pipe_tx_buf_.data(),
                                   pipe_tx_buf_.size(),
                                   entries_.data(),
                                   static_cast<uint16_t>(entries_.size())};
        init_st_ = tl_init_link_instance(link_, node_id_, boot_id_, base_cfg_, bufs, &cbs_, this);
    }

    odx_status_t reinit_pipe_begin_locked(const odx_pipe_io_t *pipe_io, void *pipe_ctx, uint32_t &out_prev_seq,
                                          uint32_t &out_prev_frag_gid) noexcept {
        const PipeReinitArgs args{
            pipe_io, pipe_ctx, pipe_rx_buf_.data(), pipe_rx_buf_.size(), pipe_tx_buf_.data(), pipe_tx_buf_.size()};
        return reinit_pipe_session(link_, args, out_prev_seq, out_prev_frag_gid);
    }

    void reinit_dgram_finish_locked(odx_status_t &st, uint16_t d_mtu, bool allow_null_dgram_io, uint32_t prev_seq,
                                    uint32_t prev_frag_gid) noexcept {
        tl_reinit_dgram_if_ok(st, link_, node_id_, d_mtu, allow_null_dgram_io, prev_seq, prev_frag_gid);
        cv_.notify_all();
    }

    void clear_live_rx_locked() noexcept { rx_map_.clear(); }

    void clear_catalog_cache_locked() noexcept {
        remote_discovered_ = false;
        remote_hello_ = {};
        remote_catalog_.clear();
        remote_by_id_.clear();
        remote_by_name_.clear();
        remote_by_kind_name_.clear();
        remote_stream_names_.clear();
    }

    void clear_remote_state_locked() noexcept {
        clear_catalog_cache_locked();
        clear_live_rx_locked();
    }

    void close_link_state_locked() noexcept {
        close_link_state_raw(link_);
        ev_stream_.clear();
        ev_log_.clear();
        ev_param_.clear();
        ev_reboot_.clear();
        ev_err_.clear();
        cv_.notify_all();
    }

    void ensure_entry_capacity_locked() { tl_ensure_entry_capacity_if_allowed(link_, entries_, in_sync_cb()); }

    bool in_sync_cb() const noexcept { return tl_sync_cb_owner() == this; }
    bool in_worker_thread() const noexcept { return tl_worker_owner() == this; }

    static odx_status_t cb_param_write(void *ctx, uint16_t id, const odx_link_val_t *v) {
        auto *self = static_cast<ThreadedLinkCoreBase *>(ctx);
        return tl_invoke_param_write_cb(self->on_param_write_cb_, self, id, v);
    }

    static void cb_param_changed(void *ctx, uint16_t id, const odx_link_val_t *v) {
        auto *self = static_cast<ThreadedLinkCoreBase *>(ctx);
        tl_handle_param_changed_cb(self->atomic_params_, self->ev_param_, static_cast<bool>(self->on_param_changed_cb_),
                                   id, v);
    }

    static void cb_stream(void *ctx, uint16_t id, uint32_t tick_ms, const odx_link_val_t *v) {
        auto *self = static_cast<ThreadedLinkCoreBase *>(ctx);
        const TlStreamCbCtx sctx{self->link_, self->rx_map_, self->atomic_rx_streams_, self->ev_stream_};
        tl_handle_stream_cb(sctx, self->on_stream_cb_, self->typed_stream_id_cbs_.empty(),
                            self->typed_stream_name_cbs_.empty(), id, tick_ms, v);
    }

    static void cb_log(void *ctx, odx_log_level_t lvl, uint32_t tick_ms, const char *text) {
        auto *self = static_cast<ThreadedLinkCoreBase *>(ctx);
        tl_push_log_evt(self->ev_log_, self->on_log_cb_, lvl, tick_ms, text);
    }

    static void cb_peer_reboot(void *ctx, uint16_t nid, uint32_t old_boot, uint32_t new_boot) {
        auto *self = static_cast<ThreadedLinkCoreBase *>(ctx);
        self->rx_map_.clear();
        tl_push_reboot_evt(self->ev_reboot_, self->on_reboot_cb_, nid, old_boot, new_boot);
    }

    static void cb_comm_error(void *ctx, odx_status_t err, const odx_hdr_t *) {
        auto *self = static_cast<ThreadedLinkCoreBase *>(ctx);
        tl_push_err_evt(self->ev_err_, self->on_err_cb_, err);
    }

    static odx_status_t invoke_cmd_handler(void *ctx, int64_t arg) { return tl_invoke_cmd_binding(ctx, arg); }

    uint16_t node_id_{0x0100U};
    uint32_t boot_id_{0U};
    ThreadedLinkCfg base_cfg_{};
    Status init_st_{Status::Ok};
    std::vector<uint8_t> dgram_tx_buf_{};
    std::vector<uint8_t> pipe_rx_buf_{};
    std::vector<uint8_t> pipe_tx_buf_{};
    mutable std::vector<odx_link_entry_t> entries_{};
    std::unordered_map<uint16_t, AtomicBinding> atomic_params_{};
    std::unordered_map<uint16_t, AtomicBinding> atomic_tx_streams_{};
    std::unordered_map<uint16_t, AtomicBinding> atomic_rx_streams_{};
    std::unordered_map<std::string, AtomicBinding> atomic_rx_by_name_{};
    std::unordered_map<uint16_t, LinkRxSample> rx_map_{};
    std::deque<CmdBinding> cmd_handlers_{};
    odx_link_callbacks_t cbs_{};
    mutable odx_link_t link_{};
    bool remote_discovered_{false};
    LinkHelloInfo remote_hello_{};
    std::vector<LinkRemoteEntry> remote_catalog_{};
    std::unordered_map<uint32_t, size_t> remote_by_id_{};
    std::unordered_map<std::string, size_t> remote_by_name_{};
    std::unordered_map<std::string, size_t> remote_by_kind_name_{};
    std::unordered_map<uint16_t, std::string> remote_stream_names_{};
    std::unordered_map<uint16_t, std::string> local_rx_stream_names_{};
    uint32_t catalog_cache_hits_{0U};
    mutable std::mutex life_mtx_{};
    mutable std::mutex op_mtx_{};
    mutable std::recursive_mutex mtx_{};
    std::condition_variable_any cv_{};
    std::thread worker_{};
    uint32_t active_polls_{0U};
    std::atomic<bool> worker_running_{false};
    std::atomic<bool> stop_requested_{false};
    std::function<void(uint16_t, uint32_t, const odx_link_val_t &)> on_stream_cb_{};
    std::unordered_map<uint16_t, TypedStreamCb> typed_stream_id_cbs_{};
    std::unordered_map<std::string, TypedStreamCb> typed_stream_name_cbs_{};
    std::function<void(LogLevel, uint32_t, std::string_view)> on_log_cb_{};
    std::function<Status(uint16_t, const odx_link_val_t &)> on_param_write_cb_{};
    std::function<void(uint16_t, const odx_link_val_t &)> on_param_changed_cb_{};
    std::function<void(uint16_t, uint32_t, uint32_t)> on_reboot_cb_{};
    std::function<void(Status)> on_err_cb_{};
    std::vector<PendingStreamEvt> ev_stream_{};
    std::vector<PendingLogEvt> ev_log_{};
    std::vector<PendingParamEvt> ev_param_{};
    std::vector<PendingRebootEvt> ev_reboot_{};
    std::vector<PendingErrEvt> ev_err_{};
};

} /* namespace host_detail */
/** @endcond */
} /* namespace odx */

#endif /* ORDATRIX_HOST_DETAIL_THREADED_LINK_CORE_HPP */
