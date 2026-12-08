/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_cpp_link_base.hpp
 * @brief Template-size-independent C++20 base facade (`LinkBase`) wrapping `odx_link_t`.
 */
#ifndef ORDATRIX_DETAIL_CPP_LINK_BASE_HPP
#define ORDATRIX_DETAIL_CPP_LINK_BASE_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

#include "ordatrix/detail/odx_cpp_core.hpp"
#include "ordatrix/detail/odx_cpp_link_traits.hpp"
#include "ordatrix/detail/odx_cpp_link_xfer.hpp"
#include "ordatrix/detail/odx_cpp_opts.hpp"

namespace odx {

/** @brief Zero-allocation runtime base class exposing bindings, streaming, logging, and async RPCs. */
class LinkBase : public detail::LinkOptMixin<LinkBase>, public detail::LinkXferMixin<LinkBase> {
    friend class detail::LinkOptMixin<LinkBase>;
    friend class detail::LinkXferMixin<LinkBase>;

public:
    using detail::LinkOptMixin<LinkBase>::param, detail::LinkOptMixin<LinkBase>::param_val,
        detail::LinkOptMixin<LinkBase>::stream, detail::LinkOptMixin<LinkBase>::stream_rx,
        detail::LinkOptMixin<LinkBase>::cmd, detail::LinkOptMixin<LinkBase>::push, detail::LinkOptMixin<LinkBase>::log,
        detail::LinkOptMixin<LinkBase>::log_at, detail::LinkOptMixin<LinkBase>::stream_last,
        detail::LinkOptMixin<LinkBase>::param_set, detail::LinkOptMixin<LinkBase>::set_async,
        detail::LinkOptMixin<LinkBase>::cmd_send, detail::LinkOptMixin<LinkBase>::call_async,
        detail::LinkOptMixin<LinkBase>::param_get, detail::LinkOptMixin<LinkBase>::get_async,
        detail::LinkOptMixin<LinkBase>::set_unit;
    using detail::LinkXferMixin<LinkBase>::param_get_async, detail::LinkXferMixin<LinkBase>::hello_req_async,
        detail::LinkXferMixin<LinkBase>::connect_async, detail::LinkXferMixin<LinkBase>::buf_bind,
        detail::LinkXferMixin<LinkBase>::blob_bind_sink, detail::LinkXferMixin<LinkBase>::send_buf,
        detail::LinkXferMixin<LinkBase>::send_buf_reader, detail::LinkXferMixin<LinkBase>::send_async,
        detail::LinkXferMixin<LinkBase>::browse_async, detail::LinkXferMixin<LinkBase>::enum_get_async,
        detail::LinkXferMixin<LinkBase>::cancel_pending_schema, detail::LinkXferMixin<LinkBase>::cancel_txn,
        detail::LinkXferMixin<LinkBase>::abort_txn;

    /** @brief Non-copyable link handle. */
    LinkBase(const LinkBase &) = delete;
    /** @brief Non-copy-assignable link handle. */
    LinkBase &operator=(const LinkBase &) = delete;

    /** @brief Feed one received datagram frame at clock timestamp `rx_now_ms`. */
    Status feed_dgram(std::span<const uint8_t> frame, uint32_t rx_now_ms) noexcept {
        if (frame.size() > 65535U) { return Status::BadLength; }
        return to_status(odx_link_feed_dgram(&raw_, frame.data(), static_cast<uint16_t>(frame.size()), rx_now_ms));
    }
    /** @brief Feed raw received pipe bytes into session and multiplexed parsers. */
    Status feed_bytes(std::span<const uint8_t> data) noexcept {
        return to_status(odx_link_feed_bytes(&raw_, data.data(), data.size()));
    }
    /** @brief Alias for `feed_bytes`. */
    Status feed_pipe(std::span<const uint8_t> data) noexcept { return feed_bytes(data); }
    /** @brief Drive protocol timers, stream flushing, keepalives, and TX queues at `now_ms`. */
    Status poll(uint32_t now_ms) noexcept { return to_status(odx_link_poll(&raw_, now_ms)); }
    /** @brief Drive protocol timers using the configured I/O `get_tick_ms` clock callback. */
    Status poll() noexcept { return to_status(odx_link_poll(&raw_, odx_link_now_ms(&raw_))); }
    /** @brief Return milliseconds until next scheduled link action from `now_ms`. */
    uint32_t next_wait(uint32_t now_ms) const noexcept { return odx_link_next_wait(&raw_, now_ms); }
    /** @brief Notify link of reliable pipe transport disconnect so active SBO/TX state resets. */
    void on_disconnect() noexcept { odx_link_on_disconnect(&raw_); }
    /** @brief Return active telemetry rate-throttle divisor (`1` = unthrottled). */
    uint8_t throttle_div() const noexcept { return odx_link_throttle_div(&raw_); }
    /** @brief Update local advertised datagram endpoint ID (`0` = none). */
    void set_local_dgram_ep(uint16_t ep) noexcept { odx_link_set_local_dgram_ep(&raw_, ep); }
    /** @brief Update expected remote `node_id` filter (`0` = accept any peer). */
    void set_expected_node_id(uint16_t id) noexcept { odx_link_set_expected_node_id(&raw_, id); }
    /** @brief Set outbound multi-drop `dst_node_id` (`0` disables addressing, `0xFFFF` broadcasts). */
    void set_dst_node_id(uint16_t id) noexcept { odx_link_set_dst_node_id(&raw_, id); }
    /** @brief Return current outbound multi-drop `dst_node_id` (`0` = unaddressed). */
    uint16_t dst_node_id() const noexcept { return odx_link_get_dst_node_id(&raw_); }
    /** @brief Switch active multi-drop peer (`dst_node_id` + `expected_node_id`). */
    void select_peer(uint16_t peer_node_id) noexcept { odx_link_select_peer(&raw_, peer_node_id); }

    /** @brief Register a link-owned typed parameter stored internally. */
    template <LinkScalar T>
    Status param(uint16_t id, std::string_view name, Access access = Access::ReadWrite) noexcept {
        return param_impl<T>(id, name, nullptr, false, T{}, T{}, access);
    }
    /** @brief Bind an external scalar pointer parameter without range limits. */
    template <LinkScalar T>
    Status param(uint16_t id, std::string_view name, T *ptr, Access access = Access::ReadWrite) noexcept {
        return param_impl<T>(id, name, ptr, false, T{}, T{}, access);
    }
    /** @brief Bind an external scalar reference parameter without range limits. */
    template <LinkScalar T>
    Status param(uint16_t id, std::string_view name, T &ref, Access access = Access::ReadWrite) noexcept {
        return param_impl<T>(id, name, &ref, false, T{}, T{}, access);
    }
    /** @brief Bind an external scalar pointer parameter with inclusive `[min_v, max_v]` bounds. */
    template <LinkScalar T>
    Status param(uint16_t id, std::string_view name, T *ptr, T min_v, T max_v,
                 Access access = Access::ReadWrite) noexcept {
        return param_impl<T>(id, name, ptr, true, min_v, max_v, access);
    }
    /** @brief Bind an external scalar reference parameter with inclusive `[min_v, max_v]` bounds. */
    template <LinkScalar T>
    Status param(uint16_t id, std::string_view name, T &ref, T min_v, T max_v,
                 Access access = Access::ReadWrite) noexcept {
        return param_impl<T>(id, name, &ref, true, min_v, max_v, access);
    }
    /** @brief Bind variable `ref` for periodic outbound telemetry streaming every `period_ms`. */
    template <LinkScalar T>
    Status stream_bind(uint16_t id, std::string_view name, T &ref, uint32_t period_ms) noexcept {
        char cname[ODX_LINK_NAME_MAX]{};
        if (!detail::copy_link_name(name, cname)) { return Status::InvalidArg; }
        odx_status_t st = odx_link_stream_bind_val(
            &raw_, id, cname, static_cast<odx_val_type_t>(LinkValueTraits<T>::type), &ref, period_ms, false);
        return detail::attach_enum_or_rollback<T>(raw_, st, id, ODX_LINK_KIND_STREAM);
    }

    /** @brief Bind stream `ref` with explicit `init_period_ms`, `min_period_ms`, and access flags. */
    template <LinkScalar T>
    Status stream_bind_ex(uint16_t id, std::string_view name, T &ref, uint32_t init_period_ms, uint32_t min_period_ms,
                          uint8_t flags) noexcept {
        char cname[ODX_LINK_NAME_MAX]{};
        if (!detail::copy_link_name(name, cname)) { return Status::InvalidArg; }
        odx_status_t st = odx_link_stream_bind_ex(&raw_, id, cname, init_period_ms, min_period_ms, flags,
                                                  static_cast<odx_val_type_t>(LinkValueTraits<T>::type), &ref);
        return detail::attach_enum_or_rollback<T>(raw_, st, id, ODX_LINK_KIND_STREAM);
    }
    /** @brief Configure stream deadband (`+/- delta`) and background pulse interval. */
    Status stream_set_deadband(uint16_t id, double delta, uint32_t heartbeat_ms) noexcept {
        return to_status(odx_link_stream_set_deadband(&raw_, id, delta, heartbeat_ms));
    }
    /** @brief Remotely subscribe or update stream `id` period. */
    template <typename Fn>
    Status stream_set_period(uint16_t id, uint32_t period_ms, uint32_t timeout_ms, Fn &&on_done) noexcept {
        return start_cmd_cb(std::forward<Fn>(on_done), [&](odx_cmd_done_fn_t cfn) {
            return odx_link_stream_set_period(&raw_, id, period_ms, timeout_ms, cfn, this);
        });
    }
    /** @brief Bind local RX variable `ref` to auto-update on inbound stream `id` samples. */
    template <LinkScalar T> Status stream_bind_rx(uint16_t id, std::string_view name, T &ref) noexcept {
        char cname[ODX_LINK_NAME_MAX]{};
        if (!detail::copy_link_name(name, cname)) { return Status::InvalidArg; }
        odx_status_t st = odx_link_stream_bind_val(
            &raw_, id, cname, static_cast<odx_val_type_t>(LinkValueTraits<T>::type), &ref, 0U, true);
        if ((st == ODX_OK) && (LinkValueTraits<T>::bound_size != 0U)) {
            st = odx_link_set_rx_bound_size(&raw_, id, LinkValueTraits<T>::bound_size);
            if (st != ODX_OK) { detail::rollback_link_entry(raw_, false); }
        }
        return to_status(st);
    }
    /** @brief Bind C command handler `fn` under catalog `id` and `name`. */
    Status cmd(uint16_t id, std::string_view name, odx_cmd_fn_t fn, void *ctx = nullptr,
               Access access = Access::ReadWrite) noexcept {
        char cname[ODX_LINK_NAME_MAX]{};
        if (!detail::copy_link_name(name, cname)) { return Status::InvalidArg; }
        return to_status(odx_link_cmd_bind(&raw_, id, cname, fn, ctx, static_cast<uint8_t>(access)));
    }
    /** @brief Bind persistent C++ callable reference as command handler under `id` and `name`. */
    template <typename Fn>
    Status cmd(uint16_t id, std::string_view name, Fn &callable, Access access = Access::ReadWrite) noexcept {
        return cmd(
            id, name,
            [](void *ctx, int64_t arg) -> odx_status_t {
                return static_cast<odx_status_t>((*static_cast<Fn *>(ctx))(arg));
            },
            &callable, access);
    }
    /** @brief Push one scalar stream sample on channel `id` at `tick_ms`. */
    template <LinkScalar T> Status stream(uint16_t id, T val, uint32_t tick_ms) noexcept {
        odx_link_val_t lv = LinkValueTraits<T>::box(val);
        return to_status(odx_link_stream_val(&raw_, id, &lv, tick_ms));
    }
    /** @brief Flush pending batched stream samples immediately. */
    Status stream_flush() noexcept { return to_status(odx_link_stream_flush(&raw_)); }
    /** @brief Emit diagnostic log text using the last poll clock tick. */
    Status log(LogLevel lvl, std::string_view msg) noexcept {
        return to_status(odx_link_log_n(&raw_, static_cast<odx_log_level_t>(lvl),
                                        (msg.data() != nullptr) ? msg.data() : "", msg.size()));
    }
    /** @brief Emit diagnostic log text stamped with `tick_ms`. */
    Status log_at(LogLevel lvl, uint32_t tick_ms, std::string_view msg) noexcept {
        return to_status(odx_link_log_at_n(&raw_, static_cast<odx_log_level_t>(lvl), tick_ms,
                                           (msg.data() != nullptr) ? msg.data() : "", msg.size()));
    }
    /** @brief Read latest cached scalar sample on stream `id` expecting exact wire type `T`. */
    template <LinkScalar T>
    Status stream_last(uint16_t id, T &out_val, uint32_t *out_tick_ms = nullptr) const noexcept {
        odx_link_val_t lv{};
        odx_status_t st = odx_link_stream_last_val(&raw_, id, &lv, out_tick_ms);
        return (st == ODX_OK) ? LinkValueTraits<T>::unbox(lv, out_val) : to_status(st);
    }
    /** @brief Read latest cached scalar sample on stream `id` and convert numerically to `T`. */
    template <LinkScalar T>
    Status stream_last_convert(uint16_t id, T &out_val, uint32_t *out_tick_ms = nullptr) const noexcept {
        odx_link_val_t lv{};
        odx_status_t st = odx_link_stream_last_val(&raw_, id, &lv, out_tick_ms);
        if (st != ODX_OK) { return to_status(st); }
        odx_link_val_t dst{};
        st = odx_link_val_convert(&lv, static_cast<uint8_t>(LinkValueTraits<T>::type), &dst);
        return (st == ODX_OK) ? LinkValueTraits<T>::unbox(dst, out_val) : to_status(st);
    }
    /** @brief Write remote parameter `id` asynchronously, optionally enforcing two-phase SBO. */
    template <LinkScalar T, typename Fn>
    Status param_set(uint16_t id, T val, bool use_sbo, uint32_t timeout_ms, Fn &&on_done) noexcept {
        odx_link_val_t lv = LinkValueTraits<T>::box(val);
        return start_cmd_cb(std::forward<Fn>(on_done), [&](odx_cmd_done_fn_t cfn) {
            return odx_link_param_set_val(&raw_, id, &lv, use_sbo, timeout_ms, cfn, this);
        });
    }
    /** @brief Execute remote command `id` with signed 64-bit `arg`, optionally using two-phase SBO. */
    template <typename Fn>
    Status cmd_send(uint16_t id, int64_t arg, bool use_sbo, uint32_t timeout_ms, Fn &&on_done) noexcept {
        return start_cmd_cb(std::forward<Fn>(on_done), [&](odx_cmd_done_fn_t cfn) {
            return odx_link_cmd_send(&raw_, id, arg, use_sbo, timeout_ms, cfn, this);
        });
    }
    /** @brief Advertise local datagram endpoint `dgram_ep` via `ODX_LINK_SYS_HELLO`. */
    template <typename Fn> Status send_hello_ep(uint16_t dgram_ep, uint32_t timeout_ms, Fn &&on_done) noexcept {
        return start_cmd_cb(std::forward<Fn>(on_done), [&](odx_cmd_done_fn_t cfn) {
            return odx_link_send_hello_ep(&raw_, dgram_ep, timeout_ms, cfn, this);
        });
    }
    /** @brief Return true when a pipe command transaction is in flight. */
    bool txn_busy() const noexcept { return raw_.has_pipe && odx_session_txn_busy(&raw_.session); }
    /** @brief Return true when a schema-channel request (`hello`/`browse`/`enum_get`/`param_get`) is active. */
    bool schema_busy() const noexcept { return raw_.pending_schema_kind != 0U; }
    /** @brief Return true when configured in unified single-pipe multiplexed channel mode. */
    bool unified_mode() const noexcept { return raw_.unified_mode; }
    /** @brief Return total dropped datagram telemetry packet count. */
    uint64_t dgram_packets_lost() const noexcept { return raw_.dgram_rx.stats.packets_lost; }
    /** @brief Return peer datagram endpoint ID received via `ODX_LINK_SYS_HELLO`. */
    uint16_t remote_dgram_ep() const noexcept { return raw_.remote_dgram_ep; }
    /** @brief Return total local entries registered (parameters, streams, commands, RX bindings). */
    uint16_t entry_count() const noexcept { return raw_.entry_count; }
    /** @brief Return count of locally published entries visible to remote browse queries. */
    uint16_t pub_count() const noexcept { return raw_.pub_count; }
    /** @brief Return queued byte count waiting to be flushed over the pipe transport. */
    size_t pipe_tx_queued() const noexcept { return raw_.has_pipe ? raw_.session.tx_count : 0U; }
    /** @brief Assign raw `unit_code` and `si_prefix` to local catalog entry `id`. */
    Status set_unit(uint16_t id, uint16_t unit_code, int8_t si_prefix = 0) noexcept {
        return to_status(odx_link_set_unit(&raw_, id, unit_code, si_prefix));
    }
    /** @brief Assign strongly-typed `Unit` and `SiPrefix` to local catalog entry `id`. */
    Status set_unit(uint16_t id, Unit unit, SiPrefix prefix = SiPrefix::None) noexcept {
        return set_unit(id, static_cast<uint16_t>(unit), static_cast<int8_t>(prefix));
    }
    /** @brief Assign raw `unit_code` and `si_prefix` to local entry matching `(id, kind)`. */
    Status set_kind_unit(uint16_t id, LinkKind kind, uint16_t unit_code, int8_t si_prefix = 0) noexcept {
        return to_status(odx_link_set_kind_unit(&raw_, id, static_cast<odx_link_kind_t>(static_cast<uint8_t>(kind)),
                                                unit_code, si_prefix));
    }
    /** @brief Assign strongly-typed `Unit` and `SiPrefix` to local entry matching `(id, kind)`. */
    Status set_kind_unit(uint16_t id, LinkKind kind, Unit unit, SiPrefix prefix = SiPrefix::None) noexcept {
        return set_kind_unit(id, kind, static_cast<uint16_t>(unit), static_cast<int8_t>(prefix));
    }
    /** @brief Return deterministic 64-bit FNV-1a catalog schema hash. */
    uint64_t catalog_hash() const noexcept { return odx_link_catalog_hash(&raw_); }
    /** @brief Return true when `info` matches cached node ID, entry count, and non-zero schema hash. */
    static bool hello_matches_hash(const LinkHelloInfo &info, uint16_t cached_node_id, uint16_t cached_count,
                                   uint64_t cached_hash) noexcept {
        odx_link_hello_info_t ci{};
        ci.node_id = info.node_id;
        ci.dgram_ep = info.dgram_ep;
        ci.catalog_count = info.catalog_count;
        ci.catalog_hash = info.catalog_hash;
        return odx_link_hello_matches_hash(&ci, cached_node_id, cached_count, cached_hash);
    }
    /** @brief Return mutable pointer to underlying `odx_link_t`. */
    odx_link_t *raw() noexcept { return &raw_; }
    /** @brief Return const pointer to underlying `odx_link_t`. */
    const odx_link_t *raw() const noexcept { return &raw_; }
    /** @cond INTERNAL */
    template <typename Fn, typename LaunchFn> Status start_cmd_slot(Fn &&on_done, LaunchFn &&launch) noexcept {
        return start_cmd_cb(std::forward<Fn>(on_done), [&](odx_cmd_done_fn_t cfn) { return launch(cfn, this); });
    }
    template <typename Fn, typename LaunchFn> Status start_schema_slot(Fn &&on_done, LaunchFn &&launch) noexcept {
        return start_schema_cb(std::forward<Fn>(on_done), [&]() { return launch(schema_slots_); });
    }
    detail::LinkFnSlot *alloc_cmd_slot_impl() noexcept {
        for (auto &slot : cmd_slots_) {
            if (!slot.active()) { return &slot; }
        }
        return nullptr;
    }
    void clear_cmd_slots_impl() noexcept {
        for (auto &slot : cmd_slots_) {
            slot.clear();
        }
    }
    uint32_t current_clock_ms() const noexcept { return odx_link_now_ms(&raw_); }
    std::optional<bool> find_remote_sbo(std::string_view, LinkKind) const noexcept { return std::nullopt; }
    std::optional<uint16_t> find_remote_id(std::string_view, LinkKind) const noexcept { return std::nullopt; }
    /** @endcond */

protected:
    /** @brief Default-construct uninitialized link base wrapper. */
    LinkBase() noexcept = default;
    /** @brief Destroy link wrapper and clear bound C++ callback slots. */
    ~LinkBase() noexcept { clear_all_cbs(); }

    /** @brief Initialize underlying `odx_link_t` with caller-supplied buffers and C++ handler. */
    template <typename Handler> Status init_buffers_impl(Handler &handler, const detail::LinkCfgParams &p) noexcept {
        clear_all_cbs();
        cb_tbl_ = LinkCallbackAdapter<Handler>::table();
        odx_link_cfg_t cfg = detail::build_link_cfg(p, &cb_tbl_, &handler);
        return to_status(odx_link_init(&raw_, &cfg));
    }

    /** @brief Release all active async callback slots bound to this link instance. */
    void clear_all_cbs() noexcept {
        clear_cmd_slots_impl();
        txn_slot_.clear();
        long_xfer_slot_.clear();
        schema_slots_.clear();
        for (auto &slot : single_xfer_slots_) {
            slot.clear();
        }
    }
    NoopLinkHandler noop_{}; /**< Fallback no-op handler instance when no user handler is supplied. */
    /** @brief Return mutable reference to wrapped C link object for subclass adapters. */
    odx_link_t &raw_link() noexcept { return raw_; }
    /** @brief Return const reference to wrapped C link object for subclass adapters. */
    const odx_link_t &raw_link() const noexcept { return raw_; }

private:
    template <LinkScalar T>
    Status param_impl(uint16_t id, std::string_view name, T *ptr, bool has_limits, T min_v, T max_v,
                      Access access) noexcept {
        char cname[ODX_LINK_NAME_MAX]{};
        if (!detail::copy_link_name(name, cname)) { return Status::InvalidArg; }
        odx_link_val_t lo = LinkValueTraits<T>::box(min_v), hi = LinkValueTraits<T>::box(max_v);
        odx_status_t st = odx_link_param_bind_val(
            &raw_, id, cname, static_cast<odx_val_type_t>(LinkValueTraits<T>::type), ptr, has_limits,
            has_limits ? &lo : nullptr, has_limits ? &hi : nullptr, static_cast<uint8_t>(access));
        return detail::attach_enum_or_rollback<T>(raw_, st, id, ODX_LINK_KIND_PARAM);
    }

    template <typename Fn, typename LaunchFn> Status start_cmd_cb(Fn &&on_done, LaunchFn &&launch) noexcept {
        using DFn = std::decay_t<Fn>;
        if (txn_busy()) { return Status::TxBusy; }
        const uint32_t gen = txn_slot_.emplace(std::forward<Fn>(on_done));
        odx_status_t st = launch(&LinkBase::invoke_txn<DFn>);
        if (st != ODX_OK) { txn_slot_.clear_if(gen); }
        return to_status(st);
    }

    template <typename Fn, typename LaunchFn> Status start_schema_cb(Fn &&on_done, LaunchFn &&launch) noexcept {
        if (schema_busy()) { return Status::TxBusy; }
        schema_slots_.clear();
        const uint32_t gen = schema_slots_.schema.emplace(std::forward<Fn>(on_done));
        odx_status_t st = launch();
        if (st != ODX_OK) { schema_slots_.schema.clear_if(gen); }
        return to_status(st);
    }

    template <typename DFn> static void invoke_txn(void *ctx, const odx_cmd_result_t *c_res) {
        detail::invoke_slot_cmd<DFn>(static_cast<LinkBase *>(ctx)->txn_slot_, c_res);
    }
    void clear_auto_sbo_state() noexcept {
        raw_.auto_sbo_active = false;
        raw_.auto_sbo_user_cb = nullptr;
        raw_.auto_sbo_user_ctx = nullptr;
    }

    odx_link_callbacks_t cb_tbl_{};
    odx_link_t raw_{};
    detail::LinkFnSlot txn_slot_{}, long_xfer_slot_{};
    std::array<detail::LinkFnSlot, ODX_LINK_MAX_PENDING_SINGLE> single_xfer_slots_{};
    std::array<detail::LinkFnSlot, 8U> cmd_slots_{};
    detail::LinkSchemaSlots schema_slots_{};
};

} /* namespace odx */

#endif /* ORDATRIX_DETAIL_CPP_LINK_BASE_HPP */
