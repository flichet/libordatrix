/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_persist.hpp
 * @brief Zero-allocation C++20 wrapper for `odx_persist_t` (`odx::Persist`).
 */
#ifndef ODX_PERSIST_HPP
#define ODX_PERSIST_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

#include "ordatrix/detail/odx_cpp_link_base.hpp"
#include "ordatrix/odx_persist.h"

namespace odx {

/**
 * @brief Fixed-capacity zero-heap dual-slot A/B parameter persistence manager (`odx_persist_t`).
 *
 * @tparam SlotCap Snapshot scratch/slot capacity in bytes (`>= ODX_PERSIST_MIN_SCRATCH`).
 */
template <size_t SlotCap = 1024U> class Persist {
    static_assert(SlotCap >= ODX_PERSIST_MIN_SCRATCH, "SlotCap must be >= ODX_PERSIST_MIN_SCRATCH");

public:
    /** @brief Construct an uninitialized zero-heap persistence handle. */
    Persist() = default;

    Persist(const Persist &) = delete;
    Persist &operator=(const Persist &) = delete;
    Persist(Persist &&) = delete;
    Persist &operator=(Persist &&) = delete;

    /** @brief Scrub internal scratch and binding state upon destruction. */
    ~Persist() noexcept {
        std::memset(&raw_, 0, sizeof(raw_));
        std::memset(&cmd_binding_, 0, sizeof(cmd_binding_));
        scratch_.fill(0U);
    }

    /** @brief Initialize A/B NV persistence engine using @p nv_io and optional @p slot_cap. */
    [[nodiscard]] Status init(const odx_persist_nv_io_t &nv_io, void *nv_ctx, size_t slot_cap = SlotCap) noexcept {
        odx_persist_cfg_t cfg{};
        cfg.nv_io = &nv_io;
        cfg.nv_ctx = nv_ctx;
        cfg.scratch_buf = scratch_.data();
        cfg.scratch_cap = scratch_.size();
        cfg.slot_cap = slot_cap;
        return to_status(odx_persist_init(&raw_, &cfg));
    }

    /** @brief Snapshot writable parameters of @p link into the inactive NV slot with CRC read-back. */
    [[nodiscard]] Status save(const odx_link_t *link) noexcept { return to_status(odx_persist_save(&raw_, link)); }
    /** @brief Snapshot writable parameters of @p link (`RawLinkProvider`) into inactive NV slot. */
    template <RawLinkProvider L> [[nodiscard]] Status save(L &link) noexcept { return save(link.raw()); }
    /** @brief Snapshot writable parameters of const `LinkBase` into inactive NV slot. */
    [[nodiscard]] Status save(const LinkBase &link) noexcept { return save(link.raw()); }
    /** @brief Snapshot writable parameters of threaded host @p link under its internal mutex. */
    template <typename L>
        requires(!RawLinkProvider<L>) && requires(const L &l) { l.with_raw_link([](const odx_link_t &) {}); }
    [[nodiscard]] Status save(const L &link) {
        if constexpr (requires(const L &l) { l.is_in_sync_cb(); }) {
            if (link.is_in_sync_cb()) { return Status::TxBusy; }
        }
        return link.with_raw_link([&](const odx_link_t &raw_link) { return save(&raw_link); });
    }

    /** @brief Restore the latest valid NV snapshot into @p link (falling back on older slot if corrupt). */
    [[nodiscard]] Status load(odx_link_t *link, odx_persist_report_t *out_report = nullptr) noexcept {
        return to_status(odx_persist_load(&raw_, link, out_report));
    }
    /** @brief Restore the latest valid NV snapshot into @p link (`RawLinkProvider`). */
    template <RawLinkProvider L>
    [[nodiscard]] Status load(L &link, odx_persist_report_t *out_report = nullptr) noexcept {
        return load(link.raw(), out_report);
    }
    /** @brief Restore the latest valid NV snapshot into threaded host @p link under its internal mutex. */
    template <typename L>
        requires(!RawLinkProvider<L>) && requires(L &l) { l.with_raw_link([](odx_link_t &) {}); }
    [[nodiscard]] Status load(L &link, odx_persist_report_t *out_report = nullptr) {
        if constexpr (requires(const L &l) { l.is_in_sync_cb(); }) {
            if (link.is_in_sync_cb()) { return Status::TxBusy; }
        }
        return link.with_raw_link([&](odx_link_t &raw_link) { return load(&raw_link, out_report); });
    }

    /** @brief Bind a save/load control command onto @p link (`arg == 0` saves, `arg != 0` loads). */
    template <RawLinkProvider L>
    [[nodiscard]] Status bind_cmd(L &link, uint16_t cmd_id, std::string_view name,
                                  Access access = Access::ReadWrite) noexcept {
        char cname[ODX_LINK_NAME_MAX]{};
        if (!detail::copy_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        cmd_binding_.persist = &raw_;
        cmd_binding_.link = link.raw();
        return to_status(odx_link_cmd_bind(link.raw(), cmd_id, cname, &odx_persist_cmd_handler, &cmd_binding_,
                                           static_cast<uint8_t>(access)));
    }

    /** @brief Bind symbolic save/load command (`arg == 0` saves, `arg != 0` loads) onto @p node. */
    template <typename L>
    [[nodiscard]] Status bind(L &node, std::string_view name,
                              ModeFlags flags = ModeFlags::Sbo) noexcept(RawLinkProvider<L>) {
        if constexpr (!RawLinkProvider<L>) {
            if constexpr (requires(const L &l) { l.is_in_sync_cb(); }) {
                if (node.is_in_sync_cb()) { return Status::TxBusy; }
            }
        }
        char cname[ODX_LINK_NAME_MAX]{};
        CmdOpts co{};
        if (!detail::copy_link_name(name, cname) || (cname[0] == '\0') ||
            !detail::build_cmd_opts_from_flags(flags, co)) {
            return Status::InvalidArg;
        }
        const odx_cmd_opts_t copts = detail::build_c_cmd_opts(co);
        if constexpr (RawLinkProvider<L>) {
            cmd_binding_.persist = &raw_;
            cmd_binding_.link = node.raw();
            return to_status(odx_link_cmd_add(node.raw(), cname, &odx_persist_cmd_handler, &cmd_binding_, &copts));
        } else {
            return node.with_raw_link([&](odx_link_t &raw_link) {
                cmd_binding_.persist = &raw_;
                cmd_binding_.link = &raw_link;
                return to_status(odx_link_cmd_add(&raw_link, cname, &odx_persist_cmd_handler, &cmd_binding_, &copts));
            });
        }
    }

    /** @brief Return mutable pointer to underlying C11 `odx_persist_t`. */
    [[nodiscard]] odx_persist_t *raw() noexcept { return &raw_; }
    /** @brief Return const pointer to underlying C11 `odx_persist_t`. */
    [[nodiscard]] const odx_persist_t *raw() const noexcept { return &raw_; }
    /** @brief Return mutable pointer to underlying C11 `odx_persist_t` (`raw()` alias). */
    [[nodiscard]] odx_persist_t *c_persist() noexcept { return &raw_; }
    /** @brief Return const pointer to underlying C11 `odx_persist_t` (`raw()` alias). */
    [[nodiscard]] const odx_persist_t *c_persist() const noexcept { return &raw_; }

private:
    odx_persist_t raw_{};
    odx_persist_cmd_binding_t cmd_binding_{};
    std::array<uint8_t, SlotCap> scratch_{};
};

} // namespace odx

#endif /* ODX_PERSIST_HPP */
