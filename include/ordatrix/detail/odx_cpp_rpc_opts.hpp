/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_cpp_rpc_opts.hpp
 * @brief Symmetric C++20 `LinkRpcMixin` for telemetry push, logging, SI units, and symbolic RPCs.
 */
#ifndef ORDATRIX_DETAIL_CPP_RPC_OPTS_HPP
#define ORDATRIX_DETAIL_CPP_RPC_OPTS_HPP

#include <concepts>
#include <cstdint>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>

#include "ordatrix/detail/odx_cpp_opt_structs.hpp"

namespace odx {

namespace detail {

/** @cond INTERNAL */

template <typename Derived> class LinkOptMixin;
template <typename Derived> class LinkOptParamMixin;
template <typename Derived> class LinkRpcMixin;
template <typename Derived> class CompositeLinkForwardMixin;
template <typename Derived> class CompositeLinkNumericMixin;

inline odx_qos_t resolve_stream_push_qos(const odx_link_t *raw, std::string_view name) noexcept {
    for (uint16_t i = 0U; i < raw->entry_count; ++i) {
        const odx_link_entry_t *e = &raw->cfg.entries[i];
        if ((e->kind == static_cast<uint8_t>(ODX_LINK_KIND_STREAM)) && ((e->flags & ODX_LINK_RX_BIND) == 0U) &&
            (std::string_view(e->name) == name)) {
            return ((e->flags & ODX_LINK_RELIABLE) != 0U) ? ODX_QOS_RELIABLE : ODX_QOS_BEST_EFFORT;
        }
    }
    return ODX_QOS_BEST_EFFORT;
}

/** @endcond */

/** @brief CRTP base mixin supplying telemetry push, log emission, unit assignment, and cache reads. */
template <typename Derived> class LinkRpcTelemetryMixin {
    friend Derived;
    friend class LinkRpcMixin<Derived>;

    LinkRpcTelemetryMixin() noexcept = default;

public:
    /** @brief Assign raw `unit_code` and `si_prefix` to local catalog entry matching `name`. */
    Status set_unit(std::string_view name, uint16_t unit_code, int8_t si_prefix = 0) noexcept {
        char cname[ODX_LINK_NAME_MAX]{};
        if (!copy_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        return to_status(odx_set_unit_name(self_raw(), cname, unit_code, si_prefix));
    }

    /** @brief Assign typed `Unit` and `SiPrefix` metadata to local catalog entry matching `name`. */
    Status set_unit(std::string_view name, Unit unit, SiPrefix prefix = SiPrefix::None) noexcept {
        return set_unit(name, static_cast<uint16_t>(unit), static_cast<int8_t>(prefix));
    }

    /** @brief Push one telemetry sample onto stream `name` (inheriting registered QoS). */
    template <LinkScalar T> Status push(std::string_view name, T val, uint32_t tick_ms) noexcept {
        return push(name, val, tick_ms, static_cast<Qos>(resolve_stream_push_qos(self_raw_c(), name)));
    }

    /** @brief Push one telemetry sample onto stream `name` using the link's clock. */
    template <LinkScalar T> Status push(std::string_view name, T val) noexcept {
        return push(name, val, self().current_clock_ms());
    }

    /** @brief Push one telemetry sample onto stream `name` with explicit `Qos` using the link's clock. */
    template <LinkScalar T> Status push(std::string_view name, T val, Qos qos) noexcept {
        return push(name, val, self().current_clock_ms(), qos);
    }

    /** @brief Push one telemetry sample onto stream `name` using `ModeFlags` (`Fast` or `Reliable`). */
    template <LinkScalar T> Status push(std::string_view name, T val, ModeFlags flags) noexcept {
        Qos qos = Qos::BestEffort;
        return mode_flags_to_qos(flags, qos) ? push(name, val, qos) : Status::InvalidArg;
    }

    /** @brief Push one telemetry sample onto stream `name` with explicit `Qos` override. */
    template <LinkScalar T> Status push(std::string_view name, T val, uint32_t tick_ms, Qos qos) noexcept {
        char cname[ODX_LINK_NAME_MAX]{};
        if (!copy_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        const odx_link_val_t lv = LinkValueTraits<T>::box(val);
        return to_status(odx_link_stream_push_name(self_raw(), cname, &lv, tick_ms, static_cast<odx_qos_t>(qos)));
    }

    /** @brief Emit diagnostic log text with explicit `Qos` routing. */
    Status log(LogLevel lvl, std::string_view msg, Qos qos) noexcept {
        return to_status(odx_link_log_n_qos(self_raw(), static_cast<odx_log_level_t>(lvl),
                                            (msg.data() != nullptr) ? msg.data() : "", msg.size(),
                                            static_cast<odx_qos_t>(qos)));
    }

    /** @brief Emit diagnostic log text stamped with `tick_ms` and explicit `Qos` routing. */
    Status log_at(LogLevel lvl, uint32_t tick_ms, std::string_view msg, Qos qos) noexcept {
        return to_status(odx_link_log_at_n_qos(self_raw(), static_cast<odx_log_level_t>(lvl), tick_ms,
                                               (msg.data() != nullptr) ? msg.data() : "", msg.size(),
                                               static_cast<odx_qos_t>(qos)));
    }

    /** @brief Read latest cached scalar sample on inbound stream `name` expecting exact type `T`. */
    template <LinkScalar T>
    Status stream_last(std::string_view name, T &out_val, uint32_t *out_tick_ms = nullptr) const noexcept {
        char cname[ODX_LINK_REMOTE_NAME_MAX]{};
        if (!copy_remote_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        odx_link_val_t lv{};
        odx_status_t st = ODX_ERR_SCHEMA_UNKNOWN;
        if (auto rid = self().find_remote_id(name, LinkKind::Stream)) {
            st = odx_link_stream_last_val(self_raw_c(), *rid, &lv, out_tick_ms);
        } else {
            st = odx_link_stream_last_name(self_raw_c(), cname, &lv, out_tick_ms);
        }
        return (st == ODX_OK) ? LinkValueTraits<T>::unbox(lv, out_val) : to_status(st);
    }

    /** @brief Asynchronously write remote parameter `name` with completion callback `on_done`. */
    template <LinkScalar T, typename Fn>
        requires std::invocable<std::decay_t<Fn> &, const CmdResult &>
    Status param_set(std::string_view name, T val, Fn &&on_done, RpcOpts opts = {}) noexcept {
        if (!rpc_opts_valid(opts)) { return Status::InvalidArg; }
        char cname[ODX_LINK_REMOTE_NAME_MAX]{};
        if (!copy_remote_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        const odx_link_val_t lv = LinkValueTraits<T>::box(val);
        if (auto rid = self().find_remote_id(name, LinkKind::Param)) {
            const bool use_sbo =
                rpc_sbo_override(opts).value_or(self().find_remote_sbo(name, LinkKind::Param).value_or(false));
            return self().start_cmd_slot(std::forward<Fn>(on_done), [&](odx_cmd_done_fn_t cfn, void *ctx) {
                return odx_link_param_set_val(self_raw(), *rid, &lv, use_sbo, opts.timeout_ms, cfn, ctx);
            });
        }
        const int8_t sbo_mode = resolve_sbo_mode(self_raw_c(), name, static_cast<uint8_t>(ODX_LINK_KIND_PARAM), opts,
                                                 self().find_remote_sbo(name, LinkKind::Param));
        return self().start_cmd_slot(std::forward<Fn>(on_done), [&](odx_cmd_done_fn_t cfn, void *ctx) {
            return odx_link_param_set_name_sbo(self_raw(), cname, &lv, sbo_mode, opts.timeout_ms, cfn, ctx);
        });
    }

    /** @brief Fire-and-forget asynchronous remote parameter write by symbolic `name`. */
    template <LinkScalar T> Status param_set(std::string_view name, T val, RpcOpts opts = {}) noexcept {
        return param_set<T>(name, val, [](const CmdResult &) {}, opts);
    }

    /** @brief Asynchronously write remote parameter `name` with completion callback and `ModeFlags`. */
    template <LinkScalar T, typename Fn>
        requires std::invocable<std::decay_t<Fn> &, const CmdResult &>
    Status param_set(std::string_view name, T val, Fn &&on_done, ModeFlags flags) noexcept {
        std::optional<bool> sbo{};
        if (!mode_flags_to_rpc_sbo(flags, sbo)) { return Status::InvalidArg; }
        return param_set<T>(name, val, std::forward<Fn>(on_done), RpcOpts{.sbo = sbo});
    }

    /** @brief Fire-and-forget asynchronous remote parameter write with `ModeFlags`. */
    template <LinkScalar T> Status param_set(std::string_view name, T val, ModeFlags flags) noexcept {
        std::optional<bool> sbo{};
        if (!mode_flags_to_rpc_sbo(flags, sbo)) { return Status::InvalidArg; }
        return param_set<T>(name, val, RpcOpts{.sbo = sbo});
    }

protected:
    /** @cond INTERNAL */
    void clear_cmd_slots() noexcept { self().clear_cmd_slots_impl(); }
    LinkFnSlot *alloc_cmd_slot() noexcept { return self().alloc_cmd_slot_impl(); }
    Derived &self() noexcept { return *static_cast<Derived *>(this); }
    const Derived &self() const noexcept { return *static_cast<const Derived *>(this); }
    odx_link_t *self_raw() noexcept { return self().raw(); }
    const odx_link_t *self_raw_c() const noexcept { return self().raw(); }
    /** @endcond */
};

/** @brief CRTP mixin supplying remote RPC (`cmd_send`, `param_set`, `param_get`, aliases). */
template <typename Derived> class LinkRpcMixin : public LinkRpcTelemetryMixin<Derived> {
    friend Derived;
    friend class LinkOptMixin<Derived>;
    friend class LinkOptParamMixin<Derived>;
    friend class CompositeLinkForwardMixin<Derived>;
    friend class CompositeLinkNumericMixin<Derived>;
    using TelBase = LinkRpcTelemetryMixin<Derived>;
    using TelBase::alloc_cmd_slot, TelBase::self, TelBase::self_raw, TelBase::self_raw_c;

    LinkRpcMixin() noexcept = default;

public:
    using TelBase::log, TelBase::log_at, TelBase::param_set, TelBase::push, TelBase::set_unit, TelBase::stream_last;

    /** @brief Execute remote command `name` asynchronously with completion callback `on_done`. */
    template <typename Fn>
        requires std::invocable<std::decay_t<Fn> &, const CmdResult &>
    Status cmd_send(std::string_view name, int64_t arg, Fn &&on_done, RpcOpts opts = {}) noexcept {
        if (!rpc_opts_valid(opts)) { return Status::InvalidArg; }
        char cname[ODX_LINK_REMOTE_NAME_MAX]{};
        if (!copy_remote_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        if (auto rid = self().find_remote_id(name, LinkKind::Cmd)) {
            const bool use_sbo =
                rpc_sbo_override(opts).value_or(self().find_remote_sbo(name, LinkKind::Cmd).value_or(false));
            return self().start_cmd_slot(std::forward<Fn>(on_done), [&](odx_cmd_done_fn_t cfn, void *ctx) {
                return odx_link_cmd_send(self_raw(), *rid, arg, use_sbo, opts.timeout_ms, cfn, ctx);
            });
        }
        const int8_t sbo_mode = resolve_sbo_mode(self_raw_c(), name, static_cast<uint8_t>(ODX_LINK_KIND_CMD), opts,
                                                 self().find_remote_sbo(name, LinkKind::Cmd));
        return self().start_cmd_slot(std::forward<Fn>(on_done), [&](odx_cmd_done_fn_t cfn, void *ctx) {
            return odx_link_cmd_send_name_sbo(self_raw(), cname, arg, sbo_mode, opts.timeout_ms, cfn, ctx);
        });
    }

    /** @brief Execute zero-argument remote command `name` asynchronously with completion callback `on_done`. */
    template <typename Fn>
        requires std::invocable<std::decay_t<Fn> &, const CmdResult &>
    Status cmd_send(std::string_view name, Fn &&on_done, RpcOpts opts = {}) noexcept {
        return cmd_send(name, 0, std::forward<Fn>(on_done), opts);
    }

    /** @brief Execute remote command `name` asynchronously (default no-op completion callback). */
    Status cmd_send(std::string_view name, int64_t arg = 0, RpcOpts opts = {}) noexcept {
        return cmd_send(name, arg, [](const CmdResult &) {}, opts);
    }

    /** @brief Execute remote command `name` asynchronously with callback and `ModeFlags`. */
    template <typename Fn>
        requires std::invocable<std::decay_t<Fn> &, const CmdResult &>
    Status cmd_send(std::string_view name, int64_t arg, Fn &&on_done, ModeFlags flags) noexcept {
        std::optional<bool> sbo{};
        if (!mode_flags_to_rpc_sbo(flags, sbo)) { return Status::InvalidArg; }
        return cmd_send(name, arg, std::forward<Fn>(on_done), RpcOpts{.sbo = sbo});
    }

    /** @brief Execute zero-argument remote command `name` asynchronously with callback and `ModeFlags`. */
    template <typename Fn>
        requires std::invocable<std::decay_t<Fn> &, const CmdResult &>
    Status cmd_send(std::string_view name, Fn &&on_done, ModeFlags flags) noexcept {
        return cmd_send(name, 0, std::forward<Fn>(on_done), flags);
    }

    /** @brief Execute remote command `name` asynchronously with `arg` and `ModeFlags`. */
    Status cmd_send(std::string_view name, int64_t arg, ModeFlags flags) noexcept {
        std::optional<bool> sbo{};
        if (!mode_flags_to_rpc_sbo(flags, sbo)) { return Status::InvalidArg; }
        return cmd_send(name, arg, RpcOpts{.sbo = sbo});
    }

    /** @brief Execute zero-argument remote command `name` asynchronously with `ModeFlags`. */
    Status cmd_send(std::string_view name, ModeFlags flags) noexcept { return cmd_send(name, 0, flags); }

    /** @brief Read remote parameter `name` asynchronously, converting result into typed `T`. */
    template <LinkScalar T, typename Fn>
        requires std::invocable<std::decay_t<Fn> &, Status, T>
    Status param_get(std::string_view name, Fn &&on_done, uint32_t timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS) noexcept {
        char cname[ODX_LINK_REMOTE_NAME_MAX]{};
        if (!copy_remote_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        auto adapter = [cb = std::forward<Fn>(on_done)](Status st, uint16_t, const odx_link_val_t *v) mutable {
            T typed{};
            Status out_st = st;
            if ((out_st == Status::Ok) && (v != nullptr)) {
                odx_link_val_t conv{};
                const odx_status_t cst = odx_link_val_convert(v, static_cast<uint8_t>(LinkValueTraits<T>::type), &conv);
                out_st = (cst == ODX_OK) ? LinkValueTraits<T>::unbox(conv, typed) : to_status(cst);
            }
            cb(out_st, typed);
        };
        return param_get_raw_async(name, timeout_ms, std::move(adapter));
    }

    /** @brief Read remote parameter `name` asynchronously via raw `odx_link_val_t *` callback. */
    template <typename Fn>
        requires std::invocable<std::decay_t<Fn> &, Status, uint16_t, const odx_link_val_t *>
    Status param_get(std::string_view name, Fn &&on_done, uint32_t timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS) noexcept {
        return param_get_raw_async(name, timeout_ms, std::forward<Fn>(on_done));
    }

    /** @brief Asymmetric-clock-safe alias for `param_set` with callback and `RpcOpts`. */
    template <LinkScalar T, typename Fn>
        requires std::invocable<std::decay_t<Fn> &, const CmdResult &>
    Status set_async(std::string_view name, T val, Fn &&on_done, RpcOpts opts = {}) noexcept {
        return this->template param_set<T>(name, val, std::forward<Fn>(on_done), opts);
    }
    /** @brief Fire-and-forget asynchronous remote parameter write (`param_set` alias). */
    template <LinkScalar T> Status set_async(std::string_view name, T val, RpcOpts opts = {}) noexcept {
        return this->template param_set<T>(name, val, opts);
    }
    /** @brief Asynchronously write remote parameter `name` with callback and `ModeFlags`. */
    template <LinkScalar T, typename Fn>
        requires std::invocable<std::decay_t<Fn> &, const CmdResult &>
    Status set_async(std::string_view name, T val, Fn &&on_done, ModeFlags flags) noexcept {
        return this->template param_set<T>(name, val, std::forward<Fn>(on_done), flags);
    }
    /** @brief Fire-and-forget asynchronous remote parameter write with `ModeFlags`. */
    template <LinkScalar T> Status set_async(std::string_view name, T val, ModeFlags flags) noexcept {
        return this->template param_set<T>(name, val, flags);
    }

    /** @brief Asynchronously invoke remote command `name` with `arg` and callback (`cmd_send` alias). */
    template <typename Fn>
        requires std::invocable<std::decay_t<Fn> &, const CmdResult &>
    Status call_async(std::string_view name, int64_t arg, Fn &&on_done, RpcOpts opts = {}) noexcept {
        return cmd_send(name, arg, std::forward<Fn>(on_done), opts);
    }
    /** @brief Asynchronously invoke zero-arg remote command `name` with callback (`cmd_send` alias). */
    template <typename Fn>
        requires std::invocable<std::decay_t<Fn> &, const CmdResult &>
    Status call_async(std::string_view name, Fn &&on_done, RpcOpts opts = {}) noexcept {
        return cmd_send(name, std::forward<Fn>(on_done), opts);
    }
    /** @brief Fire-and-forget asynchronous remote command invocation (`cmd_send` alias). */
    Status call_async(std::string_view name, int64_t arg = 0, RpcOpts opts = {}) noexcept {
        return cmd_send(name, arg, opts);
    }
    /** @brief Asynchronously invoke remote command `name` with `arg`, callback, and `ModeFlags`. */
    template <typename Fn>
        requires std::invocable<std::decay_t<Fn> &, const CmdResult &>
    Status call_async(std::string_view name, int64_t arg, Fn &&on_done, ModeFlags flags) noexcept {
        return cmd_send(name, arg, std::forward<Fn>(on_done), flags);
    }
    /** @brief Asynchronously invoke zero-arg remote command `name` with callback and `ModeFlags`. */
    template <typename Fn>
        requires std::invocable<std::decay_t<Fn> &, const CmdResult &>
    Status call_async(std::string_view name, Fn &&on_done, ModeFlags flags) noexcept {
        return cmd_send(name, std::forward<Fn>(on_done), flags);
    }
    /** @brief Fire-and-forget asynchronous remote command `name` with `arg` and `ModeFlags`. */
    Status call_async(std::string_view name, int64_t arg, ModeFlags flags) noexcept {
        return cmd_send(name, arg, flags);
    }
    /** @brief Fire-and-forget asynchronous zero-arg remote command `name` with `ModeFlags`. */
    Status call_async(std::string_view name, ModeFlags flags) noexcept { return cmd_send(name, flags); }

    /** @brief Asynchronously read remote parameter `name` into typed `T` (`param_get` alias). */
    template <LinkScalar T, typename Fn>
        requires std::invocable<std::decay_t<Fn> &, Status, T>
    Status get_async(std::string_view name, Fn &&on_done, uint32_t timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS) noexcept {
        return param_get<T>(name, std::forward<Fn>(on_done), timeout_ms);
    }
    /** @brief Asynchronously read remote parameter `name` via raw value callback (`param_get` alias). */
    template <typename Fn>
        requires std::invocable<std::decay_t<Fn> &, Status, uint16_t, const odx_link_val_t *>
    Status get_async(std::string_view name, Fn &&on_done, uint32_t timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS) noexcept {
        return param_get(name, std::forward<Fn>(on_done), timeout_ms);
    }

private:
    /** @cond INTERNAL */
    template <typename Fn>
    Status param_get_raw_async(std::string_view name, uint32_t timeout_ms, Fn &&on_done) noexcept {
        char cname[ODX_LINK_REMOTE_NAME_MAX]{};
        if (!copy_remote_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        using DFn = std::decay_t<Fn>;
        if (auto rid = self().find_remote_id(name, LinkKind::Param)) {
            return self().start_schema_slot(std::forward<Fn>(on_done), [&](LinkSchemaSlots &slots) {
                return odx_link_param_get_async(self_raw(), *rid, timeout_ms, &invoke_pget_slot<DFn>, &slots);
            });
        }
        return self().start_schema_slot(std::forward<Fn>(on_done), [&](LinkSchemaSlots &slots) {
            return odx_link_param_get_name(self_raw(), cname, timeout_ms, &invoke_pget_slot<DFn>, &slots);
        });
    }
    /** @endcond */
};

} /* namespace detail */

} /* namespace odx */

#endif /* ORDATRIX_DETAIL_CPP_RPC_OPTS_HPP */
