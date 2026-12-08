/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_threaded_link_api.hpp
 * @brief Shared high-level command, streaming, logging, and parameter RPC methods for threaded
 * links.
 */
#ifndef ORDATRIX_HOST_DETAIL_THREADED_LINK_API_HPP
#define ORDATRIX_HOST_DETAIL_THREADED_LINK_API_HPP

#include <chrono>
#include <mutex>
#include <optional>
#include <string_view>
#include <utility>

#include "ordatrix/detail/odx_threaded_link_xfer.hpp"

namespace odx {
namespace host_detail {

/** @cond INTERNAL */

inline Status find_enum_label_wire(const LinkRemoteEntry &entry, std::string_view label,
                                   odx_link_val_t &out_wire) noexcept {
    if (!entry.is_enum()) { return Status::InvalidArg; }
    for (const auto &it : entry.enum_items) {
        if (it.name == label) {
            odx_link_val_t box{};
            box.type = ODX_VAL_I64;
            box.v.i64 = it.value;
            return convert_box_for(box, static_cast<uint8_t>(entry.val_type), out_wire);
        }
    }
    return Status::OutOfRange;
}

template <typename Fn> inline Status run_with_sbo_retry(uint32_t timeout_ms, std::optional<bool> force_sbo, Fn &&fn) {
    const auto started = std::chrono::steady_clock::now();
    Status st = fn(force_sbo.value_or(false), timeout_ms);
    if ((st == Status::SboNotArmed) && !force_sbo.has_value()) {
        const auto elapsed = static_cast<uint32_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count());
        const uint32_t rem = (timeout_ms > elapsed) ? (timeout_ms - elapsed) : 1U;
        st = fn(true, rem);
    }
    return st;
}

struct HostCmdRegCtx {
    odx_link_t &link;
    std::recursive_mutex &mtx;
    std::vector<odx_link_entry_t> &entries;
    bool in_cb;
};

inline Status tl_bind_c_cmd(const HostCmdRegCtx &ctx, uint16_t id, std::string_view name, odx_cmd_fn_t fn,
                            void *user_ctx, Access access) {
    if (ctx.in_cb) { return Status::TxBusy; }
    char cname[ODX_LINK_NAME_MAX]{};
    if (!odx::detail::copy_link_name(name, cname)) { return Status::InvalidArg; }
    std::lock_guard<std::recursive_mutex> lk(ctx.mtx);
    ensure_entry_capacity_vec(ctx.link, ctx.entries);
    return to_status(odx_link_cmd_bind(&ctx.link, id, cname, fn, user_ctx, static_cast<uint8_t>(access)));
}

inline Status tl_add_c_cmd(const HostCmdRegCtx &ctx, std::string_view name, odx_cmd_fn_t fn, void *user_ctx,
                           const CmdOpts &opts) {
    if (ctx.in_cb) { return Status::TxBusy; }
    char cname[ODX_LINK_NAME_MAX]{};
    if (!odx::detail::copy_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
    const odx_cmd_opts_t copts = odx::detail::build_c_cmd_opts(opts);
    std::lock_guard<std::recursive_mutex> lk(ctx.mtx);
    ensure_entry_capacity_vec(ctx.link, ctx.entries);
    return to_status(odx_link_cmd_add(&ctx.link, cname, fn, user_ctx, &copts));
}

template <typename Fn>
inline Status tl_bind_cpp_cmd(const HostCmdRegCtx &ctx, uint16_t id, std::string_view name, Fn &&handler,
                              std::deque<CmdBinding> &cmd_handlers, ThreadedLinkCoreBase *owner, Access access) {
    if (ctx.in_cb) { return Status::TxBusy; }
    char cname[ODX_LINK_NAME_MAX]{};
    if (!odx::detail::copy_link_name(name, cname)) { return Status::InvalidArg; }
    std::lock_guard<std::recursive_mutex> lk(ctx.mtx);
    ensure_entry_capacity_vec(ctx.link, ctx.entries);
    cmd_handlers.push_back(CmdBinding{owner, [fn = std::forward<Fn>(handler)](int64_t arg) mutable -> Status {
                                          return static_cast<Status>(odx::detail::invoke_cpp_cmd(fn, arg));
                                      }});
    odx_status_t st = odx_link_cmd_bind(&ctx.link, id, cname, &tl_invoke_cmd_binding, &cmd_handlers.back(),
                                        static_cast<uint8_t>(access));
    if (st != ODX_OK) { cmd_handlers.pop_back(); }
    return to_status(st);
}

/** @endcond */

/** @brief Local command registration and remote parameter write mixin for threaded links. */
template <typename ControlBase> class ThreadedLinkParamApi : public ThreadedLinkXfer<ControlBase> {
    using XferBase = ThreadedLinkXfer<ControlBase>;

public:
    using XferBase::stream;
    using XferBase::XferBase;

    ThreadedLinkParamApi(const ThreadedLinkParamApi &) = delete;
    ThreadedLinkParamApi &operator=(const ThreadedLinkParamApi &) = delete;
    ~ThreadedLinkParamApi() = default;

    /** @brief Bind local C command handler under explicit `id` and `name`. */
    Status cmd(uint16_t id, std::string_view name, odx_cmd_fn_t fn, void *ctx = nullptr,
               Access access = Access::ReadWrite) {
        const HostCmdRegCtx rctx{this->link_, this->mtx_, this->entries_, this->in_sync_cb()};
        return tl_bind_c_cmd(rctx, id, name, fn, ctx, access);
    }

    /** @brief Bind local command handler callable under `id` and `name`. */
    template <detail::CppCmdCallable Fn>
    Status cmd(uint16_t id, std::string_view name, Fn &&handler, Access access = Access::ReadWrite) {
        const HostCmdRegCtx rctx{this->link_, this->mtx_, this->entries_, this->in_sync_cb()};
        return tl_bind_cpp_cmd(rctx, id, name, std::forward<Fn>(handler), this->cmd_handlers_, this, access);
    }

    /** @brief Register local C command handler in a single declarative call under `name`. */
    Status cmd(std::string_view name, odx_cmd_fn_t fn, void *ctx = nullptr, const CmdOpts &opts = {}) {
        const HostCmdRegCtx rctx{this->link_, this->mtx_, this->entries_, this->in_sync_cb()};
        return tl_add_c_cmd(rctx, name, fn, ctx, opts);
    }

    /** @brief Register local C command handler under `name` with `ModeFlags`. */
    Status cmd(std::string_view name, odx_cmd_fn_t fn, void *ctx, ModeFlags flags) {
        CmdOpts co{};
        return detail::build_cmd_opts_from_flags(flags, co) ? cmd(name, fn, ctx, co) : Status::InvalidArg;
    }

    /** @brief Register contextless local C command handler under `name` with `ModeFlags`. */
    Status cmd(std::string_view name, odx_cmd_fn_t fn, ModeFlags flags) { return cmd(name, fn, nullptr, flags); }

    /** @brief Register local command handler in a single declarative call under `name`. */
    template <detail::CppCmdCallable Fn> Status cmd(std::string_view name, Fn &&handler, const CmdOpts &opts = {}) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        char cname[ODX_LINK_NAME_MAX]{};
        if (!detail::copy_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        const odx_cmd_opts_t copts = detail::build_c_cmd_opts(opts);
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        this->ensure_entry_capacity_locked();
        this->cmd_handlers_.push_back(CmdBinding{this, [fn = std::forward<Fn>(handler)](int64_t arg) mutable -> Status {
                                                     return static_cast<Status>(detail::invoke_cpp_cmd(fn, arg));
                                                 }});
        odx_status_t st = odx_link_cmd_add(&this->link_, cname, &ThreadedLinkCoreBase::invoke_cmd_handler,
                                           &this->cmd_handlers_.back(), &copts);
        if (st != ODX_OK) { this->cmd_handlers_.pop_back(); }
        return to_status(st);
    }

    /** @brief Register local C++ command handler under `name` with `ModeFlags`. */
    template <detail::CppCmdCallable Fn> Status cmd(std::string_view name, Fn &&handler, ModeFlags flags) {
        CmdOpts co{};
        return detail::build_cmd_opts_from_flags(flags, co) ? cmd(name, std::forward<Fn>(handler), co)
                                                            : Status::InvalidArg;
    }

    /** @brief Alias for binding a local command handler callable under `id` and `name`. */
    template <typename Fn>
    Status cmd_bind(uint16_t id, std::string_view name, Fn &&handler, Access access = Access::ReadWrite) {
        return cmd(id, name, std::forward<Fn>(handler), access);
    }

    /** @brief Synchronously write remote parameter `id` (auto-selecting SBO from catalog if unset). */
    template <LinkScalar T>
    Status param_set(uint16_t id, T val, uint32_t timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS,
                     std::optional<bool> force_sbo = std::nullopt) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        odx_link_val_t box = LinkValueTraits<T>::box(val);
        uint8_t target_type = 0U;
        bool use_sbo = force_sbo.value_or(false);
        if (auto entry = this->find_remote(id, LinkKind::Param)) {
            target_type = static_cast<uint8_t>(entry->val_type);
            if (!force_sbo.has_value()) { use_sbo = entry->is_sbo(); }
        }
        odx_link_val_t wire{};
        Status cst = convert_box_for(box, target_type, wire);
        return ok(cst) ? this->param_set_wire(id, wire, use_sbo, timeout_ms) : cst;
    }

    /** @brief Synchronously write remote parameter `name` using discovered metadata or deterministic ID. */
    template <LinkScalar T>
    Status param_set(std::string_view name, T val, uint32_t timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS,
                     std::optional<bool> force_sbo = std::nullopt) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        if (auto entry = this->find_remote(name, LinkKind::Param)) {
            odx_link_val_t box = LinkValueTraits<T>::box(val);
            odx_link_val_t wire{};
            Status cst = convert_box_for(box, static_cast<uint8_t>(entry->val_type), wire);
            return ok(cst) ? this->param_set_wire(entry->id, wire, force_sbo.value_or(entry->is_sbo()), timeout_ms)
                           : cst;
        }
        bool discovered = false;
        {
            std::lock_guard<std::recursive_mutex> lk(this->mtx_);
            discovered = this->remote_discovered_;
        }
        if (discovered) { return Status::SchemaUnknown; }
        const uint16_t fid = odx::name_id(name);
        if (fid == 0U) { return Status::InvalidArg; }
        const odx_link_val_t box = LinkValueTraits<T>::box(val);
        return run_with_sbo_retry(timeout_ms, force_sbo, [&](bool use_sbo, uint32_t rem) {
            return this->param_set_wire(fid, box, use_sbo, rem);
        });
    }

    /** @brief Synchronously write remote parameter `name` with `RpcOpts`. */
    template <LinkScalar T> Status param_set(std::string_view name, T val, RpcOpts opts) {
        if (!detail::rpc_opts_valid(opts)) { return Status::InvalidArg; }
        return param_set<T>(name, val, opts.timeout_ms, detail::rpc_sbo_override(opts));
    }

    /** @brief Synchronously write remote parameter `name` with `ModeFlags`. */
    template <LinkScalar T> Status param_set(std::string_view name, T val, ModeFlags flags) {
        std::optional<bool> sbo{};
        if (!detail::mode_flags_to_rpc_sbo(flags, sbo)) { return Status::InvalidArg; }
        return param_set<T>(name, val, ODX_DEFAULT_REQ_TIMEOUT_MS, sbo);
    }

    /** @brief Synchronously write remote enumerated parameter `id` by enumerator label string. */
    Status param_set(uint16_t id, std::string_view label, uint32_t timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS,
                     std::optional<bool> force_sbo = std::nullopt) {
        return param_set_enum_entry(this->find_remote(id, LinkKind::Param), label, timeout_ms, force_sbo);
    }

    /** @brief Synchronously write remote enumerated parameter `id` by C-string enumerator label. */
    Status param_set(uint16_t id, const char *label, uint32_t timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS,
                     std::optional<bool> force_sbo = std::nullopt) {
        if (label == nullptr) { return Status::InvalidArg; }
        return param_set(id, std::string_view(label), timeout_ms, force_sbo);
    }

    /** @brief Synchronously write remote enumerated parameter `id` by label with `RpcOpts`. */
    Status param_set(uint16_t id, std::string_view label, RpcOpts opts) {
        if (!detail::rpc_opts_valid(opts)) { return Status::InvalidArg; }
        return param_set(id, label, opts.timeout_ms, detail::rpc_sbo_override(opts));
    }

    /** @brief Synchronously write remote enumerated parameter `id` by C-string label with `RpcOpts`. */
    Status param_set(uint16_t id, const char *label, RpcOpts opts) {
        if (!detail::rpc_opts_valid(opts)) { return Status::InvalidArg; }
        return param_set(id, label, opts.timeout_ms, detail::rpc_sbo_override(opts));
    }

    /** @brief Synchronously write remote enumerated parameter `name` by enumerator label string. */
    Status param_set(std::string_view name, std::string_view label, uint32_t timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS,
                     std::optional<bool> force_sbo = std::nullopt) {
        return param_set_enum_entry(this->find_remote(name, LinkKind::Param), label, timeout_ms, force_sbo);
    }

    /** @brief Synchronously write remote enumerated parameter `name` by C-string enumerator label. */
    Status param_set(std::string_view name, const char *label, uint32_t timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS,
                     std::optional<bool> force_sbo = std::nullopt) {
        if (label == nullptr) { return Status::InvalidArg; }
        return param_set(name, std::string_view(label), timeout_ms, force_sbo);
    }

    /** @brief Synchronously write remote enumerated parameter `name` by label with `RpcOpts`. */
    Status param_set(std::string_view name, std::string_view label, RpcOpts opts) {
        if (!detail::rpc_opts_valid(opts)) { return Status::InvalidArg; }
        return param_set(name, label, opts.timeout_ms, detail::rpc_sbo_override(opts));
    }

    /** @brief Synchronously write remote enumerated parameter `name` by C-string label with `RpcOpts`. */
    Status param_set(std::string_view name, const char *label, RpcOpts opts) {
        if (!detail::rpc_opts_valid(opts)) { return Status::InvalidArg; }
        return param_set(name, label, opts.timeout_ms, detail::rpc_sbo_override(opts));
    }

    /** @brief Synchronously write remote enumerated parameter `name` by label with `ModeFlags`. */
    Status param_set(std::string_view name, std::string_view label, ModeFlags flags) {
        std::optional<bool> sbo{};
        if (!detail::mode_flags_to_rpc_sbo(flags, sbo)) { return Status::InvalidArg; }
        return param_set(name, label, ODX_DEFAULT_REQ_TIMEOUT_MS, sbo);
    }

    /** @brief Synchronously write remote enumerated parameter `name` by C-string label with `ModeFlags`. */
    Status param_set(std::string_view name, const char *label, ModeFlags flags) {
        std::optional<bool> sbo{};
        if (!detail::mode_flags_to_rpc_sbo(flags, sbo)) { return Status::InvalidArg; }
        return param_set(name, label, ODX_DEFAULT_REQ_TIMEOUT_MS, sbo);
    }

private:
    Status param_set_enum_entry(std::optional<LinkRemoteEntry> entry, std::string_view label, uint32_t timeout_ms,
                                std::optional<bool> force_sbo) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        if (!entry) { return Status::SchemaUnknown; }
        odx_link_val_t wire{};
        Status cst = find_enum_label_wire(*entry, label, wire);
        return ok(cst) ? this->param_set_wire(entry->id, wire, force_sbo.value_or(entry->is_sbo()), timeout_ms) : cst;
    }
};

/** @brief Shared public command, parameter read, and unified 1-line RPC API for threaded links. */
template <typename ControlBase> class ThreadedLinkApi : public ThreadedLinkParamApi<ControlBase> {
    using ParamBase = ThreadedLinkParamApi<ControlBase>;

public:
    using ParamBase::cmd;
    using ParamBase::param_set;
    using ParamBase::ParamBase;

    ThreadedLinkApi(const ThreadedLinkApi &) = delete;
    ThreadedLinkApi &operator=(const ThreadedLinkApi &) = delete;
    ~ThreadedLinkApi() = default;

    /** @brief Synchronously read remote parameter `id` into `out_val`. */
    template <LinkScalar T>
    Status param_get(uint16_t id, T &out_val, uint32_t timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS) {
        odx_link_val_t raw{};
        Status st = this->param_get_wire(id, raw, timeout_ms);
        return ok(st) ? extract_scalar<T>(raw, out_val) : st;
    }

    /** @brief Synchronously read remote parameter `name` into `out_val`. */
    template <LinkScalar T>
    Status param_get(std::string_view name, T &out_val, uint32_t timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        if (auto entry = this->find_remote(name, LinkKind::Param)) { return param_get(entry->id, out_val, timeout_ms); }
        bool discovered = false;
        {
            std::lock_guard<std::recursive_mutex> lk(this->mtx_);
            discovered = this->remote_discovered_;
        }
        if (discovered) { return Status::SchemaUnknown; }
        const uint16_t fid = odx::name_id(name);
        if (fid == 0U) { return Status::InvalidArg; }
        return param_get(fid, out_val, timeout_ms);
    }

    /** @brief Synchronously invoke remote command `id` with signed 64-bit `arg`. */
    Status cmd(uint16_t id, int64_t arg = 0, uint32_t timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS,
               std::optional<bool> force_sbo = std::nullopt) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        bool use_sbo = force_sbo.value_or(false);
        if (!force_sbo.has_value()) {
            if (auto entry = this->find_remote(id, LinkKind::Cmd)) { use_sbo = entry->is_sbo(); }
        }
        return this->cmd_wire(id, arg, use_sbo, timeout_ms);
    }

    /** @brief Synchronously invoke remote command `name` using discovered metadata or deterministic ID. */
    Status cmd(std::string_view name, int64_t arg = 0, uint32_t timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS,
               std::optional<bool> force_sbo = std::nullopt) {
        if (this->in_sync_cb()) { return Status::TxBusy; }
        if (auto entry = this->find_remote(name, LinkKind::Cmd)) {
            return this->cmd_wire(entry->id, arg, force_sbo.value_or(entry->is_sbo()), timeout_ms);
        }
        bool discovered = false;
        {
            std::lock_guard<std::recursive_mutex> lk(this->mtx_);
            discovered = this->remote_discovered_;
        }
        if (discovered) { return Status::SchemaUnknown; }
        const uint16_t fid = odx::name_id(name);
        if (fid == 0U) { return Status::InvalidArg; }
        return run_with_sbo_retry(timeout_ms, force_sbo,
                                  [&](bool use_sbo, uint32_t rem) { return this->cmd_wire(fid, arg, use_sbo, rem); });
    }

    /** @brief Synchronously invoke remote command `name` with `RpcOpts`. */
    Status cmd(std::string_view name, int64_t arg, RpcOpts opts) {
        if (!detail::rpc_opts_valid(opts)) { return Status::InvalidArg; }
        return cmd(name, arg, opts.timeout_ms, detail::rpc_sbo_override(opts));
    }

    /** @brief Synchronously invoke remote command `name` with `ModeFlags`. */
    Status cmd(std::string_view name, int64_t arg, ModeFlags flags) {
        std::optional<bool> sbo{};
        if (!detail::mode_flags_to_rpc_sbo(flags, sbo)) { return Status::InvalidArg; }
        return cmd(name, arg, ODX_DEFAULT_REQ_TIMEOUT_MS, sbo);
    }

    /** @brief Synchronously invoke zero-argument remote command `name` with `ModeFlags`. */
    Status cmd(std::string_view name, ModeFlags flags) { return cmd(name, int64_t{0}, flags); }

    /** @brief Synchronously invoke remote command `name` with `RpcOpts` (`Link` symmetry alias). */
    Status cmd_send(std::string_view name, int64_t arg = 0, RpcOpts opts = {}) {
        if (!detail::rpc_opts_valid(opts)) { return Status::InvalidArg; }
        return cmd(name, arg, opts.timeout_ms, detail::rpc_sbo_override(opts));
    }

    /** @brief Synchronously invoke remote command `name` with `ModeFlags` (`Link` symmetry alias). */
    Status cmd_send(std::string_view name, int64_t arg, ModeFlags flags) { return cmd(name, arg, flags); }

    /** @brief Synchronously invoke zero-argument remote command `name` with `ModeFlags`. */
    Status cmd_send(std::string_view name, ModeFlags flags) { return cmd(name, int64_t{0}, flags); }

    /** @brief Unified 1-line remote parameter write (`param_set` alias, scalars or enum labels). */
    template <typename Val>
        requires(LinkScalar<std::decay_t<Val>> || std::convertible_to<Val, std::string_view>)
    Status set(std::string_view name, Val &&val, uint32_t timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS,
               std::optional<bool> force_sbo = std::nullopt) {
        return param_set(name, std::forward<Val>(val), timeout_ms, force_sbo);
    }
    /** @brief Unified 1-line remote parameter write by symbolic `name` with `RpcOpts`. */
    template <typename Val>
        requires(LinkScalar<std::decay_t<Val>> || std::convertible_to<Val, std::string_view>)
    Status set(std::string_view name, Val &&val, RpcOpts opts) {
        return param_set(name, std::forward<Val>(val), opts);
    }
    /** @brief Unified 1-line remote parameter write by symbolic `name` with `ModeFlags`. */
    template <typename Val>
        requires(LinkScalar<std::decay_t<Val>> || std::convertible_to<Val, std::string_view>)
    Status set(std::string_view name, Val &&val, ModeFlags flags) {
        return param_set(name, std::forward<Val>(val), flags);
    }

    /** @brief Unified 1-line synchronous remote parameter read into `out_val`. */
    template <LinkScalar T>
    Status get(std::string_view name, T &out_val, uint32_t timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS) {
        return param_get<T>(name, out_val, timeout_ms);
    }
    /** @brief Unified 1-line synchronous remote parameter read returning `Result<T>`. */
    template <LinkScalar T> Result<T> get(std::string_view name, uint32_t timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS) {
        Result<T> res{};
        res.status = param_get<T>(name, res.value, timeout_ms);
        return res;
    }
    /** @brief Synchronous remote parameter read returning `fallback` on any error. */
    template <LinkScalar T>
    T get_or(std::string_view name, T fallback, uint32_t timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS) {
        T out{};
        return ok(param_get<T>(name, out, timeout_ms)) ? out : fallback;
    }

    /** @brief Unified 1-line synchronous remote command execution (`cmd` alias). */
    Status call(std::string_view name, int64_t arg = 0, uint32_t timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS,
                std::optional<bool> force_sbo = std::nullopt) {
        return cmd(name, arg, timeout_ms, force_sbo);
    }
    /** @brief Synchronously execute remote command `name` with `arg` and `RpcOpts`. */
    Status call(std::string_view name, int64_t arg, RpcOpts opts) { return cmd(name, arg, opts); }
    /** @brief Synchronously execute zero-arg remote command `name` with `RpcOpts`. */
    Status call(std::string_view name, RpcOpts opts) { return cmd(name, int64_t{0}, opts); }
    /** @brief Synchronously execute remote command `name` with `arg` and `ModeFlags`. */
    Status call(std::string_view name, int64_t arg, ModeFlags flags) { return cmd(name, arg, flags); }
    /** @brief Synchronously execute zero-arg remote command `name` with `ModeFlags`. */
    Status call(std::string_view name, ModeFlags flags) { return cmd(name, flags); }
};

} /* namespace host_detail */
} /* namespace odx */

#endif /* ORDATRIX_HOST_DETAIL_THREADED_LINK_API_HPP */
