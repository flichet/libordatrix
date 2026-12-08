/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_cpp_link_traits.hpp
 * @brief Strongly-typed C++20 link enums, scalar value traits, and handler adapters.
 */
#ifndef ORDATRIX_DETAIL_CPP_LINK_TRAITS_HPP
#define ORDATRIX_DETAIL_CPP_LINK_TRAITS_HPP

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include "ordatrix/detail/odx_cpp_core.hpp"
#include "ordatrix/detail/odx_cpp_enum_traits.hpp"
#include "ordatrix/odx_link.h"

namespace odx {

/** @brief Empty fallback handler passed when no application callbacks are supplied. */
struct NoopLinkHandler {};

/** @brief Compile-time adapter building `odx_link_callbacks_t` from optional C++ `Handler` methods.
 */
template <typename Handler> struct LinkCallbackAdapter {
    /** @brief Forward parameter write callback to `Handler::on_param_write` if defined. */
    static odx_status_t on_param_write(void *ctx, [[maybe_unused]] uint16_t id,
                                       [[maybe_unused]] const odx_link_val_t *v) {
        [[maybe_unused]] auto *h = static_cast<Handler *>(ctx);
        if constexpr (requires { h->on_param_write(id, *v); }) {
            return static_cast<odx_status_t>(h->on_param_write(id, *v));
        } else {
            return ODX_OK;
        }
    }

    /** @brief Forward parameter change notification to `Handler::on_param_changed` if defined. */
    static void on_param_changed(void *ctx, [[maybe_unused]] uint16_t id, [[maybe_unused]] const odx_link_val_t *v) {
        [[maybe_unused]] auto *h = static_cast<Handler *>(ctx);
        if constexpr (requires { h->on_param_changed(id, *v); }) { h->on_param_changed(id, *v); }
    }

    /** @brief Forward telemetry stream sample to `Handler::on_stream` if defined. */
    static void on_stream(void *ctx, [[maybe_unused]] uint16_t id, [[maybe_unused]] uint32_t tick_ms,
                          [[maybe_unused]] const odx_link_val_t *v) {
        [[maybe_unused]] auto *h = static_cast<Handler *>(ctx);
        if constexpr (requires { h->on_stream(id, tick_ms, *v); }) { h->on_stream(id, tick_ms, *v); }
    }

    /** @brief Forward log event to `Handler::on_log` if defined. */
    static void on_log(void *ctx, [[maybe_unused]] odx_log_level_t lvl, [[maybe_unused]] uint32_t tick_ms,
                       [[maybe_unused]] const char *text) {
        [[maybe_unused]] auto *h = static_cast<Handler *>(ctx);
        if constexpr (requires { h->on_log(LogLevel::Info, tick_ms, std::string_view{}); }) {
            std::string_view sv = (text != nullptr) ? std::string_view(text) : std::string_view{};
            h->on_log(static_cast<LogLevel>(lvl), tick_ms, sv);
        }
    }

    /** @brief Forward peer datagram endpoint discovery to `Handler::on_hello_ep` if defined. */
    static void on_hello_ep(void *ctx, [[maybe_unused]] uint16_t remote_dgram_ep) {
        [[maybe_unused]] auto *h = static_cast<Handler *>(ctx);
        if constexpr (requires { h->on_hello_ep(remote_dgram_ep); }) { h->on_hello_ep(remote_dgram_ep); }
    }

    /** @brief Forward peer boot-ID change event to `Handler::on_peer_reboot` if defined. */
    static void on_peer_reboot(void *ctx, [[maybe_unused]] uint16_t nid, [[maybe_unused]] uint32_t old_boot,
                               [[maybe_unused]] uint32_t new_boot) {
        [[maybe_unused]] auto *h = static_cast<Handler *>(ctx);
        if constexpr (requires { h->on_peer_reboot(nid, old_boot, new_boot); }) {
            h->on_peer_reboot(nid, old_boot, new_boot);
        }
    }

    /** @brief Forward communication error notification to `Handler::on_comm_error` if defined. */
    static void on_comm_error(void *ctx, [[maybe_unused]] odx_status_t err, [[maybe_unused]] const odx_hdr_t *hdr) {
        [[maybe_unused]] auto *h = static_cast<Handler *>(ctx);
        if constexpr (requires { h->on_comm_error(to_status(err), hdr); }) {
            h->on_comm_error(to_status(err), hdr);
        } else if constexpr (requires { h->on_comm_error(to_status(err)); }) {
            h->on_comm_error(to_status(err));
        }
    }

    /** @brief Return compile-time C callback dispatch table for `Handler`. */
    static constexpr odx_link_callbacks_t table() noexcept {
        return odx_link_callbacks_t{
            &on_param_write, &on_param_changed, &on_stream, &on_log, &on_hello_ep, &on_peer_reboot, &on_comm_error,
        };
    }
};

/** @cond INTERNAL */
namespace detail {

template <size_t Cap> inline bool copy_link_name_buf(std::string_view sv, char (&dst)[Cap]) noexcept {
    dst[0] = '\0';
    if (sv.size() >= Cap) { return false; }
    for (size_t i = 0U; (i + 1U) < Cap; ++i) {
        dst[i] = (i < sv.size()) ? sv[i] : '\0';
    }
    dst[Cap - 1U] = '\0';
    return true;
}

inline bool copy_link_name(std::string_view sv, char (&dst)[ODX_LINK_NAME_MAX]) noexcept {
    return copy_link_name_buf<ODX_LINK_NAME_MAX>(sv, dst);
}

inline bool copy_remote_link_name(std::string_view sv, char (&dst)[ODX_LINK_REMOTE_NAME_MAX]) noexcept {
    return copy_link_name_buf<ODX_LINK_REMOTE_NAME_MAX>(sv, dst);
}

class LinkFnSlot {
public:
    LinkFnSlot() noexcept = default;
    LinkFnSlot(const LinkFnSlot &) = delete;
    LinkFnSlot &operator=(const LinkFnSlot &) = delete;
    ~LinkFnSlot() noexcept { clear(); }

    template <typename Fn> uint32_t emplace(Fn &&fn) noexcept {
        using DFn = std::decay_t<Fn>;
        static_assert(sizeof(DFn) <= sizeof(storage_), "Callback exceeds 64B inline buffer");
        static_assert(alignof(DFn) <= alignof(std::max_align_t), "Callback align unsupported");
        clear();
        ::new (storage_.data()) DFn(std::forward<Fn>(fn));
        destroy_ = [](void *p) { std::launder(reinterpret_cast<DFn *>(p))->~DFn(); };
        return ++gen_;
    }

    template <typename DFn> DFn take() noexcept {
        auto *stored = std::launder(reinterpret_cast<DFn *>(storage_.data()));
        DFn out(std::move(*stored));
        stored->~DFn();
        destroy_ = nullptr;
        ++gen_;
        return out;
    }

    template <typename DFn> DFn *peek() noexcept {
        return (destroy_ != nullptr) ? std::launder(reinterpret_cast<DFn *>(storage_.data())) : nullptr;
    }

    bool active() const noexcept { return destroy_ != nullptr; }

    void clear() noexcept {
        if (destroy_ != nullptr) {
            destroy_(storage_.data());
            destroy_ = nullptr;
            ++gen_;
        }
    }

    void clear_if(uint32_t expected_gen) noexcept {
        if (gen_ == expected_gen) { clear(); }
    }

private:
    alignas(std::max_align_t) std::array<uint8_t, 64U> storage_{};
    void (*destroy_)(void *) = nullptr;
    uint32_t gen_{0U};
};

template <typename Fn, typename... Args> inline void invoke_callable(Fn &&fn, Args &&...args) {
    using DFn = std::decay_t<Fn>;
    if constexpr (std::is_pointer_v<DFn> || std::is_member_pointer_v<DFn>) {
        if (fn == nullptr) { return; }
    } else if constexpr (requires(const DFn &f) { f.operator bool(); }) {
        if (!static_cast<bool>(fn)) { return; }
    }
    fn(std::forward<Args>(args)...);
}

template <typename DFn> inline void invoke_slot_cmd(LinkFnSlot &slot, const odx_cmd_result_t *c_res) {
    DFn fn = slot.template take<DFn>();
    if (c_res == nullptr) { return; }
    CmdResult res{to_status(c_res->status), static_cast<NackReason>(c_res->nack_reason), c_res->cmd_id, c_res->req_id,
                  c_res->idempotent_hit};
    invoke_callable(fn, res);
}

template <typename DFn> inline void invoke_xfer_slot(void *ctx, const odx_cmd_result_t *c_res) {
    invoke_slot_cmd<DFn>(*static_cast<LinkFnSlot *>(ctx), c_res);
}

struct LinkSchemaSlots {
    LinkFnSlot schema{};
    LinkFnSlot item{};

    void clear() noexcept {
        item.clear();
        schema.clear();
    }
};

template <typename DFn> inline void invoke_pget_slot(void *ctx, odx_status_t st, uint16_t id, const odx_link_val_t *v) {
    auto *slots = static_cast<LinkSchemaSlots *>(ctx);
    DFn fn = slots->schema.template take<DFn>();
    invoke_callable(fn, to_status(st), id, v);
}

template <typename DFn> inline void invoke_hello_slot(void *ctx, odx_status_t st, const odx_link_hello_info_t *info) {
    auto *slots = static_cast<LinkSchemaSlots *>(ctx);
    DFn fn = slots->schema.template take<DFn>();
    LinkHelloInfo cpp_info{};
    if (info != nullptr) {
        cpp_info = {info->node_id,
                    info->dgram_ep,
                    info->catalog_count,
                    info->peer_dgram_max_frame,
                    info->peer_pipe_max_frame,
                    static_cast<CrcProfile>(info->crc_profile),
                    info->strict_hd6,
                    info->catalog_hash};
    }
    invoke_callable(fn, to_status(st), cpp_info);
}

template <typename DItem> inline void invoke_bitem_slot(void *ctx, const odx_link_remote_item_t *item) {
    auto *slots = static_cast<LinkSchemaSlots *>(ctx);
    if (auto *fn = slots->item.template peek<DItem>(); (fn != nullptr) && (item != nullptr)) {
        invoke_callable(*fn, *item);
    }
}

template <typename DDone> inline void invoke_bdone_slot(void *ctx, odx_status_t st, uint16_t total, uint16_t next) {
    auto *slots = static_cast<LinkSchemaSlots *>(ctx);
    DDone fn = slots->schema.template take<DDone>();
    slots->item.clear();
    invoke_callable(fn, to_status(st), total, next);
}

template <typename DItem>
inline void invoke_eitem_slot(void *ctx, uint16_t enum_id, int64_t val, const char *name, size_t name_len) {
    auto *slots = static_cast<LinkSchemaSlots *>(ctx);
    if (auto *fn = slots->item.template peek<DItem>(); fn != nullptr) {
        const std::string_view sv{(name != nullptr) ? name : "", name_len};
        invoke_callable(*fn, enum_id, val, sv);
    }
}

template <typename DDone>
inline void invoke_edone_slot(void *ctx, odx_status_t st, uint16_t enum_id, const char *type_name, size_t type_name_len,
                              uint8_t count) {
    auto *slots = static_cast<LinkSchemaSlots *>(ctx);
    DDone fn = slots->schema.template take<DDone>();
    slots->item.clear();
    const std::string_view tsv{(type_name != nullptr) ? type_name : "", type_name_len};
    invoke_callable(fn, to_status(st), enum_id, tsv, count);
}

inline LinkFnSlot *find_free_single_slot(std::array<LinkFnSlot, ODX_LINK_MAX_PENDING_SINGLE> &single_slots) noexcept {
    for (auto &s : single_slots) {
        if (!s.active()) { return &s; }
    }
    return nullptr;
}

template <typename Fn, typename LaunchFn>
inline Status start_xfer_slot(bool has_pipe, bool tx_xfer_active, bool is_long, LinkFnSlot &long_slot,
                              std::array<LinkFnSlot, ODX_LINK_MAX_PENDING_SINGLE> &single_slots, Fn &&on_done,
                              LaunchFn &&launch) noexcept {
    using DFn = std::decay_t<Fn>;
    if (!has_pipe) { return Status::InvalidArg; }
    LinkFnSlot *slot = nullptr;
    if (is_long) {
        if (tx_xfer_active || long_slot.active()) { return Status::Busy; }
        slot = &long_slot;
    } else {
        slot = find_free_single_slot(single_slots);
        if (slot == nullptr) { return Status::TxBusy; }
    }
    const uint32_t gen = slot->emplace(std::forward<Fn>(on_done));
    odx_status_t st = launch(&invoke_xfer_slot<DFn>, slot);
    if (st != ODX_OK) { slot->clear_if(gen); }
    return to_status(st);
}

struct LinkBufDesc {
    uint8_t *dgram_tx_buf = nullptr;
    uint16_t dgram_tx_cap = 0U;
    uint8_t *pipe_rx_buf = nullptr;
    size_t pipe_rx_cap = 0U;
    uint8_t *pipe_tx_buf = nullptr;
    size_t pipe_tx_cap = 0U;
    odx_link_entry_t *entries = nullptr;
    uint16_t entries_cap = 0U;
    odx_link_rx_sample_t *rx_cache = nullptr;
    uint16_t rx_cache_cap = 0U;
};

struct LinkCfgParams {
    const odx_dgram_io_t *dgram_io = nullptr;
    void *dgram_ctx = nullptr;
    const odx_pipe_io_t *pipe_io = nullptr;
    void *pipe_ctx = nullptr;
    LinkBufDesc bufs{};
    uint16_t node_id = 0U;
    uint32_t boot_id = 0U;
    uint16_t expected_node_id = ODX_NODE_ID_ANY;
    uint16_t local_dgram_ep = 0U;
    uint16_t dgram_ttl_ms = ODX_DEFAULT_DGRAM_TTL_MS;
    uint32_t dgram_flush_interval_ms = 0U;
    uint32_t dgram_watchdog_ms = 0U;
    uint32_t pipe_sbo_ttl_ms = ODX_SBO_DEFAULT_TTL_MS;
    uint32_t pipe_req_timeout_ms = ODX_DEFAULT_REQ_TIMEOUT_MS;
    uint32_t pipe_hb_interval_ms = 0U;
    uint32_t pipe_hb_timeout_ms = 0U;
    uint16_t dgram_max_frame = 0U;
    uint16_t pipe_max_frame = 0U;
    const odx_transport_t *transport = nullptr;
    void *transport_ctx = nullptr;
    odx_crc_profile_t crc_profile = ODX_CRC32C;
    bool strict_hd6 = false;
};

inline void assign_link_bufs(LinkCfgParams &p, const LinkBufDesc &all_bufs, bool has_d, bool has_p) noexcept {
    p.bufs.dgram_tx_buf = has_d ? all_bufs.dgram_tx_buf : nullptr;
    p.bufs.dgram_tx_cap = has_d ? all_bufs.dgram_tx_cap : 0U;
    p.bufs.pipe_rx_buf = has_p ? all_bufs.pipe_rx_buf : nullptr;
    p.bufs.pipe_rx_cap = has_p ? all_bufs.pipe_rx_cap : 0U;
    p.bufs.pipe_tx_buf = has_p ? all_bufs.pipe_tx_buf : nullptr;
    p.bufs.pipe_tx_cap = has_p ? all_bufs.pipe_tx_cap : 0U;
    p.bufs.entries = (all_bufs.entries_cap > 0U) ? all_bufs.entries : nullptr;
    p.bufs.entries_cap = all_bufs.entries_cap;
    p.bufs.rx_cache = (all_bufs.rx_cache_cap > 0U) ? all_bufs.rx_cache : nullptr;
    p.bufs.rx_cache_cap = all_bufs.rx_cache_cap;
}

template <typename Opts>
inline LinkCfgParams make_transport_cfg_params(const odx_transport_t &transport, void *transport_ctx, const Opts &opts,
                                               const LinkBufDesc &all_bufs) noexcept {
    const uint16_t eff_node = (opts.node_id != 0U) ? opts.node_id : 1U;
    uint32_t eff_boot = opts.boot_id;
    if (eff_boot == 0U) {
        const uint32_t now_ms = (transport.get_tick_ms != nullptr) ? transport.get_tick_ms(transport_ctx) : 0U;
        eff_boot = (now_ms ^ (static_cast<uint32_t>(eff_node) * 0x9E3779B1U)) | 1U;
    }
    const bool has_d = (transport.send_fast != nullptr);
    const bool has_p = (transport.send_reliable != nullptr);
    LinkCfgParams p{};
    assign_link_bufs(p, all_bufs, has_d || has_p, has_p);
    p.node_id = eff_node;
    p.boot_id = eff_boot;
    p.expected_node_id = opts.expected_node_id;
    p.local_dgram_ep = opts.local_dgram_ep;
    p.dgram_ttl_ms = opts.dgram_ttl_ms;
    p.dgram_flush_interval_ms = opts.dgram_flush_interval_ms;
    p.dgram_watchdog_ms = opts.dgram_watchdog_ms;
    p.pipe_sbo_ttl_ms = opts.pipe_sbo_ttl_ms;
    p.pipe_req_timeout_ms = opts.pipe_req_timeout_ms;
    p.pipe_hb_interval_ms = opts.pipe_hb_interval_ms;
    p.pipe_hb_timeout_ms = opts.pipe_hb_timeout_ms;
    p.dgram_max_frame = opts.dgram_max_frame;
    p.pipe_max_frame = opts.pipe_max_frame;
    p.transport = &transport;
    p.transport_ctx = transport_ctx;
    p.crc_profile = static_cast<odx_crc_profile_t>(opts.crc_profile);
    p.strict_hd6 = opts.strict_hd6;
    return p;
}

inline odx_link_cfg_t build_link_cfg(const LinkCfgParams &p, const odx_link_callbacks_t *callbacks,
                                     void *app_ctx) noexcept {
    odx_link_cfg_t cfg{};
    cfg.dgram_io = p.dgram_io;
    cfg.dgram_io_ctx = p.dgram_ctx;
    cfg.pipe_io = p.pipe_io;
    cfg.pipe_io_ctx = p.pipe_ctx;
    cfg.dgram_tx_buf = p.bufs.dgram_tx_buf;
    cfg.dgram_tx_buf_cap = p.bufs.dgram_tx_cap;
    cfg.pipe_rx_buf = p.bufs.pipe_rx_buf;
    cfg.pipe_rx_buf_cap = p.bufs.pipe_rx_cap;
    cfg.pipe_tx_buf = p.bufs.pipe_tx_buf;
    cfg.pipe_tx_buf_cap = p.bufs.pipe_tx_cap;
    cfg.entries = p.bufs.entries;
    cfg.entries_cap = p.bufs.entries_cap;
    cfg.rx_cache = p.bufs.rx_cache;
    cfg.rx_cache_cap = p.bufs.rx_cache_cap;
    cfg.callbacks = callbacks;
    cfg.app_ctx = app_ctx;
    cfg.node_id = p.node_id;
    cfg.boot_id = p.boot_id;
    cfg.expected_node_id = p.expected_node_id;
    cfg.local_dgram_ep = p.local_dgram_ep;
    cfg.dgram_max_frame = p.dgram_max_frame;
    cfg.pipe_max_frame = p.pipe_max_frame;
    cfg.dgram_ttl_ms = p.dgram_ttl_ms;
    cfg.dgram_flush_interval_ms = p.dgram_flush_interval_ms;
    cfg.dgram_watchdog_timeout_ms = p.dgram_watchdog_ms;
    cfg.pipe_sbo_ttl_ms = p.pipe_sbo_ttl_ms;
    cfg.pipe_req_timeout_ms = p.pipe_req_timeout_ms;
    cfg.pipe_hb_interval_ms = p.pipe_hb_interval_ms;
    cfg.pipe_hb_timeout_ms = p.pipe_hb_timeout_ms;
    cfg.transport = p.transport;
    cfg.transport_ctx = p.transport_ctx;
    cfg.crc_profile = p.crc_profile;
    cfg.strict_hd6 = p.strict_hd6;
    return cfg;
}

} /* namespace detail */
/** @endcond */

} /* namespace odx */

#endif /* ORDATRIX_DETAIL_CPP_LINK_TRAITS_HPP */
