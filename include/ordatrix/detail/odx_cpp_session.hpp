/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_cpp_session.hpp
 * @brief Zero-allocation C++20 `Session` wrapper managing stream framing, SBO, and transactions.
 */
#ifndef ORDATRIX_DETAIL_CPP_SESSION_HPP
#define ORDATRIX_DETAIL_CPP_SESSION_HPP

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <span>
#include <type_traits>
#include <utility>

#include "ordatrix/detail/odx_cbor_bind.hpp"
#include "ordatrix/detail/odx_cpp_core.hpp"
#include "ordatrix/detail/odx_reflect.hpp"
#include "ordatrix/ordatrix.h"

namespace odx {

namespace detail {
/** @cond INTERNAL */
inline void clear_session_txn_cb(void *storage, void (*&destroy)(void *)) noexcept {
    if (destroy != nullptr) {
        destroy(storage);
        destroy = nullptr;
    }
}

template <typename Fn>
inline void invoke_session_txn_fn(void *ctx, void *storage, void (*&destroy)(void *), const odx_cmd_result_t *c_res) {
    (void)ctx;
    auto *stored = std::launder(reinterpret_cast<Fn *>(storage));
    Fn local_fn(std::move(*stored));
    stored->~Fn();
    destroy = nullptr;
    if constexpr (std::is_pointer_v<Fn>) {
        if (local_fn == nullptr) { return; }
    }
    CmdResult res{
        to_status(c_res->status), static_cast<NackReason>(c_res->nack_reason), c_res->cmd_id, c_res->req_id,
        c_res->idempotent_hit,
    };
    local_fn(res);
}

template <typename Params>
inline odx_status_t encode_session_params_cb(void *ctx, uint8_t *out, uint16_t cap, uint16_t *out_len) noexcept {
    size_t n = 0U;
    Status st = encode_cbor(*static_cast<const Params *>(ctx), std::span<uint8_t>(out, cap), n);
    if (ok(st)) { *out_len = static_cast<uint16_t>(n); }
    return static_cast<odx_status_t>(st);
}
template <typename Fn> struct SessionTxnCtx {
    uint8_t *cb_buf{nullptr};
    void (**destroy)(void *){nullptr};
    static void invoke(void *ctx, const odx_cmd_result_t *c_res) {
        auto *self = static_cast<SessionTxnCtx *>(ctx);
        detail::invoke_session_txn_fn<Fn>(ctx, self->cb_buf, *self->destroy, c_res);
    }
};
/** @endcond */

/** @cond INTERNAL */
struct SessionTxnSlot {
    uint8_t *cb_buf;
    size_t cb_cap;
    void (*&destroy)(void *);
};

struct SessionTxnExecArgs {
    bool sbo;
    uint16_t cmd_id;
    uint32_t timeout_ms;
    odx_cmd_done_fn_t cb_fn;
    void *cb_ctx;
    uint32_t *req_id;
};

template <typename Fn>
inline Status session_start_txn_fn(odx_session_t &raw, SessionTxnSlot slot, uint16_t max_cbor,
                                   std::span<const uint8_t> cbor, const SessionTxnExecArgs &args,
                                   Fn &&on_done) noexcept {
    using DecayedFn = std::decay_t<Fn>;
    static_assert(sizeof(DecayedFn) <= 64U, "Transaction callback exceeds 64-byte inline buffer");
    static_assert(alignof(DecayedFn) <= alignof(std::max_align_t), "Transaction callback alignment unsupported");
    if (sizeof(DecayedFn) > slot.cb_cap) { return Status::InvalidArg; }
    if (cbor.size() > max_cbor) { return Status::MtuExceeded; }
    if (odx_session_txn_busy(&raw)) { return Status::TxBusy; }
    clear_session_txn_cb(slot.cb_buf, slot.destroy);
    ::new (slot.cb_buf) DecayedFn(std::forward<Fn>(on_done));
    slot.destroy = [](void *p) { std::launder(reinterpret_cast<DecayedFn *>(p))->~DecayedFn(); };
    uint16_t cbor_len = static_cast<uint16_t>(cbor.size());
    odx_status_t st = args.sbo ? odx_session_exec_sbo(&raw, args.cmd_id, cbor.data(), cbor_len, args.timeout_ms,
                                                      args.cb_fn, args.cb_ctx, args.req_id)
                               : odx_session_exec(&raw, args.cmd_id, cbor.data(), cbor_len, args.timeout_ms, args.cb_fn,
                                                  args.cb_ctx, args.req_id);
    if (st != ODX_OK) { clear_session_txn_cb(slot.cb_buf, slot.destroy); }
    return to_status(st);
}

template <ReflectedStruct Params, typename Fn>
inline Status session_start_txn_fill_fn(odx_session_t &raw, SessionTxnSlot slot, const Params &params,
                                        const SessionTxnExecArgs &args, Fn &&on_done) noexcept {
    using DecayedFn = std::decay_t<Fn>;
    static_assert(sizeof(DecayedFn) <= 64U, "Transaction callback exceeds 64-byte inline buffer");
    static_assert(alignof(DecayedFn) <= alignof(std::max_align_t), "Transaction callback alignment unsupported");
    if (sizeof(DecayedFn) > slot.cb_cap) { return Status::InvalidArg; }
    if (odx_session_txn_busy(&raw)) { return Status::TxBusy; }
    clear_session_txn_cb(slot.cb_buf, slot.destroy);
    ::new (slot.cb_buf) DecayedFn(std::forward<Fn>(on_done));
    slot.destroy = [](void *p) { std::launder(reinterpret_cast<DecayedFn *>(p))->~DecayedFn(); };
    odx_status_t st =
        odx_session_exec_fill(&raw, args.sbo, args.cmd_id, &encode_session_params_cb<Params>,
                              const_cast<Params *>(&params), args.timeout_ms, args.cb_fn, args.cb_ctx, args.req_id);
    if (st != ODX_OK) { clear_session_txn_cb(slot.cb_buf, slot.destroy); }
    return to_status(st);
}
/** @endcond */

} /* namespace detail */

/** @cond INTERNAL */
namespace detail {
inline Status session_send_raw_frame(odx_session_t &raw, std::span<const uint8_t> frame) noexcept {
    if (frame.size() > 0xFFFFU) { return Status::MtuExceeded; }
    return to_status(odx_session_send_raw_frame(&raw, frame.data(), static_cast<uint16_t>(frame.size())));
}

inline Status session_send_cmd(odx_session_t &raw, bool is_prepare, uint16_t cmd_id, std::span<const uint8_t> cbor,
                               uint32_t *req_id) noexcept {
    uint16_t max_pl = (raw.effective_max_payload > 0U) ? raw.effective_max_payload : ODX_DEFAULT_MAX_PAYLOAD;
    if (cbor.size() > max_pl) { return Status::MtuExceeded; }
    odx_status_t st =
        is_prepare ? odx_session_send_cmd_prepare(&raw, cmd_id, cbor.data(), static_cast<uint16_t>(cbor.size()), req_id)
                   : odx_session_send_cmd_exec(&raw, cmd_id, cbor.data(), static_cast<uint16_t>(cbor.size()), req_id);
    return to_status(st);
}

inline Status session_exec_raw(odx_session_t &raw, std::span<const uint8_t> cbor,
                               const SessionTxnExecArgs &args) noexcept {
    uint16_t max_pl = (raw.effective_max_payload > 0U) ? raw.effective_max_payload : ODX_DEFAULT_MAX_PAYLOAD;
    if (cbor.size() > max_pl) { return Status::MtuExceeded; }
    odx_status_t st = args.sbo
                          ? odx_session_exec_sbo(&raw, args.cmd_id, cbor.data(), static_cast<uint16_t>(cbor.size()),
                                                 args.timeout_ms, args.cb_fn, args.cb_ctx, args.req_id)
                          : odx_session_exec(&raw, args.cmd_id, cbor.data(), static_cast<uint16_t>(cbor.size()),
                                             args.timeout_ms, args.cb_fn, args.cb_ctx, args.req_id);
    return to_status(st);
}
} /* namespace detail */
/** @endcond */

/** @brief Zero-allocation C++20 reliable stream session owning `RxCap` and `TxCap` ring buffers. */
template <size_t RxCap = ODX_SESSION_MIN_RX_BUF, size_t TxCap = ODX_SESSION_MIN_TX_BUF> class Session {
public:
    static_assert(RxCap >= (2U * static_cast<size_t>(ODX_MIN_FRAME_SIZE)), "RxCap must be >= 2 * ODX_MIN_FRAME_SIZE");
    static_assert(TxCap >= ODX_MIN_FRAME_SIZE, "TxCap must be >= ODX_MIN_FRAME_SIZE");
    /** @brief Maximum single-frame CBOR command/response payload capacity for `TxCap`. */
    static constexpr size_t kMaxCborCap =
        (TxCap > (ODX_HDR_SIZE + 1U)) ? (((TxCap - ODX_HDR_SIZE - 1U) <= (ODX_MAX_FRAME_SIZE - ODX_HDR_SIZE - 1U))
                                             ? (TxCap - ODX_HDR_SIZE - 1U)
                                             : (ODX_MAX_FRAME_SIZE - ODX_HDR_SIZE - 1U))
                                      : 1U;

    Session() = default;
    Session(const Session &) = delete;
    Session &operator=(const Session &) = delete;
    ~Session() {
        clear_txn_cb();
        std::memset(&raw_, 0, sizeof(raw_));
    }

    /** @brief Initialize session over `io`, handler object, node/boot IDs, SBO/heartbeat timers,
     * and framing mode. */
    template <typename Handler>
        requires std::is_class_v<std::remove_cvref_t<Handler>>
    Status init(const odx_pipe_io_t &io, void *io_ctx, Handler &handler, uint16_t node_id, uint32_t boot_id,
                uint16_t expected_node_id = ODX_NODE_ID_ANY, uint32_t sbo_ttl_ms = ODX_SBO_DEFAULT_TTL_MS,
                uint32_t req_timeout_ms = 0U, uint32_t hb_interval_ms = 0U, uint32_t hb_timeout_ms = 0U,
                uint16_t max_frame_size = 0U, bool allow_dgram_frames = false,
                void (*on_dgram_frame)(void *, const uint8_t *, uint16_t, uint32_t) = nullptr,
                uint32_t rx_assembly_timeout_ms = 0U) noexcept {
        clear_txn_cb();
        cbs_ = make_callbacks<Handler>();
        odx_session_cfg_t cfg{&io,
                              io_ctx,
                              &cbs_,
                              &handler,
                              rx_buf_.data(),
                              rx_buf_.size(),
                              tx_buf_.data(),
                              tx_buf_.size(),
                              node_id,
                              boot_id,
                              expected_node_id,
                              sbo_ttl_ms,
                              req_timeout_ms,
                              hb_interval_ms,
                              hb_timeout_ms,
                              max_frame_size,
                              allow_dgram_frames,
                              on_dgram_frame,
                              rx_assembly_timeout_ms};
        return to_status(odx_session_init(&raw_, &cfg));
    }

    /** @brief Push arbitrary received byte chunks into the session +1 B resync parser. */
    Status feed(std::span<const uint8_t> data) noexcept {
        return to_status(odx_session_feed(&raw_, data.data(), data.size()));
    }
    /** @brief Flush queued TX bytes and advance SBO, heartbeat, and transaction timers at `now_ms`.
     */
    Status poll(uint32_t now_ms) noexcept { return to_status(odx_session_poll(&raw_, now_ms)); }
    /** @brief Return read-only reference to accumulated session runtime statistics. */
    const odx_session_stats_t &stats() const noexcept { return *odx_session_stats(&raw_); }
    /** @brief Return number of queued outbound bytes waiting in TX buffer. */
    size_t tx_queued() const noexcept { return raw_.tx_count; }
    /** @brief Return true while an outbound `exec` / `exec_critical` transaction is active. */
    bool txn_busy() const noexcept { return odx_session_txn_busy(&raw_); }
    /** @brief Cancel the active client transaction without invoking its completion callback. */
    void cancel_txn() noexcept {
        odx_session_cancel_txn(&raw_);
        clear_txn_cb();
    }
    /** @brief Abort the active client transaction and notify its completion callback with `st`. */
    void abort_txn(Status st = Status::Io) noexcept {
        odx_session_abort_txn(&raw_, static_cast<odx_status_t>(st));
        if (!txn_busy()) { clear_txn_cb(); }
    }

    /** @brief Set outbound multi-drop `dst_node_id` (`0` disables addressing, `0xFFFF` broadcasts).
     */
    void set_dst_node_id(uint16_t id) noexcept { odx_session_set_dst_node_id(&raw_, id); }
    /** @brief Return current outbound multi-drop `dst_node_id` (`0` = unaddressed). */
    uint16_t dst_node_id() const noexcept { return odx_session_get_dst_node_id(&raw_); }
    /** @brief Queue a pre-encoded wire frame onto the session TX ring. */
    Status send_raw_frame(std::span<const uint8_t> frame) noexcept {
        return detail::session_send_raw_frame(raw_, frame);
    }
    /** @brief Transmit an `ODX_MSG_HEARTBEAT` liveness frame. */
    Status send_heartbeat(uint32_t *req_id = nullptr) noexcept {
        return to_status(odx_session_send_heartbeat(&raw_, req_id));
    }
    /** @brief Transmit an `ODX_MSG_SCHEMA_REQ` manifest query for `schema_id`. */
    Status send_schema_req(uint16_t schema_id, uint32_t *req_id = nullptr) noexcept {
        return to_status(odx_session_send_schema_req(&raw_, schema_id, req_id));
    }
    /** @brief Transmit a raw `ODX_MSG_CMD_EXEC` frame with optional CBOR payload. */
    Status send_cmd_exec(uint16_t cmd_id, std::span<const uint8_t> cbor = {}, uint32_t *req_id = nullptr) noexcept {
        return detail::session_send_cmd(raw_, false, cmd_id, cbor, req_id);
    }
    /** @brief Transmit an `ODX_MSG_CMD_PREPARE` arming frame with optional CBOR payload. */
    Status send_cmd_prepare(uint16_t cmd_id, std::span<const uint8_t> cbor = {}, uint32_t *req_id = nullptr) noexcept {
        return detail::session_send_cmd(raw_, true, cmd_id, cbor, req_id);
    }
    /** @brief Transmit an `ODX_MSG_CMD_COMMIT` frame confirming armed `prepare_token`. */
    Status send_cmd_commit(uint16_t cmd_id, uint64_t prepare_token, uint32_t *req_id = nullptr) noexcept {
        return to_status(odx_session_send_cmd_commit(&raw_, cmd_id, prepare_token, req_id));
    }
    /** @brief Transmit an `ODX_MSG_CMD_CANCEL` frame disarming staged SBO state. */
    Status send_cmd_cancel(uint16_t cmd_id, uint32_t *req_id = nullptr) noexcept {
        odx_status_t st = odx_session_send_cmd_cancel(&raw_, cmd_id, req_id);
        if ((st == ODX_OK) && !txn_busy()) { clear_txn_cb(); }
        return to_status(st);
    }

    /** @brief Execute command `cmd_id` asynchronously with raw CBOR payload and C callback. */
    Status exec(uint16_t cmd_id, std::span<const uint8_t> cbor = {}, uint32_t timeout_ms = 0U,
                odx_cmd_done_fn_t on_done = nullptr, void *user_ctx = nullptr, uint32_t *req_id = nullptr) noexcept {
        return detail::session_exec_raw(raw_, cbor, {false, cmd_id, timeout_ms, on_done, user_ctx, req_id});
    }

    /** @brief Execute command `cmd_id` asynchronously with raw CBOR payload and inline callable
     * `on_done`. */
    template <typename Fn>
        requires std::invocable<Fn &, const CmdResult &>
    Status exec(uint16_t cmd_id, std::span<const uint8_t> cbor, Fn &&on_done, uint32_t timeout_ms = 0U,
                uint32_t *req_id = nullptr) noexcept {
        return start_txn_fn(false, cmd_id, cbor, timeout_ms, std::forward<Fn>(on_done), req_id);
    }

    /** @brief Execute zero-argument command `cmd_id` asynchronously with inline callable `on_done`.
     */
    template <typename Fn>
        requires std::invocable<Fn &, const CmdResult &>
    Status exec(uint16_t cmd_id, Fn &&on_done, uint32_t timeout_ms = 0U, uint32_t *req_id = nullptr) noexcept {
        return exec(cmd_id, std::span<const uint8_t>{}, std::forward<Fn>(on_done), timeout_ms, req_id);
    }

    /** @brief Encode reflected struct `params` as CBOR and execute command `cmd_id` with C
     * callback. */
    template <ReflectedStruct Params>
    Status exec(uint16_t cmd_id, const Params &params, uint32_t timeout_ms = 0U, odx_cmd_done_fn_t on_done = nullptr,
                void *user_ctx = nullptr, uint32_t *req_id = nullptr) noexcept {
        return start_txn_fill(false, cmd_id, params, timeout_ms, on_done, user_ctx, req_id);
    }

    /** @brief Encode reflected struct `params` as CBOR and execute command `cmd_id` with callable
     * `on_done`. */
    template <ReflectedStruct Params, typename Fn>
        requires std::invocable<Fn &, const CmdResult &>
    Status exec(uint16_t cmd_id, const Params &params, Fn &&on_done, uint32_t timeout_ms = 0U,
                uint32_t *req_id = nullptr) noexcept {
        return start_txn_fill_fn(false, cmd_id, params, timeout_ms, std::forward<Fn>(on_done), req_id);
    }

    /** @brief Execute two-phase SBO (`Prepare -> Commit`) command with raw CBOR payload and C
     * callback. */
    Status exec_critical(uint16_t cmd_id, std::span<const uint8_t> cbor = {}, uint32_t timeout_ms = 0U,
                         odx_cmd_done_fn_t on_done = nullptr, void *user_ctx = nullptr,
                         uint32_t *req_id = nullptr) noexcept {
        return detail::session_exec_raw(raw_, cbor, {true, cmd_id, timeout_ms, on_done, user_ctx, req_id});
    }

    /** @brief Execute two-phase SBO command with raw CBOR payload and inline callable `on_done`. */
    template <typename Fn>
        requires std::invocable<Fn &, const CmdResult &>
    Status exec_critical(uint16_t cmd_id, std::span<const uint8_t> cbor, Fn &&on_done, uint32_t timeout_ms = 0U,
                         uint32_t *req_id = nullptr) noexcept {
        return start_txn_fn(true, cmd_id, cbor, timeout_ms, std::forward<Fn>(on_done), req_id);
    }

    /** @brief Execute zero-argument two-phase SBO command with inline callable `on_done`. */
    template <typename Fn>
        requires std::invocable<Fn &, const CmdResult &>
    Status exec_critical(uint16_t cmd_id, Fn &&on_done, uint32_t timeout_ms = 0U, uint32_t *req_id = nullptr) noexcept {
        return exec_critical(cmd_id, std::span<const uint8_t>{}, std::forward<Fn>(on_done), timeout_ms, req_id);
    }

    /** @brief Encode reflected struct `params` as CBOR and execute SBO command with C callback. */
    template <ReflectedStruct Params>
    Status exec_critical(uint16_t cmd_id, const Params &params, uint32_t timeout_ms = 0U,
                         odx_cmd_done_fn_t on_done = nullptr, void *user_ctx = nullptr,
                         uint32_t *req_id = nullptr) noexcept {
        return start_txn_fill(true, cmd_id, params, timeout_ms, on_done, user_ctx, req_id);
    }

    /** @brief Encode reflected struct `params` as CBOR and execute SBO command with callable
     * `on_done`. */
    template <ReflectedStruct Params, typename Fn>
        requires std::invocable<Fn &, const CmdResult &>
    Status exec_critical(uint16_t cmd_id, const Params &params, Fn &&on_done, uint32_t timeout_ms = 0U,
                         uint32_t *req_id = nullptr) noexcept {
        return start_txn_fill_fn(true, cmd_id, params, timeout_ms, std::forward<Fn>(on_done), req_id);
    }

    /** @brief Return mutable pointer to underlying `odx_session_t`. */
    odx_session_t *raw() noexcept { return &raw_; }
    /** @brief Return const pointer to underlying `odx_session_t`. */
    const odx_session_t *raw() const noexcept { return &raw_; }

private:
    uint16_t max_cbor_payload() const noexcept {
        return (raw_.effective_max_payload > 0U) ? raw_.effective_max_payload : ODX_DEFAULT_MAX_PAYLOAD;
    }

    void clear_txn_cb() noexcept { detail::clear_session_txn_cb(txn_cb_storage_.data(), txn_cb_destroy_); }

    template <typename Fn> static void invoke_txn_fn(void *ctx, const odx_cmd_result_t *c_res) {
        auto *self = static_cast<Session *>(ctx);
        detail::invoke_session_txn_fn<Fn>(ctx, self->txn_cb_storage_.data(), self->txn_cb_destroy_, c_res);
    }

    template <typename Fn>
    Status start_txn_fn(bool sbo, uint16_t cmd_id, std::span<const uint8_t> cbor, uint32_t timeout_ms, Fn &&on_done,
                        uint32_t *req_id) noexcept {
        using DecayedFn = std::decay_t<Fn>;
        return detail::session_start_txn_fn(
            raw_, {txn_cb_storage_.data(), txn_cb_storage_.size(), txn_cb_destroy_}, max_cbor_payload(), cbor,
            {sbo, cmd_id, timeout_ms, &Session::invoke_txn_fn<DecayedFn>, this, req_id}, std::forward<Fn>(on_done));
    }

    template <ReflectedStruct Params>
    Status start_txn_fill(bool sbo, uint16_t cmd_id, const Params &params, uint32_t timeout_ms,
                          odx_cmd_done_fn_t on_done, void *user_ctx, uint32_t *req_id) noexcept {
        return to_status(odx_session_exec_fill(&raw_, sbo, cmd_id, &detail::encode_session_params_cb<Params>,
                                               const_cast<Params *>(&params), timeout_ms, on_done, user_ctx, req_id));
    }

    template <ReflectedStruct Params, typename Fn>
    Status start_txn_fill_fn(bool sbo, uint16_t cmd_id, const Params &params, uint32_t timeout_ms, Fn &&on_done,
                             uint32_t *req_id) noexcept {
        using DecayedFn = std::decay_t<Fn>;
        return detail::session_start_txn_fill_fn(
            raw_, {txn_cb_storage_.data(), txn_cb_storage_.size(), txn_cb_destroy_}, params,
            {sbo, cmd_id, timeout_ms, &Session::invoke_txn_fn<DecayedFn>, this, req_id}, std::forward<Fn>(on_done));
    }

    std::array<uint8_t, RxCap> rx_buf_{};
    std::array<uint8_t, TxCap> tx_buf_{};
    odx_app_callbacks_t cbs_{};
    odx_session_t raw_{};
    alignas(std::max_align_t) std::array<uint8_t, 64> txn_cb_storage_{};
    void (*txn_cb_destroy_)(void *) = nullptr;
};

} /* namespace odx */

#endif /* ORDATRIX_DETAIL_CPP_SESSION_HPP */
