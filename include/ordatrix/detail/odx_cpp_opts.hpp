/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_cpp_opts.hpp
 * @brief Symmetric C++20 `LinkOptMixin` binding, QoS streaming, and auto-SBO RPC wrappers.
 */
#ifndef ORDATRIX_DETAIL_CPP_OPTS_HPP
#define ORDATRIX_DETAIL_CPP_OPTS_HPP

#include <atomic>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <type_traits>
#include <utility>

#include "ordatrix/detail/odx_cpp_opt_structs.hpp"
#include "ordatrix/detail/odx_cpp_rpc_opts.hpp"

namespace odx {

namespace detail {

template <typename Derived> class LinkOptMixin;

/** @brief CRTP base mixin supplying declarative parameter binding methods. */
template <typename Derived> class LinkOptParamMixin : public LinkRpcMixin<Derived> {
    friend Derived;
    friend class LinkOptMixin<Derived>;
    using RpcBase = LinkRpcMixin<Derived>;
    using RpcBase::alloc_cmd_slot, RpcBase::self, RpcBase::self_raw;

    LinkOptParamMixin() noexcept = default;

public:
    using RpcBase::call_async, RpcBase::cmd_send, RpcBase::get_async, RpcBase::log, RpcBase::log_at, RpcBase::param_get,
        RpcBase::param_set, RpcBase::push, RpcBase::set_async, RpcBase::set_unit, RpcBase::stream_last;
    /** @brief Register parameter bound to variable `ref` in a single declarative call. */
    template <LinkScalar T>
    Status param(T &ref, std::string_view name, const std::type_identity_t<ParamOpts<T>> &opts = {}) noexcept {
        char cname[ODX_LINK_NAME_MAX]{};
        odx_param_opts_t copts{};
        if (!copy_link_name(name, cname) || (cname[0] == '\0') || !build_c_param_opts(opts, copts)) {
            return Status::InvalidArg;
        }
        return to_status(
            odx_link_param_add(self_raw(), cname, static_cast<odx_val_type_t>(LinkValueTraits<T>::type), &ref, &copts));
    }

    /** @brief Register parameter bound atomically to `std::atomic<T>` variable `ref`. */
    template <LinkScalar T>
    Status param(std::atomic<T> &ref, std::string_view name,
                 const std::type_identity_t<ParamOpts<T>> &opts = {}) noexcept {
        return param_add_checked_impl<T>(name, ref.load(std::memory_order_acquire), opts, &ref);
    }

    /** @brief Register parameter bound to variable `ref` using compact `ModeFlags`. */
    template <LinkScalar T> Status param(T &ref, std::string_view name, ModeFlags flags) noexcept {
        ParamOpts<T> po{};
        return build_param_opts_from_flags(flags, false, T{}, T{}, po) ? param(ref, name, po) : Status::InvalidArg;
    }

    /** @brief Register parameter bound atomically to `std::atomic<T>` using compact `ModeFlags`. */
    template <LinkScalar T> Status param(std::atomic<T> &ref, std::string_view name, ModeFlags flags) noexcept {
        ParamOpts<T> po{};
        return build_param_opts_from_flags(flags, false, T{}, T{}, po) ? param(ref, name, po) : Status::InvalidArg;
    }

    /** @brief Register range-bounded parameter bound to `ref` with optional `ModeFlags`. */
    template <LinkScalar T>
    Status param(T &ref, std::string_view name, std::type_identity_t<T> min_v, std::type_identity_t<T> max_v,
                 ModeFlags flags = ReadWrite) noexcept {
        ParamOpts<T> po{};
        return build_param_opts_from_flags(flags, true, min_v, max_v, po) ? param(ref, name, po) : Status::InvalidArg;
    }

    /** @brief Register range-bounded atomic parameter bound to `ref` with optional `ModeFlags`. */
    template <LinkScalar T>
    Status param(std::atomic<T> &ref, std::string_view name, std::type_identity_t<T> min_v,
                 std::type_identity_t<T> max_v, ModeFlags flags = ReadWrite) noexcept {
        ParamOpts<T> po{};
        return build_param_opts_from_flags(flags, true, min_v, max_v, po) ? param(ref, name, po) : Status::InvalidArg;
    }

    /** @brief Register link-owned parameter initialized to `initial` in a single declarative call. */
    template <LinkScalar T>
    Status param_val(std::string_view name, T initial = detail::default_param_initial<T>(),
                     const std::type_identity_t<ParamOpts<T>> &opts = {}) noexcept {
        return param_add_checked_impl<T>(name, initial, opts, nullptr);
    }

    /** @brief Register link-owned parameter initialized to `initial` with `ModeFlags`. */
    template <LinkScalar T> Status param_val(std::string_view name, T initial, ModeFlags flags) noexcept {
        ParamOpts<T> po{};
        return build_param_opts_from_flags(flags, false, T{}, T{}, po) ? param_val<T>(name, initial, po)
                                                                       : Status::InvalidArg;
    }

    /** @brief Register range-bounded link-owned parameter initialized to `initial`. */
    template <LinkScalar T>
    Status param_val(std::string_view name, T initial, std::type_identity_t<T> min_v, std::type_identity_t<T> max_v,
                     ModeFlags flags = ReadWrite) noexcept {
        ParamOpts<T> po{};
        return build_param_opts_from_flags(flags, true, min_v, max_v, po) ? param_val<T>(name, initial, po)
                                                                          : Status::InvalidArg;
    }

    /** @brief Register outbound telemetry stream bound to `ref` with QoS, deadband, and unit options. */
    template <LinkScalar T> Status stream(T &ref, std::string_view name, const StreamOpts &opts = {}) noexcept {
        char cname[ODX_LINK_NAME_MAX]{};
        if (!copy_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        const odx_stream_opts_t copts = build_c_stream_opts<T>(opts);
        return to_status(odx_link_stream_add(self_raw(), cname, static_cast<odx_val_type_t>(LinkValueTraits<T>::type),
                                             &ref, &copts));
    }

    /** @brief Register outbound telemetry stream bound atomically to `std::atomic<T>` variable `ref`. */
    template <LinkScalar T>
    Status stream(std::atomic<T> &ref, std::string_view name, const StreamOpts &opts = {}) noexcept {
        char cname[ODX_LINK_NAME_MAX]{};
        if (!copy_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        const odx_link_val_t iv = LinkValueTraits<T>::box(ref.load(std::memory_order_acquire));
        if (!odx_link_val_is_finite_cpp(iv)) { return Status::NotFinite; }
        const odx_stream_opts_t copts = build_c_stream_opts<T>(opts);
        odx_link_t *raw = self_raw();
        const uint16_t prev = raw->entry_count;
        odx_status_t st =
            odx_link_stream_add(raw, cname, static_cast<odx_val_type_t>(LinkValueTraits<T>::type), nullptr, &copts);
        if ((st == ODX_OK) && (raw->entry_count > prev)) {
            odx_link_entry_t *e = &raw->cfg.entries[raw->entry_count - 1U];
            e->storage = iv;
            e->atomic_rw = &atomic_entry_rw<T>;
            e->bound_ptr = &ref;
        }
        return to_status(st);
    }

    /** @brief Register outbound telemetry stream bound to `ref` with period and `ModeFlags`. */
    template <LinkScalar T>
    Status stream(T &ref, std::string_view name, uint32_t period_ms, ModeFlags flags = Fast) noexcept {
        StreamOpts so{};
        return build_stream_opts_from_flags(period_ms, flags, so) ? stream(ref, name, so) : Status::InvalidArg;
    }

    /** @brief Register atomic outbound stream bound to `ref` with period and `ModeFlags`. */
    template <LinkScalar T>
    Status stream(std::atomic<T> &ref, std::string_view name, uint32_t period_ms, ModeFlags flags = Fast) noexcept {
        StreamOpts so{};
        return build_stream_opts_from_flags(period_ms, flags, so) ? stream(ref, name, so) : Status::InvalidArg;
    }

    /** @brief Register event-driven outbound stream bound to `ref` with `ModeFlags`. */
    template <LinkScalar T> Status stream(T &ref, std::string_view name, ModeFlags flags) noexcept {
        return stream(ref, name, 0U, flags);
    }

    /** @brief Register event-driven atomic outbound stream bound to `ref` with `ModeFlags`. */
    template <LinkScalar T> Status stream(std::atomic<T> &ref, std::string_view name, ModeFlags flags) noexcept {
        return stream(ref, name, 0U, flags);
    }

protected:
    /** @cond INTERNAL */
    template <LinkScalar T>
    Status param_add_checked_impl(std::string_view name, T initial, const ParamOpts<T> &opts,
                                  std::atomic<T> *atomic_ref) noexcept {
        char cname[ODX_LINK_NAME_MAX]{};
        odx_param_opts_t copts{};
        if (!copy_link_name(name, cname) || (cname[0] == '\0') || !build_c_param_opts(opts, copts)) {
            return Status::InvalidArg;
        }
        const odx_link_val_t iv = LinkValueTraits<T>::box(initial);
        if (!odx_link_val_is_finite_cpp(iv)) { return Status::NotFinite; }
        odx_link_t *raw = self_raw();
        const uint16_t prev = raw->entry_count;
        odx_status_t st =
            odx_link_param_add(raw, cname, static_cast<odx_val_type_t>(LinkValueTraits<T>::type), nullptr, &copts);
        if ((st == ODX_OK) && (raw->entry_count > prev)) {
            odx_link_entry_t *e = &raw->cfg.entries[raw->entry_count - 1U];
            const odx_status_t lst = odx_link_entry_check_limits(e, &iv);
            if (lst != ODX_OK) {
                rollback_link_entry(*raw, true);
                return to_status(lst);
            }
            e->storage = iv;
            if (atomic_ref != nullptr) {
                e->atomic_rw = &atomic_entry_rw<T>;
                e->bound_ptr = atomic_ref;
            }
        }
        return to_status(st);
    }

    static bool odx_link_val_is_finite_cpp(const odx_link_val_t &v) noexcept {
        if (v.type == ODX_VAL_F32) { return std::isfinite(v.v.f32); }
        if (v.type == ODX_VAL_F64) { return std::isfinite(v.v.f64); }
        return true;
    }
    /** @endcond */
};

/** @brief CRTP mixin supplying declarative `stream_rx` and `cmd` binding methods. */
template <typename Derived> class LinkOptMixin : public LinkOptParamMixin<Derived> {
    friend Derived;
    friend class CompositeLinkForwardMixin<Derived>;
    friend class CompositeLinkNumericMixin<Derived>;
    using ParamBase = LinkOptParamMixin<Derived>;
    using ParamBase::alloc_cmd_slot, ParamBase::self, ParamBase::self_raw;

    LinkOptMixin() noexcept = default;

public:
    using ParamBase::call_async, ParamBase::cmd_send, ParamBase::get_async, ParamBase::log, ParamBase::log_at,
        ParamBase::param, ParamBase::param_get, ParamBase::param_set, ParamBase::push, ParamBase::set_async,
        ParamBase::set_unit, ParamBase::stream, ParamBase::stream_last;

    /** @brief Bind local RX variable `ref` for automatic updates on inbound stream `name`. */
    template <LinkScalar T> Status stream_rx(T &ref, std::string_view name, const StreamRxOpts &opts = {}) noexcept {
        char cname[ODX_LINK_REMOTE_NAME_MAX]{};
        if (!copy_remote_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        uint16_t resolved_id = opts.id;
        if (resolved_id == 0U) {
            if (auto rid = self().find_remote_id(name, LinkKind::Stream)) { resolved_id = *rid; }
        }
        return to_status(odx_link_stream_rx_add_sized(self_raw(), cname,
                                                      static_cast<odx_val_type_t>(LinkValueTraits<T>::type), &ref,
                                                      resolved_id, LinkValueTraits<T>::bound_size));
    }

    /** @brief Bind local atomic `std::atomic<T>` RX variable updated on inbound stream `name`. */
    template <LinkScalar T>
    Status stream_rx(std::atomic<T> &ref, std::string_view name, const StreamRxOpts &opts = {}) noexcept {
        char cname[ODX_LINK_REMOTE_NAME_MAX]{};
        if (!copy_remote_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        uint16_t resolved_id = opts.id;
        if (resolved_id == 0U) {
            if (auto rid = self().find_remote_id(name, LinkKind::Stream)) { resolved_id = *rid; }
        }
        odx_link_t *raw = self_raw();
        const uint16_t prev = raw->entry_count;
        odx_status_t st =
            odx_link_stream_rx_add_sized(raw, cname, static_cast<odx_val_type_t>(LinkValueTraits<T>::type), nullptr,
                                         resolved_id, LinkValueTraits<T>::bound_size);
        if ((st == ODX_OK) && (raw->entry_count > prev)) {
            odx_link_entry_t *e = &raw->cfg.entries[raw->entry_count - 1U];
            e->atomic_rw = &atomic_entry_rw<T>;
            e->bound_ptr = &ref;
        }
        return to_status(st);
    }

    /** @brief Register C command handler callable by `name` with optional SBO requirement. */
    Status cmd(std::string_view name, odx_cmd_fn_t fn, void *ctx = nullptr, const CmdOpts &opts = {}) noexcept {
        char cname[ODX_LINK_NAME_MAX]{};
        if (!copy_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        const odx_cmd_opts_t copts = build_c_cmd_opts(opts);
        return to_status(odx_link_cmd_add(self_raw(), cname, fn, ctx, &copts));
    }

    /** @brief Register C command handler callable by `name` with `ModeFlags`. */
    Status cmd(std::string_view name, odx_cmd_fn_t fn, void *ctx, ModeFlags flags) noexcept {
        CmdOpts co{};
        return build_cmd_opts_from_flags(flags, co) ? cmd(name, fn, ctx, co) : Status::InvalidArg;
    }

    /** @brief Register contextless C command handler callable by `name` with `ModeFlags`. */
    Status cmd(std::string_view name, odx_cmd_fn_t fn, ModeFlags flags) noexcept {
        return cmd(name, fn, nullptr, flags);
    }

    /** @brief Register persistent C++ callable reference as command handler under `name`. */
    template <CppCmdCallable Fn> Status cmd(std::string_view name, Fn &callable, const CmdOpts &opts = {}) noexcept {
        return cmd(
            name, [](void *ctx, int64_t arg) -> odx_status_t { return invoke_cpp_cmd(*static_cast<Fn *>(ctx), arg); },
            &callable, opts);
    }

    /** @brief Register captureless lambda as command handler under `name` (zero RAM slot overhead). */
    template <StatelessCmdLambda Fn> Status cmd(std::string_view name, Fn &&, const CmdOpts &opts = {}) noexcept {
        return cmd(
            name,
            [](void *, int64_t arg) -> odx_status_t {
                std::decay_t<Fn> fn{};
                return invoke_cpp_cmd(fn, arg);
            },
            nullptr, opts);
    }

    /** @brief Register rvalue capturing callable into a fixed zero-heap command slot under `name`. */
    template <CppCmdCallable Fn>
        requires(!std::is_lvalue_reference_v<Fn> && !StatelessCmdLambda<Fn>)
    Status cmd(std::string_view name, Fn &&callable, const CmdOpts &opts = {}) noexcept {
        using DFn = std::decay_t<Fn>;
        LinkFnSlot *slot = alloc_cmd_slot();
        if (slot == nullptr) { return Status::BufferTooSmall; }
        const uint32_t gen = slot->emplace(std::forward<Fn>(callable));
        Status st = cmd(
            name,
            [](void *ctx, int64_t arg) -> odx_status_t {
                auto *s = static_cast<LinkFnSlot *>(ctx);
                DFn *fn = (s != nullptr) ? s->template peek<DFn>() : nullptr;
                return (fn != nullptr) ? invoke_cpp_cmd(*fn, arg) : ODX_ERR_NOT_SUPPORTED;
            },
            slot, opts);
        if (!ok(st)) { slot->clear_if(gen); }
        return st;
    }

    /** @brief Register C++ command callable under `name` with `ModeFlags`. */
    template <CppCmdCallable Fn> Status cmd(std::string_view name, Fn &&callable, ModeFlags flags) noexcept {
        CmdOpts co{};
        return build_cmd_opts_from_flags(flags, co) ? cmd(name, std::forward<Fn>(callable), co) : Status::InvalidArg;
    }
};

} /* namespace detail */

} /* namespace odx */

#endif /* ORDATRIX_DETAIL_CPP_OPTS_HPP */
