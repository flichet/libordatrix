/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_cpp_link_xfer.hpp
 * @brief Async schema, buffer/blob transfer, and transaction-control mixin for `odx::LinkBase`.
 */
#ifndef ORDATRIX_DETAIL_CPP_LINK_XFER_HPP
#define ORDATRIX_DETAIL_CPP_LINK_XFER_HPP

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

#include "ordatrix/detail/odx_cpp_core.hpp"
#include "ordatrix/detail/odx_cpp_link_traits.hpp"
#include "ordatrix/detail/odx_cpp_opt_structs.hpp"
#include "ordatrix/odx_link_opts.h"

namespace odx {

namespace detail {

/** @cond INTERNAL */

template <typename Derived> inline uint16_t resolve_remote_xfer_id(const Derived &d, std::string_view name) noexcept {
    if (const auto rid = d.find_remote_id(name, LinkKind::Blob)) { return *rid; }
    if (const auto bid = d.find_remote_id(name, LinkKind::Buf)) { return *bid; }
    return odx::name_id(name);
}

template <typename Fn>
inline Status send_buf_functor(odx_link_t &raw, LinkFnSlot &long_slot,
                               std::array<LinkFnSlot, ODX_LINK_MAX_PENDING_SINGLE> &single_slots, uint16_t target_id,
                               std::span<const uint8_t> data, Fn &&on_done, uint8_t qos) noexcept {
    if ((target_id < ODX_LINK_MIN_USER_ID) || (target_id > ODX_LINK_MAX_USER_ID)) { return Status::InvalidArg; }
    if (data.size() > ODX_MAX_BLOB_SIZE) { return Status::MtuExceeded; }
    if ((data.data() == nullptr) && !data.empty()) { return Status::InvalidArg; }
    const uint32_t len = static_cast<uint32_t>(data.size());
    const bool is_long = raw.has_pipe && (len > static_cast<uint32_t>(raw.session.effective_max_payload));
    return start_xfer_slot(
        raw.has_pipe, raw.tx_xfer.active, is_long, long_slot, single_slots, std::forward<Fn>(on_done),
        [&](odx_cmd_done_fn_t cb, void *ctx) { return odx_send_buf(&raw, target_id, data.data(), len, qos, cb, ctx); });
}

struct LinkReaderXferSpec {
    uint16_t target_id;
    uint32_t total_len;
    odx_buf_reader_fn_t reader;
    void *reader_ctx;
    uint8_t qos;
};

template <typename Fn>
inline Status send_buf_reader_functor(odx_link_t &raw, LinkFnSlot &long_slot,
                                      std::array<LinkFnSlot, ODX_LINK_MAX_PENDING_SINGLE> &single_slots,
                                      const LinkReaderXferSpec &spec, Fn &&on_done) noexcept {
    if ((spec.target_id < ODX_LINK_MIN_USER_ID) || (spec.target_id > ODX_LINK_MAX_USER_ID) ||
        (spec.reader == nullptr)) {
        return Status::InvalidArg;
    }
    if (spec.total_len > ODX_MAX_BLOB_SIZE) { return Status::MtuExceeded; }
    const bool is_long = raw.has_pipe && (spec.total_len > static_cast<uint32_t>(raw.session.effective_max_payload));
    return start_xfer_slot(raw.has_pipe, raw.tx_xfer.active, is_long, long_slot, single_slots,
                           std::forward<Fn>(on_done), [&](odx_cmd_done_fn_t cb, void *ctx) {
                               return odx_send_buf_reader(&raw, spec.target_id, spec.total_len, spec.reader,
                                                          spec.reader_ctx, spec.qos, cb, ctx);
                           });
}

/** @endcond */

/** @brief CRTP mixin supplying async discovery, buffer/BLOB transfer, and transaction-control methods. */
template <typename Derived> class LinkXferMixin {
    friend Derived;
    LinkXferMixin() noexcept = default;
    /** @cond INTERNAL */
    Derived &self() noexcept { return *static_cast<Derived *>(this); }
    /** @endcond */

public:
    /** @brief Read remote parameter `id` value asynchronously over the schema channel. */
    template <typename Fn> Status param_get_async(uint16_t id, uint32_t timeout_ms, Fn &&on_done) noexcept {
        using DFn = std::decay_t<Fn>;
        return self().start_schema_cb(std::forward<Fn>(on_done), [&]() {
            return odx_link_param_get_async(&self().raw_, id, timeout_ms, &invoke_pget_slot<DFn>,
                                            &self().schema_slots_);
        });
    }
    /** @brief Query peer identity, advertised datagram endpoint, and catalog entry count. */
    template <typename Fn> Status hello_req_async(uint32_t timeout_ms, Fn &&on_done) noexcept {
        using DFn = std::decay_t<Fn>;
        return self().start_schema_cb(std::forward<Fn>(on_done), [&]() {
            return odx_link_hello_req_async(&self().raw_, timeout_ms, &invoke_hello_slot<DFn>, &self().schema_slots_);
        });
    }
    /** @brief Perform HELLO handshake and negotiate `min(mtu_A, mtu_B)` and CRC profile. */
    template <typename Fn> Status connect_async(uint32_t timeout_ms, Fn &&on_done) noexcept {
        using DFn = std::decay_t<Fn>;
        return self().start_schema_cb(std::forward<Fn>(on_done), [&]() {
            return odx_link_connect_async(&self().raw_, timeout_ms, &invoke_hello_slot<DFn>, &self().schema_slots_);
        });
    }
    /** @brief Bind static byte buffer target (`ODX_LINK_KIND_BUF`). */
    Status buf_bind(uint16_t id, std::string_view name, std::span<uint8_t> rx_buf, uint8_t flags = ODX_RW,
                    odx_buf_ready_fn_t on_ready = nullptr, void *ctx = nullptr) noexcept {
        char cname[ODX_LINK_NAME_MAX]{};
        if (!copy_link_name(name, cname)) { return Status::InvalidArg; }
        return to_status(odx_buf_bind(&self().raw_, id, cname, rx_buf.data(), rx_buf.size(), flags, on_ready, ctx));
    }
    /** @brief Bind static byte buffer target (`ODX_LINK_KIND_BUF`) under symbolic `name`. */
    Status buf_bind(std::string_view name, std::span<uint8_t> rx_buf, ModeFlags flags = ModeFlags::ReadWrite,
                    odx_buf_ready_fn_t on_ready = nullptr, void *ctx = nullptr) noexcept {
        char cname[ODX_LINK_NAME_MAX]{};
        if (!copy_link_name(name, cname)) { return Status::InvalidArg; }
        return to_status(odx_buf(&self().raw_, cname, rx_buf.data(), rx_buf.size(),
                                 static_cast<odx_mode_flags_t>(flags), on_ready, ctx));
    }
    /** @brief Bind streaming zero-RAM sink entry (`ODX_LINK_KIND_BLOB`). */
    Status blob_bind_sink(uint16_t id, std::string_view name, odx_blob_chunk_fn_t on_chunk,
                          odx_blob_commit_fn_t on_commit = nullptr, odx_blob_abort_fn_t on_abort = nullptr,
                          void *ctx = nullptr, uint8_t flags = ODX_RW) noexcept {
        char cname[ODX_LINK_NAME_MAX]{};
        if (!copy_link_name(name, cname)) { return Status::InvalidArg; }
        return to_status(odx_blob_bind_sink(&self().raw_, id, cname, flags, on_chunk, on_commit, on_abort, ctx));
    }
    /** @brief Bind streaming zero-RAM sink entry (`ODX_LINK_KIND_BLOB`) under symbolic `name`. */
    Status blob_bind_sink(std::string_view name, odx_blob_chunk_fn_t on_chunk, odx_blob_commit_fn_t on_commit = nullptr,
                          odx_blob_abort_fn_t on_abort = nullptr, void *ctx = nullptr,
                          ModeFlags flags = ModeFlags::ReadWrite) noexcept {
        char cname[ODX_LINK_NAME_MAX]{};
        if (!copy_link_name(name, cname)) { return Status::InvalidArg; }
        return to_status(
            odx_blob(&self().raw_, cname, static_cast<odx_mode_flags_t>(flags), on_chunk, on_commit, on_abort, ctx));
    }
    /** @brief Transmit arbitrary-length buffer over reliable channel. */
    Status send_buf(uint16_t target_id, std::span<const uint8_t> data, odx_cmd_done_fn_t on_done = nullptr,
                    void *ctx = nullptr, uint8_t qos = ODX_QOS_BULK) noexcept {
        if (data.size() > ODX_MAX_BLOB_SIZE) { return Status::MtuExceeded; }
        return to_status(
            odx_send_buf(&self().raw_, target_id, data.data(), static_cast<uint32_t>(data.size()), qos, on_done, ctx));
    }
    /** @brief Transmit arbitrary-length buffer with functor completion callback. */
    template <typename Fn>
        requires(!std::convertible_to<std::decay_t<Fn>, odx_cmd_done_fn_t>)
    Status send_buf(uint16_t target_id, std::span<const uint8_t> data, Fn &&on_done,
                    uint8_t qos = ODX_QOS_BULK) noexcept {
        return send_buf_functor(self().raw_, self().long_xfer_slot_, self().single_xfer_slots_, target_id, data,
                                std::forward<Fn>(on_done), qos);
    }
    /** @brief Stream arbitrary-length buffer via zero-RAM pull reader callback. */
    Status send_buf_reader(uint16_t target_id, uint32_t total_len, odx_buf_reader_fn_t reader, void *reader_ctx,
                           odx_cmd_done_fn_t on_done = nullptr, void *done_ctx = nullptr,
                           uint8_t qos = ODX_QOS_BULK) noexcept {
        return to_status(
            odx_send_buf_reader(&self().raw_, target_id, total_len, reader, reader_ctx, qos, on_done, done_ctx));
    }
    /** @brief Stream arbitrary-length buffer via pull reader callback with functor completion. */
    template <typename Fn>
        requires(!std::convertible_to<std::decay_t<Fn>, odx_cmd_done_fn_t>)
    Status send_buf_reader(uint16_t target_id, uint32_t total_len, odx_buf_reader_fn_t reader, void *reader_ctx,
                           Fn &&on_done, uint8_t qos = ODX_QOS_BULK) noexcept {
        const LinkReaderXferSpec spec{target_id, total_len, reader, reader_ctx, qos};
        return send_buf_reader_functor(self().raw_, self().long_xfer_slot_, self().single_xfer_slots_, spec,
                                       std::forward<Fn>(on_done));
    }
    /** @brief Asynchronously send buffer/BLOB payload to symbolic catalog target `name`. */
    template <typename Fn>
        requires(!std::convertible_to<std::decay_t<Fn>, odx_cmd_done_fn_t>) &&
                std::invocable<std::decay_t<Fn> &, const CmdResult &>
    Status send_async(std::string_view name, std::span<const uint8_t> data, Fn &&on_done,
                      uint8_t qos = ODX_QOS_BULK) noexcept {
        const uint16_t tid = resolve_remote_xfer_id(self(), name);
        return (tid == 0U) ? Status::InvalidArg : send_buf(tid, data, std::forward<Fn>(on_done), qos);
    }
    /** @brief Fire-and-forget asynchronous buffer/BLOB send to symbolic catalog target `name`. */
    Status send_async(std::string_view name, std::span<const uint8_t> data, uint8_t qos = ODX_QOS_BULK) noexcept {
        return send_async(name, data, [](const CmdResult &) {}, qos);
    }
    /** @brief Asynchronously stream buffer/BLOB to symbolic catalog target `name` via pull reader. */
    template <typename Fn>
        requires(!std::convertible_to<std::decay_t<Fn>, odx_cmd_done_fn_t>) &&
                std::invocable<std::decay_t<Fn> &, const CmdResult &>
    Status send_reader_async(std::string_view name, uint32_t total_len, odx_buf_reader_fn_t reader, void *reader_ctx,
                             Fn &&on_done, uint8_t qos = ODX_QOS_BULK) noexcept {
        const uint16_t tid = resolve_remote_xfer_id(self(), name);
        return (tid == 0U) ? Status::InvalidArg
                           : send_buf_reader(tid, total_len, reader, reader_ctx, std::forward<Fn>(on_done), qos);
    }
    /** @brief Fire-and-forget asynchronous pull-reader stream to symbolic catalog target `name`. */
    Status send_reader_async(std::string_view name, uint32_t total_len, odx_buf_reader_fn_t reader, void *reader_ctx,
                             uint8_t qos = ODX_QOS_BULK) noexcept {
        return send_reader_async(name, total_len, reader, reader_ctx, [](const CmdResult &) {}, qos);
    }

public:
    /** @brief Fetch paginated remote catalog entries starting at `cursor`. */
    template <typename ItemFn, typename DoneFn>
    Status browse_async(uint16_t cursor, uint32_t timeout_ms, ItemFn &&on_item, DoneFn &&on_done) noexcept {
        using DItem = std::decay_t<ItemFn>;
        using DDone = std::decay_t<DoneFn>;
        if (self().schema_busy()) { return Status::TxBusy; }
        self().schema_slots_.clear();
        (void)self().schema_slots_.item.emplace(std::forward<ItemFn>(on_item));
        (void)self().schema_slots_.schema.emplace(std::forward<DoneFn>(on_done));
        odx_status_t st = odx_link_browse_async(&self().raw_, cursor, timeout_ms, &invoke_bitem_slot<DItem>,
                                                &invoke_bdone_slot<DDone>, &self().schema_slots_);
        if (st != ODX_OK) { self().schema_slots_.clear(); }
        return to_status(st);
    }
    /** @brief Fetch remote enum descriptor `enum_id` (`1 .. ODX_LINK_MAX_ENUM_TYPES`). */
    template <typename ItemFn, typename DoneFn>
    Status enum_get_async(uint16_t enum_id, uint32_t timeout_ms, ItemFn &&on_item, DoneFn &&on_done) noexcept {
        using DItem = std::decay_t<ItemFn>;
        using DDone = std::decay_t<DoneFn>;
        if (self().schema_busy()) { return Status::TxBusy; }
        self().schema_slots_.clear();
        (void)self().schema_slots_.item.emplace(std::forward<ItemFn>(on_item));
        (void)self().schema_slots_.schema.emplace(std::forward<DoneFn>(on_done));
        odx_status_t st = odx_link_enum_get_async(&self().raw_, enum_id, timeout_ms, &invoke_eitem_slot<DItem>,
                                                  &invoke_edone_slot<DDone>, &self().schema_slots_);
        if (st != ODX_OK) { self().schema_slots_.clear(); }
        return to_status(st);
    }
    /** @brief Cancel any in-flight schema request (`param_get`/`hello`/`browse`/`enum_get`). */
    void cancel_pending_schema(Status reason = Status::Io) noexcept {
        odx_link_cancel_pending_schema(&self().raw_, static_cast<odx_status_t>(reason));
    }
    /** @brief Silently cancel any active client command transaction. */
    void cancel_txn() noexcept {
        if (self().raw_.has_pipe) { odx_session_cancel_txn(&self().raw_.session); }
        self().clear_auto_sbo_state();
        if (!self().txn_busy()) { self().txn_slot_.clear(); }
    }
    /** @brief Abort active command transaction and invoke its completion handler with `reason`. */
    void abort_txn(Status reason = Status::Io) noexcept {
        if (self().raw_.has_pipe) { odx_session_abort_txn(&self().raw_.session, static_cast<odx_status_t>(reason)); }
        self().clear_auto_sbo_state();
        if (!self().txn_busy()) { self().txn_slot_.clear(); }
    }
};

} /* namespace detail */

} /* namespace odx */

#endif /* ORDATRIX_DETAIL_CPP_LINK_XFER_HPP */
