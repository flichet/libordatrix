/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_amp_shm_detail.hpp
 * @brief Zero-heap `AmpShmLinkOptions` and non-blocking `0-RTT` catalog discovery cache for
 * `AmpShmLink`.
 */
#ifndef ODX_AMP_SHM_DETAIL_HPP
#define ODX_AMP_SHM_DETAIL_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

#include "ordatrix/odx_amp_shm.h"
#include "ordatrix/ordatrix.hpp"

namespace odx {

/** @brief Configuration options for `AmpShmLink::init` (zero-heap, MCU/AMP defaults). */
struct AmpShmLinkOptions {
    uint16_t expected_node_id{ODX_NODE_ID_ANY}; /**< Expected peer node ID (`ODX_NODE_ID_ANY` latches first peer). */
    uint16_t max_frame_size{0U};                /**< Pipe MTU override (`0` keeps default `ODX_DEFAULT_FRAME_SIZE`). */
    CrcProfile crc_profile{CrcProfile::Crc8Fast}; /**< Frame CRC integrity profile. */
    bool strict_hd6{false};                       /**< Enforce Hamming distance 6 frame limits. */
    uint32_t sbo_ttl_ms{ODX_SBO_DEFAULT_TTL_MS};  /**< SBO prepare token lifetime (ms). */
    uint32_t req_timeout_ms{500U};                /**< Pipe RPC request timeout (ms). */
    uint32_t hb_interval_ms{0U};                  /**< Heartbeat interval (`0` disables). */
    uint32_t hb_timeout_ms{0U};                   /**< Heartbeat link-loss timeout (`0` disables). */
    odx_amp_shm_ops_t ops{};                      /**< Optional cache, doorbell, clock, and CRC callbacks. */
};

/** @cond INTERNAL */
namespace amp_shm_detail {

inline const odx_link_remote_item_t *find_cached_item(const odx_link_remote_item_t *items, uint16_t count,
                                                      std::string_view name) noexcept {
    for (uint16_t i = 0U; i < count; ++i) {
        if (std::string_view(items[i].name) == name) { return &items[i]; }
    }
    return nullptr;
}

inline const odx_link_remote_item_t *find_cached_item_id(const odx_link_remote_item_t *items, uint16_t count,
                                                         uint16_t id) noexcept {
    for (uint16_t i = 0U; i < count; ++i) {
        if (items[i].id == id) { return &items[i]; }
    }
    return nullptr;
}

/**
 * @brief Fixed-capacity zero-heap discovery and `0-RTT` catalog cache helper for `AmpShmLink`.
 * @tparam MaxEntries Maximum remote catalog entries stored without dynamic allocation.
 */
template <size_t MaxEntries> struct AmpShmDiscoveryCache {
    static constexpr size_t kCap = (MaxEntries > 0U) ? MaxEntries : 1U;

    std::array<odx_link_remote_item_t, kCap> items{};
    uint16_t live_count{0U};
    LinkHelloInfo remote_hello{};
    bool has_cached{false};
    uint16_t cached_node_id{0U};
    uint16_t cached_count{0U};
    uint64_t cached_hash{0ULL};
    uint32_t cache_hits{0U};
    detail::LinkFnSlot user_done_slot{};
    bool active{false};
    bool overflow{false};
    uint32_t seq{0U};

    AmpShmDiscoveryCache() noexcept = default;
    AmpShmDiscoveryCache(const AmpShmDiscoveryCache &) = delete;
    AmpShmDiscoveryCache &operator=(const AmpShmDiscoveryCache &) = delete;
    AmpShmDiscoveryCache(AmpShmDiscoveryCache &&) = delete;
    AmpShmDiscoveryCache &operator=(AmpShmDiscoveryCache &&) = delete;
    ~AmpShmDiscoveryCache() noexcept { cancel(); }

    void cancel() noexcept {
        active = false;
        overflow = false;
        ++seq;
        user_done_slot.clear();
    }

    void clear_cache() noexcept {
        live_count = 0U;
        has_cached = false;
        cached_node_id = 0U;
        cached_count = 0U;
        cached_hash = 0ULL;
        remote_hello = {};
    }

    void reset_for_init(uint16_t expected_node_id) noexcept {
        cancel();
        live_count = 0U;
        remote_hello = {};
        if ((expected_node_id != ODX_NODE_ID_ANY) && has_cached && (expected_node_id != cached_node_id)) {
            clear_cache();
        }
    }

    std::span<const odx_link_remote_item_t> live_span() const noexcept {
        return std::span<const odx_link_remote_item_t>(items.data(), live_count);
    }

    const odx_link_remote_item_t *find(std::string_view name) const noexcept {
        return find_cached_item(items.data(), live_count, name);
    }

    const odx_link_remote_item_t *find(uint16_t id) const noexcept {
        return find_cached_item_id(items.data(), live_count, id);
    }

    const odx_link_remote_item_t *find(LinkKind kind, std::string_view name) const noexcept {
        const uint8_t target_kind = static_cast<uint8_t>(kind);
        for (uint16_t i = 0U; i < live_count; ++i) {
            if ((items[i].kind == target_kind) && (std::string_view(items[i].name) == name)) { return &items[i]; }
        }
        return nullptr;
    }

    const odx_link_remote_item_t *find(std::string_view name, LinkKind kind) const noexcept { return find(kind, name); }

    template <typename DFn> void finish_user(Status st) noexcept {
        active = false;
        DFn fn = user_done_slot.template take<DFn>();
        detail::invoke_callable(fn, st);
    }

    void handle_browse_item(uint32_t run_seq, const odx_link_remote_item_t &it) noexcept {
        if (!active || (run_seq != seq)) { return; }
        if constexpr (MaxEntries > 0U) {
            if (live_count < MaxEntries) {
                items[live_count++] = it;
            } else {
                overflow = true;
            }
        } else {
            (void)it;
            overflow = true;
        }
    }

    template <typename DFn>
    void handle_browse_done(LinkBase &link, uint32_t run_seq, uint32_t timeout_ms, uint16_t cursor, Status pst,
                            uint16_t total, uint16_t next) noexcept {
        if (!active || (run_seq != seq)) { return; }
        if (!ok(pst) || overflow) {
            const Status fst = overflow ? Status::BufferTooSmall : pst;
            clear_cache();
            finish_user<DFn>(fst);
            return;
        }
        if ((next > cursor) && (next < total)) {
            start_browse_page<DFn>(link, run_seq, timeout_ms, next);
            return;
        }
        cached_node_id = remote_hello.node_id;
        cached_count = live_count;
        cached_hash = remote_hello.catalog_hash;
        has_cached = (remote_hello.catalog_hash != 0ULL);
        finish_user<DFn>(Status::Ok);
    }

    template <typename DFn>
    void start_browse_page(LinkBase &link, uint32_t run_seq, uint32_t timeout_ms, uint16_t cursor) noexcept {
        Status bst = link.browse_async(
            cursor, timeout_ms, [this, run_seq](const odx_link_remote_item_t &it) { handle_browse_item(run_seq, it); },
            [this, &link, run_seq, timeout_ms, cursor](Status pst, uint16_t total, uint16_t next) {
                handle_browse_done<DFn>(link, run_seq, timeout_ms, cursor, pst, total, next);
            });
        if (!ok(bst) && active && (run_seq == seq)) {
            clear_cache();
            finish_user<DFn>(bst);
        }
    }

    template <typename DFn> Status start_connect(LinkBase &link, uint32_t run_seq, uint32_t timeout_ms) noexcept {
        return link.connect_async(timeout_ms,
                                  [this, &link, run_seq, timeout_ms](Status hst, const LinkHelloInfo &info) {
                                      if (!active || (run_seq != seq)) { return; }
                                      if (!ok(hst)) {
                                          live_count = 0U;
                                          remote_hello = {};
                                          finish_user<DFn>(hst);
                                          return;
                                      }
                                      odx_link_hello_info_t c_info{};
                                      c_info.node_id = info.node_id;
                                      c_info.catalog_count = info.catalog_count;
                                      c_info.catalog_hash = info.catalog_hash;
                                      const bool cache_hit = has_cached && cached_catalog_matches(c_info);
                                      if (cache_hit) {
                                          live_count = cached_count;
                                          remote_hello = info;
                                          cache_hits++;
                                          finish_user<DFn>(Status::Ok);
                                          return;
                                      }
                                      clear_cache();
                                      remote_hello = info;
                                      overflow = false;
                                      start_browse_page<DFn>(link, run_seq, timeout_ms, 0U);
                                  });
    }

    template <typename Fn> Status start(LinkBase &link, uint32_t timeout_ms, Fn &&on_done) noexcept {
        using DFn = std::decay_t<Fn>;
        if (active || link.schema_busy()) { return Status::TxBusy; }
        active = true;
        overflow = false;
        const uint32_t run_seq = ++seq;
        const uint32_t gen = user_done_slot.emplace(std::forward<Fn>(on_done));
        Status st = start_connect<DFn>(link, run_seq, timeout_ms);
        if (!ok(st)) {
            active = false;
            user_done_slot.clear_if(gen);
        }
        return st;
    }

    bool cached_catalog_matches(const odx_link_hello_info_t &c_info) const noexcept {
        return (cached_count == c_info.catalog_count) &&
               odx_link_hello_matches_hash(&c_info, cached_node_id, cached_count, cached_hash);
    }
};

} /* namespace amp_shm_detail */
/** @endcond */

} /* namespace odx */

#endif /* ODX_AMP_SHM_DETAIL_HPP */
