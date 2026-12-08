/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_ota.hpp
 * @brief Zero-allocation fail-closed C++20 wrapper for `odx_ota_t` (`odx::OtaReceiver`).
 */
#ifndef ODX_OTA_HPP
#define ODX_OTA_HPP

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

#include "ordatrix/detail/odx_cpp_link_base.hpp"
#include "ordatrix/odx_ota.h"

namespace odx {

/** @brief Zero-heap fail-closed streaming OTA firmware receiver (`odx_ota_t`). */
class OtaReceiver {
public:
    /** @brief Construct an uninitialized OTA receiver. */
    OtaReceiver() = default;

    OtaReceiver(const OtaReceiver &) = delete;
    OtaReceiver &operator=(const OtaReceiver &) = delete;
    OtaReceiver(OtaReceiver &&) = delete;
    OtaReceiver &operator=(OtaReceiver &&) = delete;

    /** @brief Scrub internal receiver state upon destruction. */
    ~OtaReceiver() noexcept { std::memset(&raw_, 0, sizeof(raw_)); }

    /** @brief Fail-closed initialization validating flash vtable and optional hash/verify hooks. */
    [[nodiscard]] Status init(const odx_ota_cfg_t &cfg) noexcept { return to_status(odx_ota_init(&raw_, &cfg)); }

    /** @brief Reset receiver state back to `ODX_OTA_STATE_IDLE` (aborting dirty flash if needed). */
    [[nodiscard]] Status reset() noexcept { return to_status(odx_ota_reset(&raw_)); }

    /** @brief Bind this OTA receiver onto @p link as a streaming `ODX_LINK_KIND_BLOB` sink. */
    template <RawLinkProvider L>
    [[nodiscard]] Status bind_blob_sink(L &link, uint16_t id, std::string_view name) noexcept {
        char cname[ODX_LINK_NAME_MAX]{};
        if (!detail::copy_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        return to_status(odx_ota_bind_link(&raw_, link.raw(), id, cname));
    }

    /** @brief Bind this OTA receiver onto threaded link @p link as a streaming `ODX_LINK_KIND_BLOB` sink. */
    template <typename L>
        requires(!RawLinkProvider<L>) && requires(L &l) { l.with_raw_link([](odx_link_t &) {}); }
    [[nodiscard]] Status bind_blob_sink(L &link, uint16_t id, std::string_view name) {
        if constexpr (requires(const L &l) { l.is_in_sync_cb(); }) {
            if (link.is_in_sync_cb()) { return Status::TxBusy; }
        }
        char cname[ODX_LINK_NAME_MAX]{};
        if (!detail::copy_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        return link.with_raw_link([&](odx_link_t &rl) { return to_status(odx_ota_bind_link(&raw_, &rl, id, cname)); });
    }

    /** @brief Bind this OTA receiver onto @p node by symbolic `name` (`ODX_LINK_KIND_BLOB`). */
    template <typename L>
    [[nodiscard]] Status bind(L &node, std::string_view name,
                              ModeFlags flags = ModeFlags::ReadWrite) noexcept(RawLinkProvider<L>) {
        if constexpr (!RawLinkProvider<L>) {
            if constexpr (requires(const L &l) { l.is_in_sync_cb(); }) {
                if (node.is_in_sync_cb()) { return Status::TxBusy; }
            }
        }
        char cname[ODX_LINK_NAME_MAX]{};
        if (!detail::copy_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        if constexpr (RawLinkProvider<L>) {
            return to_status(odx_ota_bind(&raw_, node.raw(), cname, static_cast<odx_mode_flags_t>(flags)));
        } else {
            return node.with_raw_link([&](odx_link_t &rl) {
                return to_status(odx_ota_bind(&raw_, &rl, cname, static_cast<odx_mode_flags_t>(flags)));
            });
        }
    }

    /** @brief Bind this OTA receiver onto @p link (`bind_blob_sink` alias matching `odx_ota_bind_link`). */
    template <typename L>
    [[nodiscard]] Status bind_link(L &link, uint16_t id, std::string_view name) noexcept(RawLinkProvider<L>) {
        return bind_blob_sink(link, id, name);
    }

    /** @brief Bind SBO commit command onto @p link to activate a `VERIFIED` image. */
    template <RawLinkProvider L>
    [[nodiscard]] Status bind_commit_cmd(L &link, uint16_t cmd_id, std::string_view name) noexcept {
        char cname[ODX_LINK_NAME_MAX]{};
        if (!detail::copy_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        return to_status(odx_ota_bind_commit_cmd(&raw_, link.raw(), cmd_id, cname));
    }

    /** @brief Bind SBO commit command by symbolic `name` onto @p node. */
    template <typename L>
    [[nodiscard]] Status bind_commit(L &node, std::string_view name) noexcept(RawLinkProvider<L>) {
        if constexpr (!RawLinkProvider<L>) {
            if constexpr (requires(const L &l) { l.is_in_sync_cb(); }) {
                if (node.is_in_sync_cb()) { return Status::TxBusy; }
            }
        }
        char cname[ODX_LINK_NAME_MAX]{};
        if (!detail::copy_link_name(name, cname) || (cname[0] == '\0')) { return Status::InvalidArg; }
        if constexpr (RawLinkProvider<L>) {
            return to_status(odx_ota_bind_commit(&raw_, node.raw(), cname));
        } else {
            return node.with_raw_link(
                [&](odx_link_t &rl) { return to_status(odx_ota_bind_commit(&raw_, &rl, cname)); });
        }
    }

    /** @brief Return current OTA receiver state. */
    [[nodiscard]] odx_ota_state_t state() const noexcept { return raw_.state; }
    /** @brief Return snapshot of diagnostic counters. */
    [[nodiscard]] odx_ota_stats_t stats() const noexcept { return raw_.stats; }
    /** @brief Return verified/committed image size in bytes. */
    [[nodiscard]] uint32_t image_size() const noexcept { return raw_.image_size; }
    /** @brief Return verified/committed finalized `ODX_CRC32C`. */
    [[nodiscard]] uint32_t image_crc32c() const noexcept { return raw_.image_crc32c; }
    /** @brief Return mutable pointer to underlying C11 `odx_ota_t`. */
    [[nodiscard]] odx_ota_t *raw() noexcept { return &raw_; }
    /** @brief Return const pointer to underlying C11 `odx_ota_t`. */
    [[nodiscard]] const odx_ota_t *raw() const noexcept { return &raw_; }
    /** @brief Return mutable pointer to underlying C11 `odx_ota_t` (`raw()` alias). */
    [[nodiscard]] odx_ota_t *c_ota() noexcept { return &raw_; }
    /** @brief Return const pointer to underlying C11 `odx_ota_t` (`raw()` alias). */
    [[nodiscard]] const odx_ota_t *c_ota() const noexcept { return &raw_; }

private:
    odx_ota_t raw_{};
};

} // namespace odx

#endif /* ODX_OTA_HPP */
