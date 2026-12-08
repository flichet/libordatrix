/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_cpp_opt_structs.hpp
 * @brief OMG DDS QoS enum, single-call declarative option structs, and SBO/atomic binding helpers.
 */
#ifndef ORDATRIX_DETAIL_CPP_OPT_STRUCTS_HPP
#define ORDATRIX_DETAIL_CPP_OPT_STRUCTS_HPP

#include <atomic>
#include <concepts>
#include <cstdint>
#include <optional>
#include <string_view>
#include <type_traits>

#include "ordatrix/detail/odx_cpp_core.hpp"
#include "ordatrix/detail/odx_cpp_link_traits.hpp"

namespace odx {

/** @brief Tuning timers, identity, and frame limits shared across `Link`, `Rs422Node`, and `Rs485Node`. */
struct LinkOptions {
    uint16_t node_id = 0U;                             /**< Local node ID (`0` = default `1`, else `1..0xFFFE`). */
    uint32_t boot_id = 0U;                             /**< Local reboot epoch (`0` = auto-derive non-zero ID). */
    uint16_t expected_node_id = ODX_NODE_ID_ANY;       /**< Expected peer node ID (`0` latches first peer). */
    uint16_t peer_node_id = ODX_NODE_ID_ANY;           /**< Optional peer target ID (`!= 0` calls `select_peer`). */
    uint16_t local_dgram_ep = 0U;                      /**< Advertised local datagram endpoint ID. */
    uint16_t dgram_ttl_ms = ODX_DEFAULT_DGRAM_TTL_MS;  /**< Datagram telemetry freshness TTL (ms). */
    uint32_t dgram_flush_interval_ms = 0U;             /**< Automatic datagram flush delay (`0` = manual). */
    uint32_t dgram_watchdog_ms = 0U;                   /**< Datagram silence watchdog timeout (`0` disables). */
    uint32_t pipe_sbo_ttl_ms = ODX_SBO_DEFAULT_TTL_MS; /**< SBO prepare-to-commit expiration window (ms). */
    uint32_t pipe_req_timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS; /**< Reliable RPC / `EVENT_PUSH` timeout (ms). */
    uint32_t pipe_hb_interval_ms = 0U;                         /**< Keepalive / bus poll interval (`0` disables). */
    uint32_t pipe_hb_timeout_ms = 0U;                          /**< Keepalive silence timeout (`0` disables). */
    uint16_t dgram_max_frame = 0U;                             /**< Datagram channel frame ceiling (`0` = default). */
    uint16_t pipe_max_frame = 0U;                              /**< Reliable pipe frame ceiling (`0` = default). */
    CrcProfile crc_profile = CrcProfile::Crc32c;               /**< Initial wire CRC integrity profile. */
    bool strict_hd6 = false;                                   /**< Enforce strict HD=6 length ceilings. */
};

/** @brief Single-call declarative options for registering a catalog parameter. */
template <LinkScalar T = float> struct ParamOpts {
    uint16_t id = 0U;                    /**< Explicit catalog ID (`0` derives deterministic ID from name). */
    std::optional<T> min = std::nullopt; /**< Optional inclusive lower limit (requires `max`). */
    std::optional<T> max = std::nullopt; /**< Optional inclusive upper limit (requires `min`). */
    bool sbo = false;                    /**< Require two-phase `Select-Before-Operate` confirmation. */
    bool double_confirm = false;         /**< Alias for `sbo` (`sbo || double_confirm`). */
    bool read_only = false;              /**< Publish as read-only (`ODX_RO`) when true. */
    Unit unit = Unit::None;              /**< Engineering unit metadata (`Unit::Volt`, etc.). */
    SiPrefix prefix = SiPrefix::None;    /**< Decimal SI prefix scaling (`SiPrefix::Milli`, etc.). */
};

/** @brief Single-call declarative options for registering an outbound telemetry stream. */
struct StreamOpts {
    uint16_t id = 0U;                 /**< Explicit catalog ID (`0` derives deterministic ID from name). */
    uint32_t period_ms = 0U;          /**< Periodic sample interval (`0` = manual `push()` only). */
    uint32_t min_period_ms = 0U;      /**< Minimum permitted remote interval (`0` = same as `period_ms`). */
    double deadband = 0.0;            /**< Send-on-Delta threshold (`0.0` = disabled). */
    uint32_t heartbeat_ms = 0U;       /**< Max silence before forced heartbeat (`0` = disabled). */
    Qos qos = Qos::BestEffort;        /**< Stream reliability policy (`BestEffort` or `Reliable`). */
    Unit unit = Unit::None;           /**< Engineering unit metadata. */
    SiPrefix prefix = SiPrefix::None; /**< Decimal SI prefix scaling. */
    bool writable_period = false;     /**< Allow remote period updates (`ODX_RW`). */
    bool critical = false;            /**< Exempt stream from adaptive throttling (`ODX_LINK_CRITICAL`). */
};

/** @brief Single-call declarative options for binding an inbound stream RX variable. */
struct StreamRxOpts {
    uint16_t id = 0U; /**< Explicit catalog ID (`0` derives deterministic ID / resolves by name). */
};

/** @brief Single-call declarative options for registering a command handler. */
struct CmdOpts {
    uint16_t id = 0U;            /**< Explicit catalog ID (`0` derives deterministic ID from name). */
    bool sbo = false;            /**< Require two-phase `Select-Before-Operate` execution. */
    bool double_confirm = false; /**< Alias for `sbo` (`sbo || double_confirm`). */
};

/** @brief Options controlling remote `param_set` / `cmd_send` execution. */
struct RpcOpts {
    uint32_t timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS; /**< Request completion timeout budget (ms). */
    std::optional<bool> sbo = std::nullopt; /**< Override two-phase SBO (`nullopt` infers from local/remote). */
    std::optional<bool> double_confirm = std::nullopt; /**< Alias override for two-phase confirmation. */
};

/** @brief Derive deterministic non-zero 15-bit catalog ID (`[1..0x7FFF]`) from symbolic `name`. */
inline uint16_t name_id(std::string_view name) noexcept {
    char cname[ODX_LINK_REMOTE_NAME_MAX]{};
    if (!detail::copy_remote_link_name(name, cname)) { return 0U; }
    return odx_link_name_id(cname);
}

/** @cond INTERNAL */
namespace detail {

static_assert(static_cast<uint16_t>(ModeFlags::Fast) == ODX_MODE_FAST);
static_assert(static_cast<uint16_t>(ModeFlags::Reliable) == ODX_MODE_RELIABLE);
static_assert(static_cast<uint16_t>(ModeFlags::ReadWrite) == ODX_MODE_READ_WRITE);
static_assert(static_cast<uint16_t>(ModeFlags::ReadOnly) == ODX_MODE_READ_ONLY);
static_assert(static_cast<uint16_t>(ModeFlags::DoubleConfirm) == ODX_MODE_DOUBLE_CONFIRM);
static_assert(static_cast<uint16_t>(ModeFlags::WritableRate) == ODX_MODE_WRITABLE_RATE);
static_assert(static_cast<uint16_t>(ModeFlags::Critical) == ODX_MODE_CRITICAL);

inline bool rpc_opts_valid(const RpcOpts &opts) noexcept {
    return !(opts.sbo.has_value() && opts.double_confirm.has_value() && (*opts.sbo != *opts.double_confirm));
}

inline std::optional<bool> rpc_sbo_override(const RpcOpts &opts) noexcept {
    return opts.sbo.has_value() ? opts.sbo : opts.double_confirm;
}

inline bool has_local_sbo_entry(const odx_link_t *link, std::string_view name, uint8_t kind) noexcept {
    if ((link == nullptr) || name.empty()) { return false; }
    for (uint16_t i = 0U; i < link->entry_count; ++i) {
        const odx_link_entry_t *e = &link->cfg.entries[i];
        if ((e->kind == kind) && ((e->flags & ODX_LINK_RX_BIND) == 0U) && (std::string_view(e->name) == name)) {
            return (e->flags & ODX_LINK_SBO) != 0U;
        }
    }
    return false;
}

inline int8_t resolve_sbo_mode(const odx_link_t *link, std::string_view name, uint8_t kind, const RpcOpts &opts,
                               std::optional<bool> remote_sbo) noexcept {
    if (const auto ov = rpc_sbo_override(opts); ov.has_value()) { return *ov ? 1 : 0; }
    if (remote_sbo.has_value()) { return *remote_sbo ? 1 : 0; }
    return has_local_sbo_entry(link, name, kind) ? 1 : -1;
}

template <LinkScalar T> inline T default_param_initial() noexcept {
    if constexpr (std::is_enum_v<T> && detail::HasAdlEnumDesc<T>) {
        if (const odx_enum_desc_t *desc = LinkValueTraits<T>::enum_desc();
            (desc != nullptr) && (desc->items != nullptr) && (desc->count > 0U)) {
            for (uint8_t i = 0U; i < desc->count; ++i) {
                if (desc->items[i].val == 0) { return T{}; }
            }
            return static_cast<T>(desc->items[0].val);
        }
        return T{};
    } else {
        return T{};
    }
}

template <LinkScalar T> inline bool atomic_entry_rw(void *bound_ptr, bool is_write, odx_link_val_t *val) noexcept {
    auto *a = static_cast<std::atomic<T> *>(bound_ptr);
    if ((a == nullptr) || (val == nullptr)) { return false; }
    if (is_write) {
        T raw{};
        if (!ok(LinkValueTraits<T>::unbox(*val, raw))) { return false; }
        a->store(raw, std::memory_order_release);
        return true;
    }
    *val = LinkValueTraits<T>::box(a->load(std::memory_order_acquire));
    return true;
}

inline void rollback_link_entry(odx_link_t &raw, bool is_pub) noexcept {
    raw.entry_count--;
    if (is_pub) { raw.pub_count--; }
    raw.cfg.entries[raw.entry_count] = odx_link_entry_t{};
}

template <LinkScalar T>
inline Status attach_enum_or_rollback(odx_link_t &raw, odx_status_t st, uint16_t id, odx_link_kind_t kind) noexcept {
    if ((st == ODX_OK) && ((LinkValueTraits<T>::enum_desc() != nullptr) || (LinkValueTraits<T>::bound_size != 0U))) {
        st = odx_link_set_enum(&raw, id, kind, LinkValueTraits<T>::enum_desc(), LinkValueTraits<T>::bound_size);
        if (st != ODX_OK) { rollback_link_entry(raw, true); }
    }
    return to_status(st);
}

template <LinkScalar T> inline bool build_c_param_opts(const ParamOpts<T> &opts, odx_param_opts_t &out) noexcept {
    if ((opts.min.has_value() != opts.max.has_value()) || (opts.read_only && (opts.sbo || opts.double_confirm))) {
        return false;
    }
    out = {};
    out.id = opts.id;
    out.read_only = opts.read_only;
    out.sbo = opts.sbo || opts.double_confirm;
    out.double_confirm = opts.double_confirm;
    out.flags = opts.read_only ? static_cast<uint8_t>(ODX_RO) : static_cast<uint8_t>(ODX_RW);
    if (out.sbo) { out.flags |= static_cast<uint8_t>(ODX_LINK_SBO); }
    out.has_limits = opts.min.has_value();
    if (out.has_limits) {
        out.min_val = LinkValueTraits<T>::box(*opts.min);
        out.max_val = LinkValueTraits<T>::box(*opts.max);
    }
    out.unit_code = static_cast<uint16_t>(opts.unit);
    out.si_prefix = static_cast<int8_t>(opts.prefix);
    out.enum_def = LinkValueTraits<T>::enum_desc();
    out.bound_size = LinkValueTraits<T>::bound_size;
    return true;
}

template <LinkScalar T = int32_t> inline odx_stream_opts_t build_c_stream_opts(const StreamOpts &opts) noexcept {
    odx_stream_opts_t out{};
    out.id = opts.id;
    out.period_ms = opts.period_ms;
    out.min_period_ms = opts.min_period_ms;
    out.flags = opts.writable_period ? static_cast<uint8_t>(ODX_RW) : static_cast<uint8_t>(ODX_RO);
    if (opts.critical) { out.flags |= static_cast<uint8_t>(ODX_LINK_CRITICAL); }
    out.qos = static_cast<odx_qos_t>(opts.qos);
    out.deadband = opts.deadband;
    out.heartbeat_ms = opts.heartbeat_ms;
    out.unit_code = static_cast<uint16_t>(opts.unit);
    out.si_prefix = static_cast<int8_t>(opts.prefix);
    out.enum_def = LinkValueTraits<T>::enum_desc();
    out.bound_size = LinkValueTraits<T>::bound_size;
    return out;
}

template <typename Fn>
concept StatelessCmdLambda =
    (!std::is_lvalue_reference_v<Fn>) && (!std::is_pointer_v<std::decay_t<Fn>>) &&
    (std::convertible_to<std::decay_t<Fn>, Status (*)(int64_t)> ||
     std::convertible_to<std::decay_t<Fn>, odx_status_t (*)(int64_t)> ||
     std::convertible_to<std::decay_t<Fn>, int (*)(int64_t)> || std::convertible_to<std::decay_t<Fn>, Status (*)()> ||
     std::convertible_to<std::decay_t<Fn>, odx_status_t (*)()> || std::convertible_to<std::decay_t<Fn>, int (*)()>);

template <typename Fn>
concept CppCmdCallable = (!std::is_pointer_v<std::decay_t<Fn>> && !std::is_convertible_v<std::decay_t<Fn>, int64_t> &&
                          (std::invocable<std::decay_t<Fn> &, int64_t> || std::invocable<std::decay_t<Fn> &>));

template <typename Fn> inline odx_status_t invoke_cpp_cmd(Fn &fn, int64_t arg) {
    if constexpr (std::invocable<Fn &, int64_t>) {
        return static_cast<odx_status_t>(fn(arg));
    } else {
        (void)arg;
        return static_cast<odx_status_t>(fn());
    }
}

inline bool mode_flags_raw_bits(ModeFlags flags, uint16_t &bits) noexcept {
    const uint16_t raw = static_cast<uint16_t>(flags);
    if (raw == 0U) {
        bits = 0U;
        return true;
    }
    if (((raw & 0x8000U) == 0U) || ((raw & static_cast<uint16_t>((~0x803FU) & 0xFFFFU)) != 0U) || (raw == 0x8000U)) {
        return false;
    }
    bits = static_cast<uint16_t>(raw & 0x003FU);
    return true;
}

template <LinkScalar T>
inline bool build_param_opts_from_flags(ModeFlags flags, bool has_limits, T min_v, T max_v,
                                        ParamOpts<T> &out) noexcept {
    uint16_t bits = 0U;
    if (!mode_flags_raw_bits(flags, bits)) { return false; }
    constexpr uint16_t kRel = static_cast<uint16_t>(ODX_MODE_RELIABLE) & 0x003FU;
    constexpr uint16_t kRw = static_cast<uint16_t>(ODX_MODE_READ_WRITE) & 0x003FU;
    constexpr uint16_t kRo = static_cast<uint16_t>(ODX_MODE_READ_ONLY) & 0x003FU;
    constexpr uint16_t kSbo = static_cast<uint16_t>(ODX_MODE_DOUBLE_CONFIRM) & 0x003FU;
    constexpr uint16_t kWr = static_cast<uint16_t>(ODX_MODE_WRITABLE_RATE) & 0x003FU;
    constexpr uint16_t kCrit = static_cast<uint16_t>(ODX_MODE_CRITICAL) & 0x003FU;
    if (((bits & (kRel | kWr | kCrit)) != 0U) || (((bits & kRw) != 0U) && ((bits & kRo) != 0U)) ||
        (((bits & kRo) != 0U) && ((bits & kSbo) != 0U))) {
        return false;
    }
    out = {};
    out.read_only = (bits & kRo) != 0U;
    out.sbo = (bits & kSbo) != 0U;
    out.double_confirm = out.sbo;
    if (has_limits) {
        out.min = min_v;
        out.max = max_v;
    }
    return true;
}

inline bool build_stream_opts_from_flags(uint32_t period_ms, ModeFlags flags, StreamOpts &out) noexcept {
    uint16_t bits = 0U;
    if (!mode_flags_raw_bits(flags, bits)) { return false; }
    constexpr uint16_t kRel = static_cast<uint16_t>(ODX_MODE_RELIABLE) & 0x003FU;
    constexpr uint16_t kRw = static_cast<uint16_t>(ODX_MODE_READ_WRITE) & 0x003FU;
    constexpr uint16_t kRo = static_cast<uint16_t>(ODX_MODE_READ_ONLY) & 0x003FU;
    constexpr uint16_t kSbo = static_cast<uint16_t>(ODX_MODE_DOUBLE_CONFIRM) & 0x003FU;
    constexpr uint16_t kWr = static_cast<uint16_t>(ODX_MODE_WRITABLE_RATE) & 0x003FU;
    constexpr uint16_t kCrit = static_cast<uint16_t>(ODX_MODE_CRITICAL) & 0x003FU;
    if (((bits & kSbo) != 0U) || (((bits & kRw) != 0U) && ((bits & kRo) != 0U)) ||
        (((bits & kWr) != 0U) && ((bits & kRo) != 0U))) {
        return false;
    }
    out = {};
    out.period_ms = period_ms;
    out.qos = ((bits & kRel) != 0U) ? Qos::Reliable : Qos::BestEffort;
    out.writable_period = (bits & (kWr | kRw)) != 0U;
    out.critical = (bits & kCrit) != 0U;
    return true;
}

inline bool build_cmd_opts_from_flags(ModeFlags flags, CmdOpts &out) noexcept {
    uint16_t bits = 0U;
    if (!mode_flags_raw_bits(flags, bits)) { return false; }
    constexpr uint16_t kRel = static_cast<uint16_t>(ODX_MODE_RELIABLE) & 0x003FU;
    constexpr uint16_t kRo = static_cast<uint16_t>(ODX_MODE_READ_ONLY) & 0x003FU;
    constexpr uint16_t kSbo = static_cast<uint16_t>(ODX_MODE_DOUBLE_CONFIRM) & 0x003FU;
    constexpr uint16_t kWr = static_cast<uint16_t>(ODX_MODE_WRITABLE_RATE) & 0x003FU;
    constexpr uint16_t kCrit = static_cast<uint16_t>(ODX_MODE_CRITICAL) & 0x003FU;
    if ((bits & (kRel | kRo | kWr | kCrit)) != 0U) { return false; }
    out = {};
    out.sbo = (bits & kSbo) != 0U;
    out.double_confirm = out.sbo;
    return true;
}

inline odx_cmd_opts_t build_c_cmd_opts(const CmdOpts &opts) noexcept {
    odx_cmd_opts_t copts{};
    copts.id = opts.id;
    copts.sbo = opts.sbo || opts.double_confirm;
    copts.double_confirm = opts.double_confirm;
    copts.flags = copts.sbo ? static_cast<uint8_t>(ODX_ACCESS_RW_SBO) : static_cast<uint8_t>(ODX_ACCESS_RW);
    return copts;
}

inline bool mode_flags_to_qos(ModeFlags flags, Qos &out) noexcept {
    const uint16_t raw = static_cast<uint16_t>(flags);
    if ((raw != 0U) && (raw != ODX_MODE_RELIABLE)) { return false; }
    out = (raw == ODX_MODE_RELIABLE) ? Qos::Reliable : Qos::BestEffort;
    return true;
}

inline bool mode_flags_to_rpc_sbo(ModeFlags flags, std::optional<bool> &out) noexcept {
    const uint16_t raw = static_cast<uint16_t>(flags);
    if ((raw != 0U) && (raw != ODX_MODE_DOUBLE_CONFIRM)) { return false; }
    out = (raw == ODX_MODE_DOUBLE_CONFIRM);
    return true;
}

} /* namespace detail */
/** @endcond */

} /* namespace odx */

#endif /* ORDATRIX_DETAIL_CPP_OPT_STRUCTS_HPP */
