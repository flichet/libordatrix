/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_threaded_link_events.hpp
 * @brief Shared event types, atomic bindings, remote catalog indexes, and callback dispatch.
 */
#ifndef ORDATRIX_HOST_DETAIL_THREADED_LINK_EVENTS_HPP
#define ORDATRIX_HOST_DETAIL_THREADED_LINK_EVENTS_HPP

#include <atomic>
#include <bit>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include "ordatrix/ordatrix.hpp"

namespace odx {
/** @cond INTERNAL */
namespace host_detail {

class ThreadedLinkCoreBase;

struct PendingStreamEvt {
    uint16_t id{0U};
    uint32_t tick_ms{0U};
    odx_link_val_t val{};
};

struct PendingLogEvt {
    LogLevel lvl{LogLevel::Info};
    uint32_t tick_ms{0U};
    std::string text{};
};

struct PendingParamEvt {
    uint16_t id{0U};
    odx_link_val_t val{};
};

struct PendingRebootEvt {
    uint16_t node_id{0U};
    uint32_t old_boot{0U};
    uint32_t new_boot{0U};
};

struct PendingErrEvt {
    Status err{Status::Ok};
};

template <LinkScalar T> inline Status extract_scalar(const odx_link_val_t &src, T &out) noexcept {
    if (ok(LinkValueTraits<T>::unbox(src, out))) { return Status::Ok; }
    odx_link_val_t dst{};
    odx_status_t st = odx_link_val_convert(&src, static_cast<uint8_t>(LinkValueTraits<T>::type), &dst);
    if (st != ODX_OK) { return to_status(st); }
    return LinkValueTraits<T>::unbox(dst, out);
}

inline Status convert_box_for(const odx_link_val_t &src, uint8_t target_type, odx_link_val_t &dst) noexcept {
    if ((target_type == 0U) || (src.type == target_type)) {
        dst = src;
        return Status::Ok;
    }
    return to_status(odx_link_val_convert(&src, target_type, &dst));
}

inline const ThreadedLinkCoreBase *&tl_sync_cb_owner() noexcept {
    static thread_local const ThreadedLinkCoreBase *owner = nullptr;
    return owner;
}

inline const ThreadedLinkCoreBase *&tl_worker_owner() noexcept {
    static thread_local const ThreadedLinkCoreBase *owner = nullptr;
    return owner;
}

inline bool *&tl_worker_destroyed_flag() noexcept {
    static thread_local bool *flag = nullptr;
    return flag;
}

struct ScopedDestroyedFlagGuard {
    bool *prev;
    explicit ScopedDestroyedFlagGuard(bool *ptr) noexcept : prev(tl_worker_destroyed_flag()) {
        tl_worker_destroyed_flag() = ptr;
    }
    ~ScopedDestroyedFlagGuard() noexcept { tl_worker_destroyed_flag() = prev; }
    ScopedDestroyedFlagGuard(const ScopedDestroyedFlagGuard &) = delete;
    ScopedDestroyedFlagGuard &operator=(const ScopedDestroyedFlagGuard &) = delete;
};

struct ScopedOwnerGuard {
    const ThreadedLinkCoreBase *&slot;
    const ThreadedLinkCoreBase *prev;
    ScopedOwnerGuard(const ThreadedLinkCoreBase *&s, const ThreadedLinkCoreBase *cur) noexcept : slot(s), prev(s) {
        slot = cur;
    }
    ~ScopedOwnerGuard() noexcept { slot = prev; }
    ScopedOwnerGuard(const ScopedOwnerGuard &) = delete;
    ScopedOwnerGuard &operator=(const ScopedOwnerGuard &) = delete;
};

struct AtomicBinding {
    uint16_t id{0U};
    uint8_t val_type{0U};
    void *atomic_ptr{nullptr};
    odx_link_val_t (*load_fn)(const void *) noexcept {nullptr};
    void (*store_fn)(void *, const odx_link_val_t &) noexcept {nullptr};
};

template <LinkScalar T> inline AtomicBinding make_atomic_binding(uint16_t id, std::atomic<T> &ref) noexcept {
    return AtomicBinding{
        id,
        static_cast<uint8_t>(LinkValueTraits<T>::type),
        static_cast<void *>(&ref),
        [](const void *p) noexcept -> odx_link_val_t {
            T v = static_cast<const std::atomic<T> *>(p)->load(std::memory_order_acquire);
            return LinkValueTraits<T>::box(v);
        },
        [](void *p, const odx_link_val_t &lv) noexcept {
            T v{};
            if (ok(extract_scalar<T>(lv, v))) { static_cast<std::atomic<T> *>(p)->store(v, std::memory_order_release); }
        },
    };
}

inline odx_link_entry_t *find_local_entry_mut(odx_link_t &link, uint16_t id, uint8_t kind, bool rx_bind) noexcept {
    for (uint16_t i = 0U; i < link.entry_count; ++i) {
        odx_link_entry_t *e = &link.cfg.entries[i];
        if ((e->id == id) && (e->kind == kind) && (((e->flags & ODX_LINK_RX_BIND) != 0U) == rx_bind)) { return e; }
    }
    return nullptr;
}

inline odx_link_entry_t *find_local_entry_mut(odx_link_t &link, std::string_view name, uint8_t kind,
                                              bool rx_bind) noexcept {
    for (uint16_t i = 0U; i < link.entry_count; ++i) {
        odx_link_entry_t *e = &link.cfg.entries[i];
        if ((e->kind == kind) && (((e->flags & ODX_LINK_RX_BIND) != 0U) == rx_bind) &&
            (std::string_view(e->name) == name)) {
            return e;
        }
    }
    return nullptr;
}

inline bool is_val_finite(const odx_link_val_t &v) noexcept {
    if (v.type == ODX_VAL_F32) { return std::isfinite(v.v.f32); }
    if (v.type == ODX_VAL_F64) { return std::isfinite(v.v.f64); }
    return (v.type >= ODX_VAL_BOOL) && (v.type <= ODX_VAL_F64);
}

inline Status check_local_entry_limits(const odx_link_entry_t *e, const odx_link_val_t &v) noexcept {
    return to_status(odx_link_entry_check_limits(e, &v));
}

inline bool link_vals_equal(const odx_link_val_t &a, const odx_link_val_t &b) noexcept {
    if (a.type != b.type) { return false; }
    switch (a.type) {
    case ODX_VAL_BOOL:
        return a.v.b == b.v.b;
    case ODX_VAL_I32:
        return a.v.i32 == b.v.i32;
    case ODX_VAL_U32:
        return a.v.u32 == b.v.u32;
    case ODX_VAL_I64:
        return a.v.i64 == b.v.i64;
    case ODX_VAL_U64:
        return a.v.u64 == b.v.u64;
    case ODX_VAL_F32:
        return std::bit_cast<uint32_t>(a.v.f32) == std::bit_cast<uint32_t>(b.v.f32);
    case ODX_VAL_F64:
        return std::bit_cast<uint64_t>(a.v.f64) == std::bit_cast<uint64_t>(b.v.f64);
    default:
        return true;
    }
}

struct AtomicSnapshotItem {
    uint16_t id{0U};
    odx_link_val_t storage{};
};

inline void sync_atomics_locked(odx_link_t &link, const std::unordered_map<uint16_t, AtomicBinding> &bindings,
                                uint8_t kind) noexcept {
    for (const auto &kv : bindings) {
        odx_link_entry_t *e = find_local_entry_mut(link, kv.first, kind, false);
        if ((e != nullptr) && (e->val_type == kv.second.val_type)) {
            odx_link_val_t v = kv.second.load_fn(kv.second.atomic_ptr);
            if (!is_val_finite(v)) { continue; }
            if ((kind == ODX_LINK_KIND_PARAM) && !ok(check_local_entry_limits(e, v))) { continue; }
            e->storage = v;
        }
    }
}

inline void capture_atomic_storage_locked(const odx_link_t &link,
                                          const std::unordered_map<uint16_t, AtomicBinding> &bindings, uint8_t kind,
                                          std::vector<AtomicSnapshotItem> &out) {
    out.clear();
    out.reserve(bindings.size());
    for (const auto &kv : bindings) {
        for (uint16_t i = 0U; i < link.entry_count; ++i) {
            const odx_link_entry_t *e = &link.cfg.entries[i];
            if ((e->id == kv.first) && (e->kind == kind) && ((e->flags & ODX_LINK_RX_BIND) == 0U)) {
                if ((e->val_type == kv.second.val_type) && (kv.second.store_fn != nullptr)) {
                    out.push_back(AtomicSnapshotItem{kv.first, e->storage});
                }
                break;
            }
        }
    }
}

inline void pull_changed_atomics_locked(odx_link_t &link, const std::unordered_map<uint16_t, AtomicBinding> &bindings,
                                        uint8_t kind, const std::vector<AtomicSnapshotItem> &before) noexcept {
    for (const AtomicSnapshotItem &item : before) {
        const auto it = bindings.find(item.id);
        if ((it == bindings.end()) || (it->second.store_fn == nullptr)) { continue; }
        const odx_link_entry_t *e = find_local_entry_mut(link, item.id, kind, false);
        if ((e != nullptr) && (e->val_type == it->second.val_type) && !link_vals_equal(e->storage, item.storage)) {
            it->second.store_fn(it->second.atomic_ptr, e->storage);
        }
    }
}

inline void pull_atomics_locked(odx_link_t &link, const std::unordered_map<uint16_t, AtomicBinding> &bindings,
                                uint8_t kind) noexcept {
    for (const auto &kv : bindings) {
        const odx_link_entry_t *e = find_local_entry_mut(link, kv.first, kind, false);
        if ((e != nullptr) && (e->val_type == kv.second.val_type) && (kv.second.store_fn != nullptr)) {
            kv.second.store_fn(kv.second.atomic_ptr, e->storage);
        }
    }
}

struct CmdBinding {
    ThreadedLinkCoreBase *owner{nullptr};
    std::function<Status(int64_t)> fn{};
};

using TypedStreamCb = std::function<void(uint32_t, const odx_link_val_t &)>;

struct TypedStreamDispatch {
    PendingStreamEvt evt{};
    TypedStreamCb cb{};
};

struct LinkEventBatch {
    std::vector<PendingStreamEvt> stream{};
    std::vector<TypedStreamDispatch> typed{};
    std::vector<PendingLogEvt> log{};
    std::vector<PendingParamEvt> param{};
    std::vector<PendingRebootEvt> reboot{};
    std::vector<PendingErrEvt> err{};
    std::function<void(uint16_t, uint32_t, const odx_link_val_t &)> s_cb{};
    std::function<void(LogLevel, uint32_t, std::string_view)> l_cb{};
    std::function<void(uint16_t, const odx_link_val_t &)> p_cb{};
    std::function<void(uint16_t, uint32_t, uint32_t)> r_cb{};
    std::function<void(Status)> e_cb{};
};

template <typename Fn> inline bool is_callable_empty(const Fn &fn) noexcept {
    using DFn = std::decay_t<Fn>;
    if constexpr (std::is_pointer_v<DFn> || std::is_member_pointer_v<DFn>) {
        return fn == nullptr;
    } else if constexpr (requires(const DFn &f) { f.operator bool(); }) {
        return !static_cast<bool>(fn);
    } else {
        return false;
    }
}

template <LinkScalar T, typename Fn> inline TypedStreamCb make_typed_stream_cb(Fn &&fn) {
    using DFn = std::decay_t<Fn>;
    static_assert(std::invocable<DFn &, T, uint32_t> || std::invocable<DFn &, T>,
                  "on_stream<T> callback must accept (T) or (T, uint32_t)");
    return [cb = DFn(std::forward<Fn>(fn))]([[maybe_unused]] uint32_t tick_ms, const odx_link_val_t &raw) mutable {
        if (is_callable_empty(cb)) { return; }
        T typed{};
        if (!ok(extract_scalar<T>(raw, typed))) { return; }
        if constexpr (std::invocable<DFn &, T, uint32_t>) {
            cb(typed, tick_ms);
        } else {
            cb(typed);
        }
    };
}

template <LinkScalar T, typename Map, typename Key, typename Fn>
inline void assign_typed_stream_cb(Map &map, Key &&key, Fn &&cb) {
    if (is_callable_empty(cb)) {
        map.erase(key);
    } else {
        map[std::forward<Key>(key)] = make_typed_stream_cb<T>(std::forward<Fn>(cb));
    }
}

inline uint32_t remote_key(uint16_t id, LinkKind kind) noexcept {
    return (static_cast<uint32_t>(kind) << 16U) | static_cast<uint32_t>(id);
}

inline std::string remote_name_key(std::string_view name, LinkKind kind) {
    std::string key;
    key.reserve(1U + name.size());
    key.push_back(static_cast<char>(static_cast<uint8_t>(kind)));
    key.append(name);
    return key;
}

inline void rebuild_remote_indexes(const std::vector<LinkRemoteEntry> &catalog,
                                   std::unordered_map<uint32_t, size_t> &by_id,
                                   std::unordered_map<std::string, size_t> &by_name,
                                   std::unordered_map<std::string, size_t> &by_kind_name,
                                   std::unordered_map<uint16_t, std::string> &stream_names) {
    by_id.clear();
    by_name.clear();
    by_kind_name.clear();
    stream_names.clear();
    for (size_t i = 0U; i < catalog.size(); ++i) {
        const auto &e = catalog[i];
        by_id[remote_key(e.id, e.kind)] = i;
        if (!e.name.empty()) {
            by_name[e.name] = i;
            by_kind_name[remote_name_key(e.name, e.kind)] = i;
            if (e.kind == LinkKind::Stream) { stream_names[e.id] = e.name; }
        }
    }
}

inline const odx_link_entry_t *find_local_entry(const odx_link_t &link, std::string_view name, uint8_t kind,
                                                bool rx_bind) noexcept {
    for (uint16_t i = 0U; i < link.entry_count; ++i) {
        const odx_link_entry_t *e = &link.cfg.entries[i];
        if ((e->kind == kind) && (((e->flags & ODX_LINK_RX_BIND) != 0U) == rx_bind) &&
            (std::string_view(e->name) == name)) {
            return e;
        }
    }
    return nullptr;
}

inline const char *find_local_rx_stream_name(const odx_link_t &link, uint16_t id) noexcept {
    for (uint16_t i = 0U; i < link.entry_count; ++i) {
        const odx_link_entry_t *e = &link.cfg.entries[i];
        if ((e->id == id) && (e->kind == ODX_LINK_KIND_STREAM) && ((e->flags & ODX_LINK_RX_BIND) != 0U)) {
            return e->name;
        }
    }
    return nullptr;
}

struct TypedDispatchCtx {
    const odx_link_t &link;
    const std::unordered_map<uint16_t, TypedStreamCb> &id_cbs;
    const std::unordered_map<std::string, TypedStreamCb> &name_cbs;
    const std::unordered_map<uint16_t, std::string> &remote_names;
    const std::unordered_map<uint16_t, std::string> &local_rx_names;
    bool remote_discovered;
};

inline std::string resolve_typed_stream_name(const TypedDispatchCtx &ctx, uint16_t id) {
    if (auto nit = ctx.remote_names.find(id); nit != ctx.remote_names.end()) { return nit->second; }
    if (auto lit = ctx.local_rx_names.find(id); lit != ctx.local_rx_names.end()) { return lit->second; }
    const char *lname = find_local_rx_stream_name(ctx.link, id);
    return ((lname != nullptr) && (lname[0] != '\0')) ? std::string(lname) : std::string{};
}

inline void append_typed_name_dispatch(const TypedDispatchCtx &ctx, const PendingStreamEvt &ev,
                                       std::vector<TypedStreamDispatch> &out) {
    if (ctx.name_cbs.empty()) { return; }
    std::string name = resolve_typed_stream_name(ctx, ev.id);
    if (!name.empty()) {
        if (auto cit = ctx.name_cbs.find(name); cit != ctx.name_cbs.end()) {
            out.push_back(TypedStreamDispatch{ev, cit->second});
        }
        return;
    }
    if (!ctx.remote_discovered) {
        for (const auto &[cb_name, cb] : ctx.name_cbs) {
            if (odx::name_id(cb_name) == ev.id) { out.push_back(TypedStreamDispatch{ev, cb}); }
        }
    }
}

inline void collect_typed_dispatches(const TypedDispatchCtx &ctx, const std::vector<PendingStreamEvt> &events,
                                     std::vector<TypedStreamDispatch> &out) {
    if (events.empty() || (ctx.id_cbs.empty() && ctx.name_cbs.empty())) { return; }
    for (const auto &ev : events) {
        if (auto it = ctx.id_cbs.find(ev.id); it != ctx.id_cbs.end()) {
            out.push_back(TypedStreamDispatch{ev, it->second});
        }
        append_typed_name_dispatch(ctx, ev, out);
    }
}

inline Status read_entry_wire(const odx_link_entry_t *e, odx_link_val_t &out) noexcept {
    if (e == nullptr) { return Status::SchemaUnknown; }
    return to_status(odx_link_entry_read_val(e, &out));
}

template <typename Fn, typename Events>
inline bool dispatch_evt_list(const Fn &cb, const Events &events, const bool *destroyed) {
    if (!cb) { return true; }
    for (const auto &e : events) {
        if constexpr (requires { cb(e.id, e.tick_ms, e.val); }) {
            cb(e.id, e.tick_ms, e.val);
        } else if constexpr (requires { cb(e.lvl, e.tick_ms, e.text); }) {
            cb(e.lvl, e.tick_ms, e.text);
        } else if constexpr (requires { cb(e.id, e.val); }) {
            cb(e.id, e.val);
        } else if constexpr (requires { cb(e.node_id, e.old_boot, e.new_boot); }) {
            cb(e.node_id, e.old_boot, e.new_boot);
        } else {
            cb(e.err);
        }
        if ((destroyed != nullptr) && *destroyed) { return false; }
    }
    return true;
}

inline bool dispatch_typed_list(const std::vector<TypedStreamDispatch> &typed, const bool *destroyed) {
    for (const auto &d : typed) {
        if (d.cb) {
            d.cb(d.evt.tick_ms, d.evt.val);
            if ((destroyed != nullptr) && *destroyed) { return false; }
        }
    }
    return true;
}

inline void dispatch_link_events(const LinkEventBatch &b, const bool *destroyed = nullptr) {
    if (!dispatch_evt_list(b.s_cb, b.stream, destroyed)) { return; }
    if (!dispatch_typed_list(b.typed, destroyed)) { return; }
    if (!dispatch_evt_list(b.l_cb, b.log, destroyed)) { return; }
    if (!dispatch_evt_list(b.p_cb, b.param, destroyed)) { return; }
    if (!dispatch_evt_list(b.r_cb, b.reboot, destroyed)) { return; }
    (void)dispatch_evt_list(b.e_cb, b.err, destroyed);
}

} /* namespace host_detail */
/** @endcond */
} /* namespace odx */

#endif /* ORDATRIX_HOST_DETAIL_THREADED_LINK_EVENTS_HPP */
