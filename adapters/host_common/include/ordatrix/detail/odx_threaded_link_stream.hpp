/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_threaded_link_stream.hpp
 * @brief Shared thread-safe telemetry stream publishing, logging, and cache lookup mixin.
 */
#ifndef ORDATRIX_HOST_DETAIL_THREADED_LINK_STREAM_HPP
#define ORDATRIX_HOST_DETAIL_THREADED_LINK_STREAM_HPP

#include <mutex>
#include <optional>
#include <string_view>

#include "ordatrix/detail/odx_threaded_link_ctrl.hpp"

namespace odx {
namespace host_detail {

/** @brief Shared thread-safe telemetry stream publishing, logging, and cache lookup mixin. */
template <typename ControlBase> class ThreadedLinkStream : public ControlBase {
public:
    using ControlBase::ControlBase;
    using ControlBase::stream;

    /** @brief Emit telemetry scalar sample on channel `id` stamped at `tick_ms`. */
    template <LinkScalar T> Status stream(uint16_t id, T val, uint32_t tick_ms) {
        odx_link_val_t lv = LinkValueTraits<T>::box(val);
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        return send_stream_wire_locked(id, lv, tick_ms);
    }
    /** @brief Emit telemetry scalar sample on channel `id` using current monotonic clock. */
    template <LinkScalar T> Status stream(uint16_t id, T val) { return stream(id, val, this->transport_now_ms()); }
    /** @brief Emit telemetry scalar sample by registered TX stream `name` at `tick_ms`. */
    template <LinkScalar T> Status stream(std::string_view name, T val, uint32_t tick_ms) {
        return push(name, val, tick_ms);
    }
    /** @brief Emit telemetry scalar sample by registered TX stream `name` using current monotonic clock. */
    template <LinkScalar T> Status stream(std::string_view name, T val) {
        return push(name, val, this->transport_now_ms());
    }
    /** @brief Push one telemetry sample onto stream `name` (inheriting registered QoS). */
    template <LinkScalar T> Status push(std::string_view name, T val, uint32_t tick_ms) {
        odx_link_val_t box = LinkValueTraits<T>::box(val);
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        const odx_link_entry_t *e = find_local_entry(this->link_, name, ODX_LINK_KIND_STREAM, false);
        if (e == nullptr) {
            const uint16_t fid = odx::name_id(name);
            if (fid == 0U) { return Status::InvalidArg; }
            return send_stream_wire_locked(fid, box, tick_ms, std::nullopt);
        }
        odx_link_val_t wire{};
        Status cst = convert_box_for(box, e->val_type, wire);
        return ok(cst) ? send_stream_wire_locked(e->id, wire, tick_ms, std::nullopt) : cst;
    }
    /** @brief Push one telemetry sample onto stream `name` using current monotonic clock. */
    template <LinkScalar T> Status push(std::string_view name, T val) {
        return push(name, val, this->transport_now_ms());
    }
    /** @brief Push one telemetry sample onto stream `name` with explicit `Qos` using current clock. */
    template <LinkScalar T> Status push(std::string_view name, T val, Qos qos) {
        return push(name, val, this->transport_now_ms(), qos);
    }
    /** @brief Push one telemetry sample onto stream `name` with `ModeFlags` (`Fast` or `Reliable`). */
    template <LinkScalar T> Status push(std::string_view name, T val, ModeFlags flags) {
        Qos qos = Qos::BestEffort;
        return detail::mode_flags_to_qos(flags, qos) ? push(name, val, qos) : Status::InvalidArg;
    }
    /** @brief Push one telemetry sample onto stream `name` with explicit `Qos` override. */
    template <LinkScalar T> Status push(std::string_view name, T val, uint32_t tick_ms, Qos qos) {
        odx_link_val_t box = LinkValueTraits<T>::box(val);
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        const odx_link_entry_t *e = find_local_entry(this->link_, name, ODX_LINK_KIND_STREAM, false);
        if (e == nullptr) {
            const uint16_t fid = odx::name_id(name);
            if (fid == 0U) { return Status::InvalidArg; }
            return send_stream_wire_locked(fid, box, tick_ms, qos);
        }
        odx_link_val_t wire{};
        Status cst = convert_box_for(box, e->val_type, wire);
        return ok(cst) ? send_stream_wire_locked(e->id, wire, tick_ms, qos) : cst;
    }

    /** @brief Flush any buffered outbound stream samples immediately. */
    Status stream_flush() {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        if (!this->stream_ready_locked()) { return Status::Io; }
        return to_status(odx_link_stream_flush(&this->link_));
    }

    /** @brief Emit diagnostic log message stamped at `tick_ms`. */
    Status log_at(LogLevel lvl, uint32_t tick_ms, std::string_view msg) {
        return log_at(lvl, tick_ms, msg, Qos::BestEffort);
    }
    /** @brief Emit diagnostic log message stamped at `tick_ms` with explicit `Qos` routing. */
    Status log_at(LogLevel lvl, uint32_t tick_ms, std::string_view msg, Qos qos) {
        if (msg.size() > ODX_LINK_LOG_MAX_TEXT) { return Status::MtuExceeded; }
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        const bool ready = (qos == Qos::Reliable) ? (this->is_pipe_open_locked() && this->link_.has_pipe)
                                                  : this->stream_ready_locked();
        if (!ready) { return Status::Io; }
        return to_status(odx_link_log_at_n_qos(&this->link_, static_cast<odx_log_level_t>(lvl), tick_ms,
                                               (msg.data() != nullptr) ? msg.data() : "", msg.size(),
                                               static_cast<odx_qos_t>(qos)));
    }
    /** @brief Emit diagnostic log message with severity `lvl` at current monotonic clock. */
    Status log(LogLevel lvl, std::string_view msg) { return log_at(lvl, this->transport_now_ms(), msg); }
    /** @brief Emit diagnostic log message with explicit `Qos` routing. */
    Status log(LogLevel lvl, std::string_view msg, Qos qos) { return log_at(lvl, this->transport_now_ms(), msg, qos); }
    /** @brief Emit diagnostic log message with optional severity (default `LogLevel::Info`). */
    Status log(std::string_view msg, LogLevel lvl = LogLevel::Info) {
        return log_at(lvl, this->transport_now_ms(), msg);
    }

    /** @brief Read latest received sample for stream `id`, converting safely to `T`. */
    template <LinkScalar T> Status stream_last(uint16_t id, T &out_val, uint32_t *out_tick_ms = nullptr) const {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        auto it = this->rx_map_.find(id);
        if (it == this->rx_map_.end()) { return Status::SchemaUnknown; }
        Status st = extract_scalar<T>(it->second.value, out_val);
        if (ok(st) && (out_tick_ms != nullptr)) { *out_tick_ms = it->second.tick_ms; }
        return st;
    }

    /** @brief Read latest received sample for stream `name`, converting safely to `T`. */
    template <LinkScalar T>
    Status stream_last(std::string_view name, T &out_val, uint32_t *out_tick_ms = nullptr) const {
        std::lock_guard<std::recursive_mutex> lk(this->mtx_);
        uint16_t id = 0U;
        if (auto it = this->remote_by_kind_name_.find(remote_name_key(name, LinkKind::Stream));
            it != this->remote_by_kind_name_.end()) {
            id = this->remote_catalog_[it->second].id;
        } else {
            for (const auto &[lid, lname] : this->local_rx_stream_names_) {
                if (lname == name) {
                    id = lid;
                    break;
                }
            }
        }
        if (id == 0U) {
            if (const odx_link_entry_t *e = find_local_entry(this->link_, name, ODX_LINK_KIND_STREAM, true);
                e != nullptr) {
                id = e->id;
            } else if (!this->remote_discovered_) {
                id = odx::name_id(name);
                if (id == 0U) { return Status::InvalidArg; }
            } else {
                return Status::SchemaUnknown;
            }
        }
        return stream_last<T>(id, out_val, out_tick_ms);
    }

private:
    /** @cond INTERNAL */
    Status send_stream_wire_locked(uint16_t id, const odx_link_val_t &lv, uint32_t tick_ms,
                                   std::optional<Qos> qos_override = std::nullopt) noexcept {
        const odx_link_entry_t *e = odx_link_find_entry(&this->link_, id, ODX_LINK_KIND_STREAM);
        const odx_qos_t qos =
            qos_override.has_value()
                ? static_cast<odx_qos_t>(*qos_override)
                : (((e != nullptr) && ((e->flags & ODX_LINK_RELIABLE) != 0U)) ? ODX_QOS_RELIABLE : ODX_QOS_BEST_EFFORT);
        const bool ready = (qos == ODX_QOS_RELIABLE) ? (this->is_pipe_open_locked() && this->link_.has_pipe)
                                                     : this->stream_ready_locked();
        if (!ready) { return Status::Io; }
        odx_status_t st = odx_link_stream_val_qos(&this->link_, id, &lv, tick_ms, qos);
        if ((st == ODX_OK) && (qos == ODX_QOS_BEST_EFFORT) && (this->base_cfg_.dgram_flush_interval_ms == 0U)) {
            st = odx_link_stream_flush(&this->link_);
        }
        return to_status(st);
    }
    /** @endcond */
};

} /* namespace host_detail */
} /* namespace odx */

#endif /* ORDATRIX_HOST_DETAIL_THREADED_LINK_STREAM_HPP */
