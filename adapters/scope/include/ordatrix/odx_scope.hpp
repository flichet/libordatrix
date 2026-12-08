/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_scope.hpp
 * @brief Zero-allocation C++20 wrapper for `odx_scope_t` (`odx::Scope`).
 */
#ifndef ODX_SCOPE_HPP
#define ODX_SCOPE_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <type_traits>
#include <utility>

#include "ordatrix/detail/odx_cpp_link_base.hpp"
#include "ordatrix/odx_scope.h"

namespace odx {

/**
 * @brief Fixed-capacity zero-heap pre-trigger RAM oscilloscope (`odx_scope_t`).
 *
 * @tparam MaxChannels Maximum bound channels `[1 .. ODX_SCOPE_MAX_CHANNELS]`.
 * @tparam SampleRows  Ring depth in chronological sample rows (`>= 2`).
 */
template <size_t MaxChannels = ODX_SCOPE_MAX_CHANNELS, size_t SampleRows = 128U> class Scope {
    static_assert((MaxChannels > 0U) && (MaxChannels <= ODX_SCOPE_MAX_CHANNELS),
                  "MaxChannels must be in [1 .. ODX_SCOPE_MAX_CHANNELS]");
    static_assert((SampleRows >= 2U) && (SampleRows <= UINT32_MAX), "SampleRows must be in [2 .. UINT32_MAX]");

public:
    /** @brief Construct an uninitialized fixed-capacity scope. */
    Scope() = default;

    Scope(const Scope &) = delete;
    Scope &operator=(const Scope &) = delete;
    Scope(Scope &&) = delete;
    Scope &operator=(Scope &&) = delete;

    /** @brief Scrub internal scope state upon destruction. */
    ~Scope() noexcept {
        reset_narrow_slots();
        std::memset(&raw_, 0, sizeof(raw_));
    }

    /** @brief Initialize backing sample ring storage. */
    [[nodiscard]] Status init() noexcept {
        reset_narrow_slots();
        odx_scope_cfg_t cfg{};
        cfg.sample_buf = sample_buf_.data();
        cfg.sample_buf_cap = sample_buf_.size();
        cfg.sample_depth = static_cast<uint32_t>(SampleRows);
        return to_status(odx_scope_init(&raw_, &cfg));
    }

    /**
     * @brief Bind a typed scalar reference @p var under @p channel_id.
     * @note Narrow enums (`sizeof(T) < 4`) are copied and widened into internal 32-bit staging slots
     *       on each `tick()` call so zero unaligned/sub-word pointer aliasing occurs.
     */
    template <LinkScalar T> [[nodiscard]] Status add_channel(uint16_t channel_id, const T &var) noexcept {
        if (raw_.channel_count == 0U) { reset_narrow_slots(); }
        if (raw_.channel_count >= MaxChannels) { return Status::BufferTooSmall; }
        using CleanT = std::remove_cv_t<T>;
        if constexpr (!std::is_same_v<CleanT, bool> && (sizeof(CleanT) < 4U)) {
            const uint8_t idx = raw_.channel_count;
            odx_status_t st = odx_scope_add_channel(
                &raw_, channel_id, static_cast<odx_val_type_t>(LinkValueTraits<T>::type), &narrow_vals_[idx].u64);
            if (st == ODX_OK) {
                narrow_slots_[idx].src = &var;
                narrow_slots_[idx].copy_widen = &widen_narrow<CleanT>;
                narrow_active_ = true;
                narrow_slots_[idx].copy_widen(narrow_slots_[idx].src, narrow_vals_[idx]);
            }
            return to_status(st);
        } else {
            return to_status(
                odx_scope_add_channel(&raw_, channel_id, static_cast<odx_val_type_t>(LinkValueTraits<T>::type), &var));
        }
    }

    /** @brief Arm scope trigger and pre-trigger window geometry. */
    [[nodiscard]] Status arm(const odx_scope_trig_cfg_t &trig) noexcept {
        return to_status(odx_scope_arm(&raw_, &trig));
    }

    /** @brief Force manual trigger transition while armed. */
    [[nodiscard]] Status force_trigger() noexcept { return to_status(odx_scope_force_trigger(&raw_)); }

    /** @brief Advance scope sampling clock and evaluate triggers at @p timestamp. */
    [[nodiscard]] Status tick(uint32_t timestamp) noexcept {
        if (narrow_active_) {
            for (size_t i = 0U; i < raw_.channel_count; ++i) {
                if (narrow_slots_[i].copy_widen != nullptr) {
                    narrow_slots_[i].copy_widen(narrow_slots_[i].src, narrow_vals_[i]);
                }
            }
        }
        return to_status(odx_scope_tick(&raw_, timestamp));
    }

    /** @brief Stream the captured waveform to @p target_id over @p link in zero extra RAM. */
    template <typename L, typename Fn>
        requires requires(L &l) {
            l.send_buf_reader(uint16_t{}, uint32_t{}, &odx_scope_read_chunk, static_cast<void *>(nullptr),
                              std::declval<Fn &&>());
        }
    [[nodiscard]] Status send_via_link(L &link, uint16_t target_id, Fn &&on_done) noexcept {
        if (raw_.state != ODX_SCOPE_STATE_CAPTURED) { return Status::InvalidArg; }
        return link.send_buf_reader(target_id, odx_scope_export_size(&raw_), &odx_scope_read_chunk, &raw_,
                                    std::forward<Fn>(on_done));
    }

    /** @brief Stream captured waveform to remote symbolic target `name` with completion callback. */
    template <typename L, typename Fn>
        requires requires(L &l) {
            l.send_buf_reader(uint16_t{}, uint32_t{}, &odx_scope_read_chunk, static_cast<void *>(nullptr),
                              std::declval<Fn &&>());
        }
    [[nodiscard]] Status send(L &node, std::string_view name, Fn &&on_done) noexcept {
        if (raw_.state != ODX_SCOPE_STATE_CAPTURED) { return Status::InvalidArg; }
        const uint16_t tid = resolve_target_id(node, name);
        if (tid == 0U) { return Status::InvalidArg; }
        return node.send_buf_reader(tid, odx_scope_export_size(&raw_), &odx_scope_read_chunk, &raw_,
                                    std::forward<Fn>(on_done));
    }

    /** @brief Stream captured waveform to remote symbolic target `name` (fire-and-forget async or blocking). */
    template <typename L> [[nodiscard]] Status send(L &node, std::string_view name, uint32_t timeout_ms = 30000U) {
        if (raw_.state != ODX_SCOPE_STATE_CAPTURED) { return Status::InvalidArg; }
        if constexpr (requires(L &l) {
                          l.send_buf_reader(name, uint32_t{}, &odx_scope_read_chunk, static_cast<void *>(nullptr),
                                            timeout_ms);
                      }) {
            return node.send_buf_reader(name, odx_scope_export_size(&raw_), &odx_scope_read_chunk, &raw_, timeout_ms);
        } else {
            const uint16_t tid = resolve_target_id(node, name);
            if (tid == 0U) { return Status::InvalidArg; }
            (void)timeout_ms;
            return node.send_buf_reader(tid, odx_scope_export_size(&raw_), &odx_scope_read_chunk, &raw_,
                                        [](const CmdResult &) {});
        }
    }

    /** @brief Return current capture state. */
    [[nodiscard]] odx_scope_state_t state() const noexcept { return raw_.state; }
    /** @brief Return serialized byte count once captured. */
    [[nodiscard]] uint32_t export_size() const noexcept { return odx_scope_export_size(&raw_); }
    /** @brief Return mutable pointer to underlying C11 `odx_scope_t`. */
    [[nodiscard]] odx_scope_t *raw() noexcept { return &raw_; }
    /** @brief Return const pointer to underlying C11 `odx_scope_t`. */
    [[nodiscard]] const odx_scope_t *raw() const noexcept { return &raw_; }
    /** @brief Return mutable pointer to underlying C11 `odx_scope_t` (`raw()` alias). */
    [[nodiscard]] odx_scope_t *c_scope() noexcept { return &raw_; }
    /** @brief Return const pointer to underlying C11 `odx_scope_t` (`raw()` alias). */
    [[nodiscard]] const odx_scope_t *c_scope() const noexcept { return &raw_; }

private:
    union NarrowStage {
        int32_t i32;
        uint32_t u32;
        uint64_t u64;
    };

    struct NarrowSlot {
        const void *src{nullptr};
        void (*copy_widen)(const void *, NarrowStage &) noexcept {nullptr};
    };

    template <typename T> struct NarrowUnderlying {
        using type = T;
    };
    template <typename T>
        requires std::is_enum_v<T>
    struct NarrowUnderlying<T> {
        using type = std::underlying_type_t<T>;
    };

    template <typename L> static uint16_t resolve_target_id(const L &node, std::string_view name) noexcept {
        if constexpr (requires(const L &l) { l.find_remote_id(name, LinkKind::Blob); }) {
            if (const auto rid = node.find_remote_id(name, LinkKind::Blob)) { return *rid; }
            if (const auto bid = node.find_remote_id(name, LinkKind::Buf)) { return *bid; }
        }
        return odx::name_id(name);
    }

    template <typename E> static void widen_narrow(const void *src, NarrowStage &dst) noexcept {
        using U = typename NarrowUnderlying<E>::type;
        dst.u64 = 0ULL;
        if constexpr ((sizeof(U) == 1U) && std::is_signed_v<U>) {
            uint8_t u8 = 0U;
            std::memcpy(&u8, src, 1U);
            dst.i32 = (u8 >= 0x80U) ? (static_cast<int32_t>(u8) - 256) : static_cast<int32_t>(u8);
        } else {
            U raw_val{};
            std::memcpy(&raw_val, src, sizeof(U));
            if constexpr (std::is_signed_v<U>) {
                dst.i32 = static_cast<int32_t>(raw_val);
            } else {
                dst.u32 = static_cast<uint32_t>(raw_val);
            }
        }
    }

    void reset_narrow_slots() noexcept {
        narrow_active_ = false;
        narrow_slots_ = {};
        narrow_vals_ = {};
    }

    static constexpr size_t kMaxRowStride = ODX_SCOPE_TS_SIZE + (MaxChannels * 8U);
    odx_scope_t raw_{};
    std::array<uint8_t, SampleRows * kMaxRowStride> sample_buf_{};
    std::array<NarrowStage, MaxChannels> narrow_vals_{};
    std::array<NarrowSlot, MaxChannels> narrow_slots_{};
    bool narrow_active_{false};
};

} // namespace odx

#endif /* ODX_SCOPE_HPP */
