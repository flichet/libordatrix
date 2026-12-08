/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_link.h
 * @brief High-level node/host link facade integrating parameters, periodic streams, logs, RPCs, and
 * catalog browsing.
 */
#ifndef ODX_LINK_H
#define ODX_LINK_H

#include "ordatrix/odx_link_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Populate `cfg` with safe default timeouts and identity (`boot_id != 0`). */
void odx_link_cfg_init(odx_link_cfg_t *cfg, uint16_t node_id, uint32_t boot_id);
/** @brief Initialize `link` from `cfg` in dual, datagram-only, pipe-only, or unified channel mode.
 */
odx_status_t odx_link_init(odx_link_t *link, const odx_link_cfg_t *cfg);
/** @brief ABI-verified link initializer rejecting compiled/header size mismatches with `ODX_ERR_INVALID_ARG`. */
odx_status_t odx_link_init_abi(odx_link_t *link, const odx_link_cfg_t *cfg, uint64_t abi_stamp);
/** @brief Initialize a static link bundle declared via `ODX_LINK_STATIC` in unified pipe or dual mode. */
odx_status_t odx_link_start_static(odx_link_t *link, const odx_link_static_buffers_t *bufs, uint16_t node_id,
                                   uint32_t boot_id, const odx_dgram_io_t *dgram_io, void *dgram_ctx,
                                   const odx_pipe_io_t *pipe_io, void *pipe_ctx, const odx_link_callbacks_t *callbacks,
                                   void *app_ctx);
/** @brief ABI-verified static bundle initializer checking caller @p abi_stamp against `ODX_ABI_STAMP`. */
odx_status_t odx_link_start_static_abi(odx_link_t *link, const odx_link_static_buffers_t *bufs, uint16_t node_id,
                                       uint32_t boot_id, const odx_dgram_io_t *dgram_io, void *dgram_ctx,
                                       const odx_pipe_io_t *pipe_io, void *pipe_ctx,
                                       const odx_link_callbacks_t *callbacks, void *app_ctx, uint64_t abi_stamp);
/** @brief Return current monotonic millisecond clock from bound transport `get_tick_ms` (or `last_now_ms`). */
uint32_t odx_link_now_ms(const odx_link_t *link);
#if !defined(ODX_NO_ABI_REDIRECT_) && !defined(ODX_DOXYGEN)
#define odx_link_init(link, cfg) odx_link_init_abi((link), (cfg), ODX_ABI_STAMP)
#endif
/** @brief Feed one received datagram frame into `link` at timestamp `rx_now_ms`. */
odx_status_t odx_link_feed_dgram(odx_link_t *link, const uint8_t *frame, uint16_t len, uint32_t rx_now_ms);
/** @brief Feed raw received pipe bytes into `link` for session and multiplexed frame decoding. */
odx_status_t odx_link_feed_bytes(odx_link_t *link, const uint8_t *data, size_t len);
/** @brief Inline alias for `odx_link_feed_bytes`. */
static inline odx_status_t odx_link_feed_pipe(odx_link_t *link, const uint8_t *data, size_t len) {
    return odx_link_feed_bytes(link, data, len);
}
/** @brief Advance periodic stream sampling, flushes, SBO/session timers, and pending RPC timeouts.
 */
odx_status_t odx_link_poll(odx_link_t *link, uint32_t now_ms);
/** @brief Update the advertised local datagram endpoint (`hello` capability value). */
void odx_link_set_local_dgram_ep(odx_link_t *link, uint16_t ep);
/** @brief Update `expected_node_id`, clearing stale peer latches when the pinned ID changes. */
void odx_link_set_expected_node_id(odx_link_t *link, uint16_t expected_node_id);
/** @brief Configure outbound multi-drop `dst_node_id` across both dgram and pipe (`0` =
 * unaddressed, `0xFFFF` = broadcast). */
void odx_link_set_dst_node_id(odx_link_t *link, uint16_t dst_node_id);
/** @brief Return current outbound `dst_node_id` (`0` = unaddressed). */
uint16_t odx_link_get_dst_node_id(const odx_link_t *link);
/** @brief Switch multi-drop active peer target (`dst_node_id` and `expected_node_id`) on a shared
 * bus link. */
void odx_link_select_peer(odx_link_t *link, uint16_t peer_node_id);

/** @brief Register or bind a parameter entry with optional min/max limits and access flags. */
odx_status_t odx_link_param_bind_val(odx_link_t *link, uint16_t id, const char *name, odx_val_type_t type,
                                     void *bound_ptr, bool has_limits, const odx_link_val_t *min_val,
                                     const odx_link_val_t *max_val, uint8_t flags);
/** @brief Bind a local TX variable for periodic sampling or RX variable for auto-updating. */
odx_status_t odx_link_stream_bind_val(odx_link_t *link, uint16_t id, const char *name, odx_val_type_t type,
                                      void *bound_ptr, uint32_t period_ms, bool rx_bind);
/** @brief Register a configurable (`ODX_RW`) or locked (`ODX_RO`) stream with `min_period_ms`. */
odx_status_t odx_link_stream_bind_ex(odx_link_t *link, uint16_t id, const char *name, uint32_t init_period_ms,
                                     uint32_t min_period_ms, uint8_t flags, odx_val_type_t type, void *bound_ptr);
/** @brief Register a remotely invocable command handler under `id` and `name`. */
odx_status_t odx_link_cmd_bind(odx_link_t *link, uint16_t id, const char *name, odx_cmd_fn_t fn, void *user_ctx,
                               uint8_t flags);

/** @brief Push a tagged scalar sample on stream `id` at timestamp `tick_ms`. */
odx_status_t odx_link_stream_val(odx_link_t *link, uint16_t id, const odx_link_val_t *val, uint32_t tick_ms);
/** @brief Push a tagged scalar sample on stream `id` with explicit `odx_qos_t` routing. */
odx_status_t odx_link_stream_val_qos(odx_link_t *link, uint16_t id, const odx_link_val_t *val, uint32_t tick_ms,
                                     odx_qos_t qos);
/** @brief Flush any buffered batched telemetry samples on `link`. */
odx_status_t odx_link_stream_flush(odx_link_t *link);
/** @brief Emit a bounded diagnostic log frame using the last poll clock tick. */
odx_status_t odx_link_log_n(odx_link_t *link, odx_log_level_t level, const char *msg, size_t len);
/** @brief Emit a bounded diagnostic log frame stamped with `tick_ms`. */
odx_status_t odx_link_log_at_n(odx_link_t *link, odx_log_level_t level, uint32_t tick_ms, const char *msg, size_t len);
/** @brief Emit a bounded diagnostic log frame stamped with `tick_ms` and explicit `odx_qos_t` routing. */
odx_status_t odx_link_log_at_n_qos(odx_link_t *link, odx_log_level_t level, uint32_t tick_ms, const char *msg,
                                   size_t len, odx_qos_t qos);
/** @brief Emit a bounded diagnostic log frame using the last poll clock tick and explicit `odx_qos_t`. */
odx_status_t odx_link_log_n_qos(odx_link_t *link, odx_log_level_t level, const char *msg, size_t len, odx_qos_t qos);
/** @brief Derive deterministic non-zero 15-bit catalog ID (`[1..0x7FFF]`) from `name` (`0` if invalid). */
uint16_t odx_link_name_id(const char *name);
/** @brief Emit a NUL-terminated log string using the last poll clock tick. */
odx_status_t odx_link_log(odx_link_t *link, odx_log_level_t level, const char *msg);
/** @brief Emit a NUL-terminated log string stamped with `tick_ms`. */
odx_status_t odx_link_log_at(odx_link_t *link, odx_log_level_t level, uint32_t tick_ms, const char *msg);

/** @brief Start an asynchronous remote parameter write (direct or SBO). */
odx_status_t odx_link_param_set_val(odx_link_t *link, uint16_t id, const odx_link_val_t *val, bool use_sbo,
                                    uint32_t timeout_ms, odx_cmd_done_fn_t done_cb, void *user_ctx);
/** @brief Start an asynchronous remote parameter read via schema manifest query. */
odx_status_t odx_link_param_get_async(odx_link_t *link, uint16_t id, uint32_t timeout_ms, odx_link_param_get_fn_t cb,
                                      void *user_ctx);
/** @brief Execute a remote command `id` with signed 64-bit argument `arg`. */
odx_status_t odx_link_cmd_send(odx_link_t *link, uint16_t id, int64_t arg, bool use_sbo, uint32_t timeout_ms,
                               odx_cmd_done_fn_t done_cb, void *user_ctx);
/** @brief Advertise our local datagram endpoint ID (`dgram_ep`) to the remote peer. */
odx_status_t odx_link_send_hello_ep(odx_link_t *link, uint16_t dgram_ep, uint32_t timeout_ms, odx_cmd_done_fn_t done_cb,
                                    void *user_ctx);
/** @brief Query remote peer identity, advertised datagram endpoint, and catalog entry count. */
odx_status_t odx_link_hello_req_async(odx_link_t *link, uint32_t timeout_ms, odx_link_hello_fn_t cb, void *user_ctx);
/** @brief Perform HELLO handshake and automatically negotiate `min(mtu_A, mtu_B)` and CRC profile.
 */
odx_status_t odx_link_connect_async(odx_link_t *link, uint32_t timeout_ms, odx_link_hello_fn_t cb, void *user_ctx);
/** @brief Request a page of remote catalog entries starting at index `cursor`. */
odx_status_t odx_link_browse_async(odx_link_t *link, uint16_t cursor, uint32_t timeout_ms,
                                   odx_link_browse_item_fn_t on_item, odx_link_browse_done_fn_t on_done,
                                   void *user_ctx);
/** @brief Cancel any active `param_get`, `hello`, or `browse` request and invoke its done callback
 * with `status`. */
void odx_link_cancel_pending_schema(odx_link_t *link, odx_status_t status);

/** @brief Retrieve the latest received tagged scalar sample for stream `id`. */
odx_status_t odx_link_stream_last_val(const odx_link_t *link, uint16_t id, odx_link_val_t *out_val,
                                      uint32_t *out_tick_ms);
/** @brief Retrieve and convert the latest received stream sample to `target_type`. */
odx_status_t odx_link_stream_last_as(const odx_link_t *link, uint16_t id, uint8_t target_type, void *out_val,
                                     uint32_t out_size, uint32_t *out_tick_ms);
/** @brief Convert tagged scalar `src` to `target_type` with range and finiteness checks. */
odx_status_t odx_link_val_convert(const odx_link_val_t *src, uint8_t target_type, odx_link_val_t *dst);
/** @brief Find a local catalog entry by `(id, kind)`, or NULL if absent. */
const odx_link_entry_t *odx_link_find_entry(const odx_link_t *link, uint16_t id, uint8_t kind);
/** @brief Assign `unit_code` and `si_prefix` to local catalog entry `(id, kind)`. */
odx_status_t odx_link_set_kind_unit(odx_link_t *link, uint16_t id, odx_link_kind_t kind, uint16_t unit_code,
                                    int8_t si_prefix);
/** @brief Assign `unit_code` and `si_prefix` to published local catalog entry `id`. */
odx_status_t odx_link_set_unit(odx_link_t *link, uint16_t id, uint16_t unit_code, int8_t si_prefix);
/** @brief Compute deterministic non-zero 64-bit FNV-1a catalog schema hash (`0` if `link == NULL`).
 */
uint64_t odx_link_catalog_hash(const odx_link_t *link);
/** @brief Return true when `info` carries a matching non-zero cached catalog schema hash. */
bool odx_link_hello_matches_hash(const odx_link_hello_info_t *info, uint16_t cached_node_id, uint16_t cached_count,
                                 uint64_t cached_hash);
/** @brief Attach an `ODX_ENUM` descriptor and native `bound_size` (`0`/`1`/`2`/`4`/`8`) to local entry `(id, kind)`. */
odx_status_t odx_link_set_enum(odx_link_t *link, uint16_t id, odx_link_kind_t kind, const odx_enum_desc_t *desc,
                               uint8_t bound_size);
/** @brief Set native `bound_size` (`0`/`1`/`2`/`4`/`8`) on inbound `RX_BIND` stream `id`. */
odx_status_t odx_link_set_rx_bound_size(odx_link_t *link, uint16_t id, uint8_t bound_size);
/** @brief Asynchronously query remote enum schema `0xFE00 | enum_id` (`enum_id` in `1..255`). */
odx_status_t odx_link_enum_get_async(odx_link_t *link, uint16_t enum_id, uint32_t timeout_ms,
                                     odx_link_enum_item_fn_t on_item, odx_link_enum_done_fn_t on_done, void *user_ctx);
/** @brief Read typed scalar value from catalog entry storage, bound pointer, or atomic hook. */
odx_status_t odx_link_entry_read_val(const odx_link_entry_t *e, odx_link_val_t *out);
/** @brief Write typed scalar value to catalog entry storage, bound pointer, or atomic hook. */
odx_status_t odx_link_entry_write_val(odx_link_entry_t *e, const odx_link_val_t *val);
/** @brief Validate `val` against entry `bound_size`, `enum_desc`, and `[min_val, max_val]` limits. */
odx_status_t odx_link_entry_check_limits(const odx_link_entry_t *e, const odx_link_val_t *val);

/// @brief Generate typed C11 inline wrappers for parameter bind/reg/set and stream bind/push/read.
#define ODX_LINK_DEF_PARAM_INT(sfx, ctype, enum_v, uf)                                                                 \
    /** @cond INTERNAL */                                                                                              \
    typedef ctype odx_link_arg_##sfx##_t;                                                                              \
    /** @endcond */                                                                                                    \
    /** @brief Bind typed parameter with min/max range validation on `link`. */                                        \
    static inline odx_status_t odx_link_param_bind_##sfx(odx_link_t *link, uint16_t id, const char *name,              \
                                                         odx_link_arg_##sfx##_t *ptr, odx_link_arg_##sfx##_t min_v,    \
                                                         odx_link_arg_##sfx##_t max_v, uint8_t flags) {                \
        odx_link_val_t lo;                                                                                             \
        lo.type = ODX_CAST_(uint8_t, enum_v);                                                                          \
        lo.v.uf = (min_v);                                                                                             \
        odx_link_val_t hi;                                                                                             \
        hi.type = ODX_CAST_(uint8_t, enum_v);                                                                          \
        hi.v.uf = (max_v);                                                                                             \
        return odx_link_param_bind_val(link, id, name, (enum_v), ptr, true, &lo, &hi, flags);                          \
    }                                                                                                                  \
    /** @brief Register typed parameter without range bounds on `link`. */                                             \
    static inline odx_status_t odx_link_param_reg_##sfx(odx_link_t *link, uint16_t id, const char *name,               \
                                                        odx_link_arg_##sfx##_t *ptr, uint8_t flags) {                  \
        return odx_link_param_bind_val(link, id, name, (enum_v), ptr, false, NULL, NULL, flags);                       \
    }                                                                                                                  \
    /** @brief Bind outbound telemetry stream with fixed publish period `period_ms`. */                                \
    static inline odx_status_t odx_link_stream_bind_##sfx(odx_link_t *link, uint16_t id, const char *name,             \
                                                          odx_link_arg_##sfx##_t *ptr, uint32_t period_ms) {           \
        return odx_link_stream_bind_val(link, id, name, (enum_v), ptr, period_ms, false);                              \
    }                                                                                                                  \
    /** @brief Bind outbound/RW telemetry stream with min-period and access flags. */                                  \
    static inline odx_status_t odx_link_stream_bind_ex_##sfx(odx_link_t *link, uint16_t id, const char *name,          \
                                                             odx_link_arg_##sfx##_t *ptr, uint32_t init_period_ms,     \
                                                             uint32_t min_period_ms, uint8_t flags) {                  \
        return odx_link_stream_bind_ex(link, id, name, init_period_ms, min_period_ms, flags, (enum_v), ptr);           \
    }                                                                                                                  \
    /** @brief Bind inbound telemetry stream RX sink pointer on `link`. */                                             \
    static inline odx_status_t odx_link_stream_bind_rx_##sfx(odx_link_t *link, uint16_t id, const char *name,          \
                                                             odx_link_arg_##sfx##_t *ptr) {                            \
        return odx_link_stream_bind_val(link, id, name, (enum_v), ptr, 0U, true);                                      \
    }                                                                                                                  \
    /** @brief Push one typed telemetry stream sample onto the best-effort datagram queue. */                          \
    static inline odx_status_t odx_link_stream_##sfx(odx_link_t *link, uint16_t id, odx_link_arg_##sfx##_t val,        \
                                                     uint32_t tick_ms) {                                               \
        odx_link_val_t v;                                                                                              \
        v.type = ODX_CAST_(uint8_t, enum_v);                                                                           \
        v.v.uf = (val);                                                                                                \
        return odx_link_stream_val(link, id, &v, tick_ms);                                                             \
    }                                                                                                                  \
    /** @brief Write remote peer typed parameter (optionally using SBO two-phase safety). */                           \
    static inline odx_status_t odx_link_param_set_##sfx(odx_link_t *link, uint16_t id, odx_link_arg_##sfx##_t val,     \
                                                        bool use_sbo, uint32_t timeout_ms, odx_cmd_done_fn_t done_cb,  \
                                                        void *user_ctx) {                                              \
        odx_link_val_t v;                                                                                              \
        v.type = ODX_CAST_(uint8_t, enum_v);                                                                           \
        v.v.uf = (val);                                                                                                \
        return odx_link_param_set_val(link, id, &v, use_sbo, timeout_ms, done_cb, user_ctx);                           \
    }                                                                                                                  \
    /** @brief Read latest cached inbound sample for stream `id` with strict type verification. */                     \
    static inline odx_status_t odx_link_stream_last_##sfx(const odx_link_t *link, uint16_t id,                         \
                                                          odx_link_arg_##sfx##_t *out_val, uint32_t *out_tick_ms) {    \
        return odx_link_stream_last_as(link, id, ODX_CAST_(uint8_t, enum_v), out_val,                                  \
                                       ODX_CAST_(uint32_t, sizeof(odx_link_arg_##sfx##_t)), out_tick_ms);              \
    }

ODX_LINK_DEF_PARAM_INT(bool, bool, ODX_VAL_BOOL, b)
ODX_LINK_DEF_PARAM_INT(i32, int32_t, ODX_VAL_I32, i32)
ODX_LINK_DEF_PARAM_INT(u32, uint32_t, ODX_VAL_U32, u32)
ODX_LINK_DEF_PARAM_INT(i64, int64_t, ODX_VAL_I64, i64)
ODX_LINK_DEF_PARAM_INT(u64, uint64_t, ODX_VAL_U64, u64)
ODX_LINK_DEF_PARAM_INT(f32, float, ODX_VAL_F32, f32)
ODX_LINK_DEF_PARAM_INT(f64, double, ODX_VAL_F64, f64)
#undef ODX_LINK_DEF_PARAM_INT

#ifdef __cplusplus
}
#endif

#include "ordatrix/odx_link_opts.h"

#endif /* ODX_LINK_H */
