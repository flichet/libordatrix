/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_cpp_node_fwd.hpp
 * @brief Shared CRTP forwarding mixin exposing `odx::Link` methods across composite transport nodes.
 */
#ifndef ORDATRIX_DETAIL_CPP_NODE_FWD_HPP
#define ORDATRIX_DETAIL_CPP_NODE_FWD_HPP

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

#include "ordatrix/detail/odx_cpp_opts.hpp"

namespace odx {

namespace detail {

template <typename Derived> class CompositeLinkForwardMixin;

/** @brief CRTP base mixin forwarding numeric-ID parameter, stream, command, and buffer methods. */
template <typename Derived> class CompositeLinkNumericMixin : public LinkOptMixin<Derived> {
    friend Derived;
    friend class CompositeLinkForwardMixin<Derived>;
    using OptBase = LinkOptMixin<Derived>;

    CompositeLinkNumericMixin() noexcept = default;

protected:
    /** @cond INTERNAL */
    Derived &derived() noexcept { return *static_cast<Derived *>(this); }
    const Derived &derived() const noexcept { return *static_cast<const Derived *>(this); }
    auto &fwd_link() noexcept { return derived().fwd_link(); }
    const auto &fwd_link() const noexcept { return derived().fwd_link(); }
    uint16_t resolve_fwd_xfer_id(std::string_view name) const noexcept {
        if (const auto rid = derived().find_remote_id(name, LinkKind::Blob)) { return *rid; }
        if (const auto bid = derived().find_remote_id(name, LinkKind::Buf)) { return *bid; }
        return odx::name_id(name);
    }
    /** @endcond */

public:
    using OptBase::call_async, OptBase::cmd, OptBase::cmd_send, OptBase::get_async, OptBase::log, OptBase::log_at,
        OptBase::param, OptBase::param_get, OptBase::param_set, OptBase::param_val, OptBase::push, OptBase::set_async,
        OptBase::set_unit, OptBase::stream, OptBase::stream_last, OptBase::stream_rx;

    /** @brief Register a remote-managed parameter by numeric ID without bounds. */
    template <LinkScalar T>
    Status param(uint16_t id, std::string_view name, Access access = Access::ReadWrite) noexcept {
        return fwd_link().template param<T>(id, name, access);
    }
    /** @brief Bind external scalar reference parameter by numeric ID without bounds. */
    template <LinkScalar T>
    Status param(uint16_t id, std::string_view name, T &ref, Access access = Access::ReadWrite) noexcept {
        return fwd_link().template param<T>(id, name, ref, access);
    }
    /** @brief Bind external scalar reference parameter by numeric ID with `[min_v, max_v]` bounds. */
    template <LinkScalar T>
    Status param(uint16_t id, std::string_view name, T &ref, T min_v, T max_v,
                 Access access = Access::ReadWrite) noexcept {
        return fwd_link().template param<T>(id, name, ref, min_v, max_v, access);
    }
    /** @brief Bind periodic outbound telemetry stream by numeric ID. */
    template <LinkScalar T>
    Status stream_bind(uint16_t id, std::string_view name, T &ref, uint32_t period_ms) noexcept {
        return fwd_link().template stream_bind<T>(id, name, ref, period_ms);
    }
    /** @brief Bind inbound telemetry RX target reference by numeric ID. */
    template <LinkScalar T> Status stream_bind_rx(uint16_t id, std::string_view name, T &ref) noexcept {
        return fwd_link().template stream_bind_rx<T>(id, name, ref);
    }
    /** @brief Register C command handler by numeric ID. */
    Status cmd(uint16_t id, std::string_view name, odx_cmd_fn_t fn, void *ctx = nullptr,
               Access access = Access::ReadWrite) noexcept {
        return fwd_link().cmd(id, name, fn, ctx, access);
    }
    /** @brief Bind static byte buffer entry (`LinkKind::Buf`). */
    Status buf_bind(uint16_t id, std::string_view name, std::span<uint8_t> rx_buf, uint8_t flags = ODX_RW,
                    odx_buf_ready_fn_t on_ready = nullptr, void *ctx = nullptr) noexcept {
        return fwd_link().buf_bind(id, name, rx_buf, flags, on_ready, ctx);
    }
    /** @brief Bind static byte buffer entry (`LinkKind::Buf`) by symbolic `name`. */
    Status buf_bind(std::string_view name, std::span<uint8_t> rx_buf, ModeFlags flags = ModeFlags::ReadWrite,
                    odx_buf_ready_fn_t on_ready = nullptr, void *ctx = nullptr) noexcept {
        return fwd_link().buf_bind(name, rx_buf, flags, on_ready, ctx);
    }
    /** @brief Bind streaming zero-RAM BLOB RX sink (`LinkKind::Blob`). */
    Status blob_bind_sink(uint16_t id, std::string_view name, odx_blob_chunk_fn_t on_chunk,
                          odx_blob_commit_fn_t on_commit = nullptr, odx_blob_abort_fn_t on_abort = nullptr,
                          void *ctx = nullptr, uint8_t flags = ODX_RW) noexcept {
        return fwd_link().blob_bind_sink(id, name, on_chunk, on_commit, on_abort, ctx, flags);
    }
    /** @brief Bind streaming zero-RAM BLOB RX sink (`LinkKind::Blob`) by symbolic `name`. */
    Status blob_bind_sink(std::string_view name, odx_blob_chunk_fn_t on_chunk, odx_blob_commit_fn_t on_commit = nullptr,
                          odx_blob_abort_fn_t on_abort = nullptr, void *ctx = nullptr,
                          ModeFlags flags = ModeFlags::ReadWrite) noexcept {
        return fwd_link().blob_bind_sink(name, on_chunk, on_commit, on_abort, ctx, flags);
    }
    /** @brief Emit one typed telemetry stream sample by numeric ID. */
    template <LinkScalar T> Status stream(uint16_t id, T val, uint32_t tick_ms) noexcept {
        return fwd_link().template stream<T>(id, val, tick_ms);
    }
    /** @brief Flush queued outbound best-effort stream samples immediately. */
    Status stream_flush() noexcept { return fwd_link().stream_flush(); }
    /** @brief Queue a diagnostic log message (inherits default BestEffort QoS). */
    Status log(LogLevel lvl, std::string_view msg) noexcept { return fwd_link().log(lvl, msg); }
    /** @brief Queue a diagnostic log message stamped with `tick_ms`. */
    Status log_at(LogLevel lvl, uint32_t tick_ms, std::string_view msg) noexcept {
        return fwd_link().log_at(lvl, tick_ms, msg);
    }
    /** @brief Read latest cached inbound stream sample by numeric ID. */
    template <LinkScalar T>
    Status stream_last(uint16_t id, T &out_val, uint32_t *out_tick_ms = nullptr) const noexcept {
        return fwd_link().template stream_last<T>(id, out_val, out_tick_ms);
    }
    /** @brief Asynchronously write remote parameter by numeric ID. */
    template <LinkScalar T, typename Fn>
    Status param_set(uint16_t id, T val, bool use_sbo, uint32_t timeout_ms, Fn &&on_done) noexcept {
        return fwd_link().template param_set<T>(id, val, use_sbo, timeout_ms, std::forward<Fn>(on_done));
    }
    /** @brief Asynchronously read remote parameter by numeric ID. */
    template <typename Fn> Status param_get_async(uint16_t id, uint32_t timeout_ms, Fn &&on_done) noexcept {
        return fwd_link().param_get_async(id, timeout_ms, std::forward<Fn>(on_done));
    }
    /** @brief Asynchronously invoke remote command by numeric ID. */
    template <typename Fn>
    Status cmd_send(uint16_t id, int64_t arg, bool use_sbo, uint32_t timeout_ms, Fn &&on_done) noexcept {
        return fwd_link().cmd_send(id, arg, use_sbo, timeout_ms, std::forward<Fn>(on_done));
    }
    /** @brief Return milliseconds until next scheduled link action from `now_ms`. */
    uint32_t next_wait(uint32_t now_ms) const noexcept { return fwd_link().next_wait(now_ms); }
    /** @brief Remotely subscribe or update stream `id` period. */
    template <typename Fn>
    Status stream_set_period(uint16_t id, uint32_t period_ms, uint32_t timeout_ms, Fn &&on_done) noexcept {
        return fwd_link().stream_set_period(id, period_ms, timeout_ms, std::forward<Fn>(on_done));
    }
    /** @brief Transmit a contiguous byte buffer with C completion callback. */
    Status send_buf(uint16_t target_id, std::span<const uint8_t> data, odx_cmd_done_fn_t on_done = nullptr,
                    void *ctx = nullptr, uint8_t qos = ODX_QOS_BULK) noexcept {
        return fwd_link().send_buf(target_id, data, on_done, ctx, qos);
    }
    /** @brief Transmit a contiguous byte buffer using callable completion. */
    template <typename Fn>
        requires(!std::convertible_to<std::decay_t<Fn>, odx_cmd_done_fn_t>)
    Status send_buf(uint16_t target_id, std::span<const uint8_t> data, Fn &&on_done,
                    uint8_t qos = ODX_QOS_BULK) noexcept {
        return fwd_link().send_buf(target_id, data, std::forward<Fn>(on_done), qos);
    }
    /** @brief Stream arbitrary-length buffer via pull reader callback and C completion. */
    Status send_buf_reader(uint16_t target_id, uint32_t total_len, odx_buf_reader_fn_t reader, void *reader_ctx,
                           odx_cmd_done_fn_t on_done = nullptr, void *done_ctx = nullptr,
                           uint8_t qos = ODX_QOS_BULK) noexcept {
        return fwd_link().send_buf_reader(target_id, total_len, reader, reader_ctx, on_done, done_ctx, qos);
    }
};

/** @brief CRTP mixin forwarding discovery, transfer-reader, and peer-control methods to `Derived::fwd_link()`. */
template <typename Derived> class CompositeLinkForwardMixin : public CompositeLinkNumericMixin<Derived> {
    friend Derived;
    using NumBase = CompositeLinkNumericMixin<Derived>;
    using NumBase::fwd_link, NumBase::resolve_fwd_xfer_id;

    CompositeLinkForwardMixin() noexcept = default;

public:
    using NumBase::blob_bind_sink, NumBase::buf_bind, NumBase::call_async, NumBase::cmd, NumBase::cmd_send,
        NumBase::get_async, NumBase::log, NumBase::log_at, NumBase::param, NumBase::param_get, NumBase::param_set,
        NumBase::param_val, NumBase::push, NumBase::send_buf, NumBase::send_buf_reader, NumBase::set_async,
        NumBase::set_unit, NumBase::stream, NumBase::stream_last, NumBase::stream_rx;

    /** @brief Stream arbitrary-length buffer via pull reader callback and callable completion. */
    template <typename Fn>
        requires(!std::convertible_to<std::decay_t<Fn>, odx_cmd_done_fn_t>)
    Status send_buf_reader(uint16_t target_id, uint32_t total_len, odx_buf_reader_fn_t reader, void *reader_ctx,
                           Fn &&on_done, uint8_t qos = ODX_QOS_BULK) noexcept {
        return fwd_link().send_buf_reader(target_id, total_len, reader, reader_ctx, std::forward<Fn>(on_done), qos);
    }
    /** @brief Asynchronously send buffer/BLOB payload to symbolic catalog target `name`. */
    template <typename Fn>
        requires(!std::convertible_to<std::decay_t<Fn>, odx_cmd_done_fn_t>) &&
                std::invocable<std::decay_t<Fn> &, const CmdResult &>
    Status send_async(std::string_view name, std::span<const uint8_t> data, Fn &&on_done,
                      uint8_t qos = ODX_QOS_BULK) noexcept {
        const uint16_t tid = resolve_fwd_xfer_id(name);
        return (tid == 0U) ? Status::InvalidArg : fwd_link().send_buf(tid, data, std::forward<Fn>(on_done), qos);
    }
    /** @brief Fire-and-forget async buffer/BLOB send to symbolic catalog target `name`. */
    Status send_async(std::string_view name, std::span<const uint8_t> data, uint8_t qos = ODX_QOS_BULK) noexcept {
        return send_async(name, data, [](const CmdResult &) {}, qos);
    }
    /** @brief Asynchronously stream buffer/BLOB to symbolic catalog target `name` via pull reader. */
    template <typename Fn>
        requires(!std::convertible_to<std::decay_t<Fn>, odx_cmd_done_fn_t>) &&
                std::invocable<std::decay_t<Fn> &, const CmdResult &>
    Status send_reader_async(std::string_view name, uint32_t total_len, odx_buf_reader_fn_t reader, void *reader_ctx,
                             Fn &&on_done, uint8_t qos = ODX_QOS_BULK) noexcept {
        const uint16_t tid = resolve_fwd_xfer_id(name);
        return (tid == 0U)
                   ? Status::InvalidArg
                   : fwd_link().send_buf_reader(tid, total_len, reader, reader_ctx, std::forward<Fn>(on_done), qos);
    }
    /** @brief Fire-and-forget asynchronous pull-reader stream to symbolic catalog target `name`. */
    Status send_reader_async(std::string_view name, uint32_t total_len, odx_buf_reader_fn_t reader, void *reader_ctx,
                             uint8_t qos = ODX_QOS_BULK) noexcept {
        return send_reader_async(name, total_len, reader, reader_ctx, [](const CmdResult &) {}, qos);
    }
    /** @brief Perform HELLO handshake and negotiate `min(mtu_A, mtu_B)` and CRC profile. */
    template <typename Fn> Status connect_async(uint32_t timeout_ms, Fn &&on_done) noexcept {
        return fwd_link().connect_async(timeout_ms, std::forward<Fn>(on_done));
    }
    /** @brief Request remote peer capabilities and catalog summary (`HELLO`). */
    template <typename Fn> Status hello_req_async(uint32_t timeout_ms, Fn &&on_done) noexcept {
        return fwd_link().hello_req_async(timeout_ms, std::forward<Fn>(on_done));
    }
    /** @brief Fetch paginated remote catalog entries starting at `cursor`. */
    template <typename ItemFn, typename DoneFn>
    Status browse_async(uint16_t cursor, uint32_t timeout_ms, ItemFn &&on_item, DoneFn &&on_done) noexcept {
        return fwd_link().browse_async(cursor, timeout_ms, std::forward<ItemFn>(on_item),
                                       std::forward<DoneFn>(on_done));
    }
    /** @brief Query remote `ODX_ENUM` dictionary schema `enum_id` asynchronously. */
    template <typename ItemFn, typename DoneFn>
    Status enum_get_async(uint16_t enum_id, uint32_t timeout_ms, ItemFn &&on_item, DoneFn &&on_done) noexcept {
        return fwd_link().enum_get_async(enum_id, timeout_ms, std::forward<ItemFn>(on_item),
                                         std::forward<DoneFn>(on_done));
    }
    /** @brief Assign raw `unit_code` and `si_prefix` metadata to entry `id`. */
    Status set_unit(uint16_t id, uint16_t unit_code, int8_t si_prefix = 0) noexcept {
        return fwd_link().set_unit(id, unit_code, si_prefix);
    }
    /** @brief Assign typed `Unit` and `SiPrefix` metadata to entry `id`. */
    Status set_unit(uint16_t id, Unit unit, SiPrefix prefix = SiPrefix::None) noexcept {
        return fwd_link().set_unit(id, unit, prefix);
    }
    /** @brief Compute 64-bit FNV-1a schema hash of the local catalog. */
    uint64_t catalog_hash() const noexcept { return fwd_link().catalog_hash(); }
    /** @brief Update outbound multi-drop `dst_node_id` (`0` = unaddressed). */
    void set_dst_node_id(uint16_t id) noexcept { fwd_link().set_dst_node_id(id); }
    /** @brief Return current outbound multi-drop `dst_node_id`. */
    uint16_t dst_node_id() const noexcept { return fwd_link().dst_node_id(); }
    /** @brief Update expected remote `node_id` filter (`0` = accept any). */
    void set_expected_node_id(uint16_t id) noexcept { fwd_link().set_expected_node_id(id); }
    /** @brief Switch active multi-drop peer (`dst_node_id` + `expected_node_id`). */
    void select_peer(uint16_t peer_node_id) noexcept { fwd_link().select_peer(peer_node_id); }
    /** @brief Access mutable underlying `odx::Link`. */
    auto &link() noexcept { return fwd_link(); }
    /** @brief Access const underlying `odx::Link`. */
    const auto &link() const noexcept { return fwd_link(); }
    /** @brief Access mutable underlying C `odx_link_t`. */
    odx_link_t *raw() noexcept { return fwd_link().raw(); }
    /** @brief Access const underlying C `odx_link_t`. */
    const odx_link_t *raw() const noexcept { return fwd_link().raw(); }

    /** @cond INTERNAL */
    template <typename Fn, typename LaunchFn> Status start_cmd_slot(Fn &&on_done, LaunchFn &&launch) noexcept {
        return fwd_link().start_cmd_slot(std::forward<Fn>(on_done), std::forward<LaunchFn>(launch));
    }
    template <typename Fn, typename LaunchFn> Status start_schema_slot(Fn &&on_done, LaunchFn &&launch) noexcept {
        return fwd_link().start_schema_slot(std::forward<Fn>(on_done), std::forward<LaunchFn>(launch));
    }
    LinkFnSlot *alloc_cmd_slot_impl() noexcept { return fwd_link().alloc_cmd_slot_impl(); }
    void clear_cmd_slots_impl() noexcept { fwd_link().clear_cmd_slots_impl(); }
    std::optional<bool> find_remote_sbo(std::string_view, LinkKind) const noexcept { return std::nullopt; }
    std::optional<uint16_t> find_remote_id(std::string_view, LinkKind) const noexcept { return std::nullopt; }
    /** @endcond */
};

} /* namespace detail */

} /* namespace odx */

#endif /* ORDATRIX_DETAIL_CPP_NODE_FWD_HPP */
