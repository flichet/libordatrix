/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_threaded_link_local.hpp
 * @brief Shared local parameter and telemetry stream registration base for threaded links.
 */
#ifndef ORDATRIX_HOST_DETAIL_THREADED_LINK_LOCAL_HPP
#define ORDATRIX_HOST_DETAIL_THREADED_LINK_LOCAL_HPP

#include <atomic>
#include <cmath>
#include <mutex>
#include <string_view>
#include <utility>

#include "ordatrix/detail/odx_threaded_link_sync.hpp"

namespace odx {
namespace host_detail {

/** @cond INTERNAL */

template <LinkScalar T> inline Status validate_float_initial(T initial, bool has_limits, T min_v, T max_v) noexcept {
    if (!std::isfinite(initial)) { return Status::NotFinite; }
    if (!has_limits || !std::isfinite(min_v) || !std::isfinite(max_v) || (min_v > max_v)) { return Status::Ok; }
    return ((initial < min_v) || (initial > max_v)) ? Status::OutOfRange : Status::Ok;
}

template <LinkScalar T> inline Status validate_initial_val(T initial, bool has_limits, T min_v, T max_v) noexcept {
    if constexpr (std::is_floating_point_v<T>) {
        return validate_float_initial<T>(initial, has_limits, min_v, max_v);
    } else {
        if (!has_limits || (min_v > max_v)) { return Status::Ok; }
        return ((initial < min_v) || (initial > max_v)) ? Status::OutOfRange : Status::Ok;
    }
}

template <LinkScalar T> inline odx_status_t apply_initial_param_box(odx_link_t &link, T initial) noexcept {
    if (link.entry_count == 0U) { return ODX_OK; }
    odx_link_entry_t *e = &link.cfg.entries[link.entry_count - 1U];
    const odx_link_val_t box = LinkValueTraits<T>::box(initial);
    const odx_status_t lst = odx_link_entry_check_limits(e, &box);
    if (lst != ODX_OK) {
        detail::rollback_link_entry(link, true);
        return lst;
    }
    e->storage = box;
    return ODX_OK;
}

template <LinkScalar T>
inline odx_status_t finish_stream_enum_reg(odx_link_t &link, uint16_t id, bool rx_bind) noexcept {
    if (!rx_bind && ((LinkValueTraits<T>::enum_desc() != nullptr) || (LinkValueTraits<T>::bound_size != 0U))) {
        odx_status_t st = odx_link_set_enum(&link, id, ODX_LINK_KIND_STREAM, LinkValueTraits<T>::enum_desc(),
                                            LinkValueTraits<T>::bound_size);
        if (st != ODX_OK) { detail::rollback_link_entry(link, true); }
        return st;
    }
    if (rx_bind && (LinkValueTraits<T>::bound_size != 0U)) {
        odx_status_t st = odx_link_set_rx_bound_size(&link, id, LinkValueTraits<T>::bound_size);
        if (st != ODX_OK) { detail::rollback_link_entry(link, false); }
        return st;
    }
    return ODX_OK;
}

template <LinkScalar T>
inline Status read_local_param_entry(const odx_link_t &link, const std::unordered_map<uint16_t, AtomicBinding> &atomics,
                                     const odx_link_entry_t *e, T &out) noexcept {
    if (e == nullptr) { return Status::SchemaUnknown; }
    (void)link;
    odx_link_val_t wire{};
    if (auto it = atomics.find(e->id); it != atomics.end()) {
        wire = it->second.load_fn(it->second.atomic_ptr);
        if (!is_val_finite(wire)) { return Status::NotFinite; }
    } else {
        Status st = read_entry_wire(e, wire);
        if (!ok(st)) { return st; }
    }
    return extract_scalar<T>(wire, out);
}

template <LinkScalar T>
inline Status set_local_entry_value(odx_link_entry_t *e, const std::unordered_map<uint16_t, AtomicBinding> &atomics,
                                    T val, bool is_param) noexcept {
    if (e == nullptr) { return Status::SchemaUnknown; }
    odx_link_val_t box = LinkValueTraits<T>::box(val);
    if (!is_val_finite(box)) { return Status::NotFinite; }
    odx_link_val_t wire{};
    Status cst = convert_box_for(box, e->val_type, wire);
    if (!ok(cst)) { return cst; }
    if (!is_val_finite(wire)) { return Status::NotFinite; }
    if (is_param) {
        Status lst = check_local_entry_limits(e, wire);
        if (!ok(lst)) { return lst; }
    }
    e->storage = wire;
    if (auto it = atomics.find(e->id); (it != atomics.end()) && (it->second.val_type == e->val_type)) {
        it->second.store_fn(it->second.atomic_ptr, wire);
    }
    return Status::Ok;
}

/** @endcond */

/** @brief Shared local parameter registration and access base for threaded links. */
template <typename TransportBase> class ThreadedLinkLocalParams : protected ThreadedLinkSync<TransportBase> {
public:
    ThreadedLinkLocalParams(const ThreadedLinkLocalParams &) = delete;
    ThreadedLinkLocalParams &operator=(const ThreadedLinkLocalParams &) = delete;

    /** @brief Register a link-owned typed parameter stored internally. */
    template <LinkScalar T> Status param(uint16_t id, std::string_view name, Access access = Access::ReadWrite) {
        return reg_param_impl<T>(id, name, false, T{}, T{}, access);
    }

    /** @brief Bind an external `std::atomic` variable as a parameter without limits. */
    template <LinkScalar T>
    Status param(uint16_t id, std::string_view name, std::atomic<T> &ref, Access access = Access::ReadWrite) {
        return reg_param_atomic_impl<T>(id, name, ref, false, T{}, T{}, access);
    }

    /** @brief Bind an external `std::atomic` parameter with inclusive `[min_v, max_v]` bounds. */
    template <LinkScalar T>
    Status param(uint16_t id, std::string_view name, std::atomic<T> &ref, T min_v, T max_v,
                 Access access = Access::ReadWrite) {
        return reg_param_atomic_impl<T>(id, name, ref, true, min_v, max_v, access);
    }

    /** @brief Register a link-owned parameter initialized to `initial`. */
    template <LinkScalar T>
    Status param_val(uint16_t id, std::string_view name, T initial, Access access = Access::ReadWrite) {
        return reg_param_val_impl<T>(id, name, initial, false, T{}, T{}, access);
    }

    /** @brief Register a link-owned parameter initialized to `initial` with `[min_v, max_v]` bounds. */
    template <LinkScalar T>
    Status param_val(uint16_t id, std::string_view name, T initial, T min_v, T max_v,
                     Access access = Access::ReadWrite) {
        return reg_param_val_impl<T>(id, name, initial, true, min_v, max_v, access);
    }

    /** @brief Bind an external `std::atomic` parameter in a single declarative call. */
    template <LinkScalar T>
    Status param(std::atomic<T> &ref, std::string_view name, const std::type_identity_t<ParamOpts<T>> &opts = {}) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        char cname[ODX_LINK_NAME_MAX]{};
        odx_param_opts_t copts{};
        if (!detail::copy_link_name(name, cname) || (cname[0] == '\0') || !detail::build_c_param_opts(opts, copts)) {
            return Status::InvalidArg;
        }
        T init_v = ref.load(std::memory_order_relaxed);
        Status vst = validate_initial_val<T>(init_v, false, T{}, T{});
        if (!ok(vst)) { return vst; }
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        this->ensure_entry_capacity_locked();
        const uint16_t prev = this->link_.entry_count;
        odx_status_t st = odx_link_param_add(&this->link_, cname, static_cast<odx_val_type_t>(LinkValueTraits<T>::type),
                                             nullptr, &copts);
        if ((st == ODX_OK) && (this->link_.entry_count > prev)) {
            st = apply_initial_param_box<T>(this->link_, init_v);
            if (st == ODX_OK) {
                const uint16_t eid = this->link_.cfg.entries[this->link_.entry_count - 1U].id;
                this->atomic_params_[eid] = make_atomic_binding<T>(eid, ref);
            }
        }
        return to_status(st);
    }

    /** @brief Bind an external `std::atomic` parameter using compact `ModeFlags`. */
    template <LinkScalar T> Status param(std::atomic<T> &ref, std::string_view name, ModeFlags flags) {
        ParamOpts<T> po{};
        return detail::build_param_opts_from_flags(flags, false, T{}, T{}, po) ? param(ref, name, po)
                                                                               : Status::InvalidArg;
    }

    /** @brief Bind range-bounded external `std::atomic` parameter with optional `ModeFlags`. */
    template <LinkScalar T>
    Status param(std::atomic<T> &ref, std::string_view name, std::type_identity_t<T> min_v,
                 std::type_identity_t<T> max_v, ModeFlags flags = ReadWrite) {
        ParamOpts<T> po{};
        return detail::build_param_opts_from_flags(flags, true, min_v, max_v, po) ? param(ref, name, po)
                                                                                  : Status::InvalidArg;
    }

    /** @brief Register a link-owned parameter in a single declarative call. */
    template <LinkScalar T>
    Status param_val(std::string_view name, T initial = detail::default_param_initial<T>(),
                     const std::type_identity_t<ParamOpts<T>> &opts = {}) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        char cname[ODX_LINK_NAME_MAX]{};
        odx_param_opts_t copts{};
        if (!detail::copy_link_name(name, cname) || (cname[0] == '\0') || !detail::build_c_param_opts(opts, copts)) {
            return Status::InvalidArg;
        }
        Status vst = validate_initial_val<T>(initial, false, T{}, T{});
        if (!ok(vst)) { return vst; }
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        this->ensure_entry_capacity_locked();
        const uint16_t prev = this->link_.entry_count;
        odx_status_t st = odx_link_param_add(&this->link_, cname, static_cast<odx_val_type_t>(LinkValueTraits<T>::type),
                                             nullptr, &copts);
        if ((st == ODX_OK) && (this->link_.entry_count > prev)) {
            st = apply_initial_param_box<T>(this->link_, initial);
        }
        return to_status(st);
    }

    /** @brief Register a link-owned parameter initialized to `initial` with `ModeFlags`. */
    template <LinkScalar T> Status param_val(std::string_view name, T initial, ModeFlags flags) {
        ParamOpts<T> po{};
        return detail::build_param_opts_from_flags(flags, false, T{}, T{}, po) ? param_val<T>(name, initial, po)
                                                                               : Status::InvalidArg;
    }

    /** @brief Register a range-bounded link-owned parameter initialized to `initial`. */
    template <LinkScalar T>
    Status param_val(std::string_view name, T initial, std::type_identity_t<T> min_v, std::type_identity_t<T> max_v,
                     ModeFlags flags = ReadWrite) {
        ParamOpts<T> po{};
        return detail::build_param_opts_from_flags(flags, true, min_v, max_v, po) ? param_val<T>(name, initial, po)
                                                                                  : Status::InvalidArg;
    }

    /** @brief Read local value of registered parameter `id`. */
    template <LinkScalar T> Status local_param_get(uint16_t id, T &out) const {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        return read_local_param_entry<T>(this->link_, this->atomic_params_,
                                         odx_link_find_entry(&this->link_, id, ODX_LINK_KIND_PARAM), out);
    }

    /** @brief Read local value of registered parameter `name`. */
    template <LinkScalar T> Status local_param_get(std::string_view name, T &out) const {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        return read_local_param_entry<T>(this->link_, this->atomic_params_,
                                         find_local_entry(this->link_, name, ODX_LINK_KIND_PARAM, false), out);
    }

    /** @brief Update local value of parameter `id`, syncing bound atomic and enforcing bounds. */
    template <LinkScalar T> Status local_param_set(uint16_t id, T val) {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        return set_local_entry_value<T>(find_local_entry_mut(this->link_, id, ODX_LINK_KIND_PARAM, false),
                                        this->atomic_params_, val, true);
    }

    /** @brief Update local value of parameter `name`, syncing bound atomic and enforcing bounds. */
    template <LinkScalar T> Status local_param_set(std::string_view name, T val) {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        return set_local_entry_value<T>(find_local_entry_mut(this->link_, name, ODX_LINK_KIND_PARAM, false),
                                        this->atomic_params_, val, true);
    }

protected:
    using ThreadedLinkSync<TransportBase>::ThreadedLinkSync;
    ~ThreadedLinkLocalParams() = default;

private:
    template <LinkScalar T>
    Status reg_param_impl(uint16_t id, std::string_view name, bool has_limits, T min_v, T max_v, Access access) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        char cname[ODX_LINK_NAME_MAX]{};
        if (!detail::copy_link_name(name, cname)) { return Status::InvalidArg; }
        odx_link_val_t lo = LinkValueTraits<T>::box(min_v);
        odx_link_val_t hi = LinkValueTraits<T>::box(max_v);
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        this->ensure_entry_capacity_locked();
        odx_status_t st = odx_link_param_bind_val(
            &this->link_, id, cname, static_cast<odx_val_type_t>(LinkValueTraits<T>::type), nullptr, has_limits,
            has_limits ? &lo : nullptr, has_limits ? &hi : nullptr, static_cast<uint8_t>(access));
        if ((st == ODX_OK) &&
            ((LinkValueTraits<T>::enum_desc() != nullptr) || (LinkValueTraits<T>::bound_size != 0U))) {
            st = odx_link_set_enum(&this->link_, id, ODX_LINK_KIND_PARAM, LinkValueTraits<T>::enum_desc(),
                                   LinkValueTraits<T>::bound_size);
            if (st != ODX_OK) { detail::rollback_link_entry(this->link_, true); }
        }
        return to_status(st);
    }

    template <LinkScalar T>
    Status reg_param_atomic_impl(uint16_t id, std::string_view name, std::atomic<T> &ref, bool has_limits, T min_v,
                                 T max_v, Access access) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        T init_v = ref.load(std::memory_order_relaxed);
        Status vst = validate_initial_val<T>(init_v, has_limits, min_v, max_v);
        if (!ok(vst)) { return vst; }
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        Status st = reg_param_impl<T>(id, name, has_limits, min_v, max_v, access);
        if (ok(st)) {
            odx_status_t lst = apply_initial_param_box<T>(this->link_, init_v);
            if (lst != ODX_OK) { return to_status(lst); }
            this->atomic_params_[id] = make_atomic_binding<T>(id, ref);
        }
        return st;
    }

    template <LinkScalar T>
    Status reg_param_val_impl(uint16_t id, std::string_view name, T initial, bool has_limits, T min_v, T max_v,
                              Access access) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        Status vst = validate_initial_val<T>(initial, has_limits, min_v, max_v);
        if (!ok(vst)) { return vst; }
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        Status st = reg_param_impl<T>(id, name, has_limits, min_v, max_v, access);
        return ok(st) ? to_status(apply_initial_param_box<T>(this->link_, initial)) : st;
    }
};

/** @brief Shared local telemetry stream registration and lock helper base for threaded links. */
template <typename TransportBase> class ThreadedLinkLocal : protected ThreadedLinkLocalParams<TransportBase> {
public:
    using ThreadedLinkLocalParams<TransportBase>::param;
    using ThreadedLinkLocalParams<TransportBase>::param_val;
    using ThreadedLinkLocalParams<TransportBase>::local_param_get;
    using ThreadedLinkLocalParams<TransportBase>::local_param_set;

    ThreadedLinkLocal(const ThreadedLinkLocal &) = delete;
    ThreadedLinkLocal &operator=(const ThreadedLinkLocal &) = delete;

    /** @brief Register a link-owned TX telemetry stream sampled at `period_ms`. */
    template <LinkScalar T>
    Status stream_reg(uint16_t id, std::string_view name, uint32_t period_ms = 0U, T initial = T{}) {
        odx_link_val_t box = LinkValueTraits<T>::box(initial);
        if (!is_val_finite(box)) { return Status::NotFinite; }
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        Status st = reg_stream_impl<T>(id, name, period_ms, false);
        if (ok(st) && (this->link_.entry_count > 0U)) {
            this->link_.cfg.entries[this->link_.entry_count - 1U].storage = box;
        }
        return st;
    }

    /** @brief Declare a link-owned RX telemetry stream entry under `id` and `name`. */
    template <LinkScalar T> Status stream_reg_rx(uint16_t id, std::string_view name) {
        return reg_stream_impl<T>(id, name, 0U, true);
    }

    /** @brief Bind an external `std::atomic` source variable for periodic streaming every
     * `period_ms`. */
    template <LinkScalar T>
    Status stream_bind(uint16_t id, std::string_view name, std::atomic<T> &ref, uint32_t period_ms) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        odx_link_val_t box = LinkValueTraits<T>::box(ref.load(std::memory_order_relaxed));
        if (!is_val_finite(box)) { return Status::NotFinite; }
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        Status st = reg_stream_impl<T>(id, name, period_ms, false);
        if (ok(st) && (this->link_.entry_count > 0U)) {
            this->link_.cfg.entries[this->link_.entry_count - 1U].storage = box;
            this->atomic_tx_streams_[id] = make_atomic_binding<T>(id, ref);
        }
        return st;
    }

    /** @brief Bind an external `std::atomic` sink variable updated automatically on inbound stream
     * `id`. */
    template <LinkScalar T> Status stream_bind_rx(uint16_t id, std::string_view name, std::atomic<T> &ref) {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        Status st = reg_stream_impl<T>(id, name, 0U, true);
        if (ok(st)) {
            this->atomic_rx_streams_[id] = make_atomic_binding<T>(id, ref);
            this->local_rx_stream_names_[id] = std::string(name);
        }
        return st;
    }

    /** @brief Bind outbound `std::atomic` stream source under `name` with QoS, deadband, and unit options. */
    template <LinkScalar T> Status stream(std::atomic<T> &ref, std::string_view name, const StreamOpts &opts = {}) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        char cname[ODX_LINK_NAME_MAX]{};
        if (!detail::copy_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        odx_link_val_t box = LinkValueTraits<T>::box(ref.load(std::memory_order_relaxed));
        if (!is_val_finite(box)) { return Status::NotFinite; }
        const odx_stream_opts_t copts = detail::build_c_stream_opts<T>(opts);
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        this->ensure_entry_capacity_locked();
        const uint16_t prev = this->link_.entry_count;
        odx_status_t st = odx_link_stream_add(&this->link_, cname,
                                              static_cast<odx_val_type_t>(LinkValueTraits<T>::type), nullptr, &copts);
        if ((st == ODX_OK) && (this->link_.entry_count > prev)) {
            odx_link_entry_t *e = &this->link_.cfg.entries[this->link_.entry_count - 1U];
            e->storage = box;
            this->atomic_tx_streams_[e->id] = make_atomic_binding<T>(e->id, ref);
        }
        return to_status(st);
    }

    /** @brief Bind outbound `std::atomic` stream source under `name` with period and `ModeFlags`. */
    template <LinkScalar T>
    Status stream(std::atomic<T> &ref, std::string_view name, uint32_t period_ms, ModeFlags flags = Fast) {
        StreamOpts so{};
        return detail::build_stream_opts_from_flags(period_ms, flags, so) ? stream(ref, name, so) : Status::InvalidArg;
    }

    /** @brief Bind event-driven outbound `std::atomic` stream source under `name` with `ModeFlags`. */
    template <LinkScalar T> Status stream(std::atomic<T> &ref, std::string_view name, ModeFlags flags) {
        return stream(ref, name, 0U, flags);
    }

    /** @brief Bind inbound `std::atomic` stream sink under `name` (resolving remote/name ID). */
    template <LinkScalar T>
    Status stream_rx(std::atomic<T> &ref, std::string_view name, const StreamRxOpts &opts = {}) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        char cname[ODX_LINK_REMOTE_NAME_MAX]{};
        if (!detail::copy_remote_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        this->ensure_entry_capacity_locked();
        uint16_t resolved_id = opts.id;
        if (resolved_id == 0U) {
            if (auto it = this->remote_by_kind_name_.find(remote_name_key(name, LinkKind::Stream));
                it != this->remote_by_kind_name_.end()) {
                resolved_id = this->remote_catalog_[it->second].id;
            }
        }
        const uint16_t prev = this->link_.entry_count;
        odx_status_t st =
            odx_link_stream_rx_add_sized(&this->link_, cname, static_cast<odx_val_type_t>(LinkValueTraits<T>::type),
                                         nullptr, resolved_id, LinkValueTraits<T>::bound_size);
        if ((st == ODX_OK) && (this->link_.entry_count > prev)) {
            const uint16_t eid = this->link_.cfg.entries[this->link_.entry_count - 1U].id;
            auto b = make_atomic_binding<T>(eid, ref);
            this->atomic_rx_streams_[eid] = b;
            this->atomic_rx_by_name_[std::string(name)] = b;
            this->local_rx_stream_names_[eid] = std::string(name);
        }
        return to_status(st);
    }

    /** @brief Update the locally cached periodic TX stream value by `id`. */
    template <LinkScalar T> Status local_stream_set(uint16_t id, T val) {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        return set_local_entry_value<T>(find_local_entry_mut(this->link_, id, ODX_LINK_KIND_STREAM, false),
                                        this->atomic_tx_streams_, val, false);
    }

    /** @brief Update the locally cached periodic TX stream value by `name`. */
    template <LinkScalar T> Status local_stream_set(std::string_view name, T val) {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        return set_local_entry_value<T>(find_local_entry_mut(this->link_, name, ODX_LINK_KIND_STREAM, false),
                                        this->atomic_tx_streams_, val, false);
    }

    /** @brief Execute callable `fn` under the link's internal recursive mutex. */
    template <typename Fn> decltype(auto) with_lock(Fn &&fn) const {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        return std::forward<Fn>(fn)();
    }

protected:
    using ThreadedLinkLocalParams<TransportBase>::ThreadedLinkLocalParams;
    ~ThreadedLinkLocal() = default;

private:
    template <LinkScalar T>
    Status reg_stream_impl(uint16_t id, std::string_view name, uint32_t period_ms, bool rx_bind) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        char cname[ODX_LINK_REMOTE_NAME_MAX]{};
        if ((!rx_bind && (name.size() >= ODX_LINK_NAME_MAX)) || !detail::copy_remote_link_name(name, cname)) {
            return Status::InvalidArg;
        }
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        this->ensure_entry_capacity_locked();
        odx_status_t st =
            odx_link_stream_bind_val(&this->link_, id, cname, static_cast<odx_val_type_t>(LinkValueTraits<T>::type),
                                     nullptr, period_ms, rx_bind);
        if (st == ODX_OK) { st = finish_stream_enum_reg<T>(this->link_, id, rx_bind); }
        if ((st == ODX_OK) && rx_bind && !name.empty()) { this->local_rx_stream_names_[id] = std::string(name); }
        return to_status(st);
    }
};

} /* namespace host_detail */
} /* namespace odx */

#endif /* ORDATRIX_HOST_DETAIL_THREADED_LINK_LOCAL_HPP */
