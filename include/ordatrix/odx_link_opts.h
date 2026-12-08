/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_link_opts.h
 * @brief Single-call declarative registration structs and name-based C11 helpers for `odx_link_t`.
 */
#ifndef ODX_LINK_OPTS_H
#define ODX_LINK_OPTS_H

#include "ordatrix/odx_link.h"
#ifdef __cplusplus
#include <type_traits>
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Bitmask policy flags shared by flat C11 (`ODX_MODE_*`) and C++20 (`odx::ModeFlags`) APIs. */
typedef uint16_t odx_mode_flags_t;

#define ODX_MODE_FAST ODX_CAST_(odx_mode_flags_t, 0x0000U) /**< Best-effort / default fast policy. */
#define ODX_MODE_RELIABLE                                                                                              \
    ODX_CAST_(odx_mode_flags_t, 0x8001U) /**< Route stream over reliable channel (`EVENT_PUSH`). */
#define ODX_MODE_READ_WRITE                                                                                            \
    ODX_CAST_(odx_mode_flags_t, 0x8002U) /**< Publish parameter/entry as remotely writable (`ODX_RW`). */
#define ODX_MODE_READ_ONLY                                                                                             \
    ODX_CAST_(odx_mode_flags_t, 0x8004U) /**< Publish parameter/stream period as read-only (`ODX_RO`). */
#define ODX_MODE_DOUBLE_CONFIRM                                                                                        \
    ODX_CAST_(odx_mode_flags_t, 0x8008U)     /**< Enforce two-phase `Select-Before-Operate` safety (`ODX_LINK_SBO`). */
#define ODX_MODE_SBO ODX_MODE_DOUBLE_CONFIRM /**< Concise alias for `ODX_MODE_DOUBLE_CONFIRM`. */
#define ODX_MODE_WRITABLE_RATE                                                                                         \
    ODX_CAST_(odx_mode_flags_t, 0x8010U) /**< Allow remote stream publish-rate updates (`ODX_RW`). */
#define ODX_MODE_CRITICAL                                                                                              \
    ODX_CAST_(odx_mode_flags_t, 0x8020U) /**< Exempt stream from adaptive throttling (`ODX_LINK_CRITICAL`). */

/** @brief Declarative configuration options for `odx_link_param_add`. */
typedef struct {
    uint16_t id;                     /**< Explicit catalog ID (`0` derives deterministic ID from `name`). */
    uint8_t flags;                   /**< Access/SBO/limit flags (`0` defaults to `ODX_RW` unless `read_only`). */
    bool read_only;                  /**< True for read-only parameter (`ODX_RO`). */
    bool sbo;                        /**< True to require two-phase `Select-Before-Operate` writes. */
    bool double_confirm;             /**< Alias for `sbo` (`opts->sbo || opts->double_confirm`). */
    bool has_limits;                 /**< True to enforce inclusive `[min_val, max_val]` validation. */
    odx_link_val_t min_val;          /**< Lower bound applied when `has_limits == true`. */
    odx_link_val_t max_val;          /**< Upper bound applied when `has_limits == true`. */
    uint16_t unit_code;              /**< Optional engineering unit code (`ODX_UNIT_*`, `0` = none). */
    int8_t si_prefix;                /**< Optional decimal SI prefix exponent (`ODX_SI_*`, `0` = none). */
    const odx_enum_desc_t *enum_def; /**< Optional `ODX_ENUM` descriptor (`NULL` if non-enum). */
    uint8_t bound_size;              /**< Native scalar byte width (`0` = default width, else `1`/`2`/`4`/`8`). */
} odx_param_opts_t;

/** @brief Declarative configuration options for `odx_link_stream_add`. */
typedef struct {
    uint16_t id;            /**< Explicit catalog ID (`0` derives deterministic ID from `name`). */
    uint32_t period_ms;     /**< Periodic publish interval in ms (`0` = manual push only). */
    uint32_t min_period_ms; /**< Minimum remote-configurable period (`0` = locks to `period_ms`). */
    uint8_t flags;          /**< Stream flags (`ODX_RO`, `ODX_RW`, `ODX_LINK_CRITICAL`, `ODX_LINK_RELIABLE`). */
    odx_qos_t qos;          /**< QoS policy (`ODX_QOS_BEST_EFFORT` or `ODX_QOS_RELIABLE`). */
    double deadband;        /**< Send-on-Delta threshold (`0.0` disables deadband gating). */
    uint32_t heartbeat_ms;  /**< Max silence interval (ms) before forced Send-on-Delta heartbeat. */
    uint16_t unit_code;     /**< Optional engineering unit code (`ODX_UNIT_*`, `0` = none). */
    int8_t si_prefix;       /**< Optional decimal SI prefix exponent (`ODX_SI_*`, `0` = none). */
    const odx_enum_desc_t *enum_def; /**< Optional `ODX_ENUM` descriptor (`NULL` if non-enum). */
    uint8_t bound_size;              /**< Native scalar byte width (`0` = default width, else `1`/`2`/`4`/`8`). */
} odx_stream_opts_t;

/** @brief Declarative configuration options for `odx_link_cmd_add`. */
typedef struct {
    uint16_t id;         /**< Explicit catalog ID (`0` derives deterministic ID from `name`). */
    uint8_t flags;       /**< Optional access flags (`ODX_LINK_SBO`). */
    bool sbo;            /**< True to require two-phase `Select-Before-Operate` execution. */
    bool double_confirm; /**< Alias for `sbo` (`opts->sbo || opts->double_confirm`). */
} odx_cmd_opts_t;

/** @brief Single-call declarative parameter registration with optional limits, SBO, and SI unit. */
odx_status_t odx_link_param_add(odx_link_t *link, const char *name, odx_val_type_t type, void *bound_ptr,
                                const odx_param_opts_t *opts);
/** @brief Single-call declarative TX stream registration with QoS, deadband, and SI unit. */
odx_status_t odx_link_stream_add(odx_link_t *link, const char *name, odx_val_type_t type, void *bound_ptr,
                                 const odx_stream_opts_t *opts);
/** @brief Single-call declarative RX stream sink registration (`explicit_id == 0` derives from `name`). */
odx_status_t odx_link_stream_rx_add(odx_link_t *link, const char *name, odx_val_type_t type, void *bound_ptr,
                                    uint16_t explicit_id);
/** @brief Single-call declarative RX stream sink registration with native `bound_size` (`0`/`1`/`2`/`4`/`8`). */
odx_status_t odx_link_stream_rx_add_sized(odx_link_t *link, const char *name, odx_val_type_t type, void *bound_ptr,
                                          uint16_t explicit_id, uint8_t bound_size);
/** @brief Single-call declarative command handler registration (`opts == NULL` uses auto-ID). */
odx_status_t odx_link_cmd_add(odx_link_t *link, const char *name, odx_cmd_fn_t fn, void *user_ctx,
                              const odx_cmd_opts_t *opts);

/** @brief Asynchronous remote parameter write by symbolic `name`. */
odx_status_t odx_link_param_set_name(odx_link_t *link, const char *name, const odx_link_val_t *val, bool use_sbo,
                                     uint32_t timeout_ms, odx_cmd_done_fn_t done_cb, void *user_ctx);
/** @brief Asynchronous remote parameter write by symbolic `name` (`sbo_mode`: `<0` auto-SBO, `0` direct, `>0` SBO). */
odx_status_t odx_link_param_set_name_sbo(odx_link_t *link, const char *name, const odx_link_val_t *val, int8_t sbo_mode,
                                         uint32_t timeout_ms, odx_cmd_done_fn_t done_cb, void *user_ctx);
/** @brief Asynchronous remote parameter read by symbolic `name`. */
odx_status_t odx_link_param_get_name(odx_link_t *link, const char *name, uint32_t timeout_ms,
                                     odx_link_param_get_fn_t cb, void *user_ctx);
/** @brief Execute remote command by symbolic `name` with optional SBO confirmation. */
odx_status_t odx_link_cmd_send_name(odx_link_t *link, const char *name, int64_t arg, bool use_sbo, uint32_t timeout_ms,
                                    odx_cmd_done_fn_t done_cb, void *user_ctx);
/** @brief Execute remote command by symbolic `name` (`sbo_mode`: `<0` auto-SBO, `0` direct, `>0` SBO). */
odx_status_t odx_link_cmd_send_name_sbo(odx_link_t *link, const char *name, int64_t arg, int8_t sbo_mode,
                                        uint32_t timeout_ms, odx_cmd_done_fn_t done_cb, void *user_ctx);
/** @brief Push a tagged scalar sample on stream `name` with explicit `odx_qos_t` routing. */
odx_status_t odx_link_stream_push_name(odx_link_t *link, const char *name, const odx_link_val_t *val, uint32_t tick_ms,
                                       odx_qos_t qos);
/** @brief Push sample on stream `name` inheriting registered QoS and reading clock from `odx_link_now_ms`. */
odx_status_t odx_link_push_auto_name(odx_link_t *link, const char *name, const odx_link_val_t *val);
/** @brief Read latest cached inbound stream sample matching symbolic `name`. */
odx_status_t odx_link_stream_last_name(const odx_link_t *link, const char *name, odx_link_val_t *out_val,
                                       uint32_t *out_tick_ms);

/** @brief Register parameter under `name` using `odx_mode_flags_t` and optional native `bound_size`. */
odx_status_t odx_link_param_flat(odx_link_t *link, const char *name, odx_val_type_t type, void *bound_ptr,
                                 uint8_t bound_size, odx_mode_flags_t flags);
/** @brief Register range-bounded parameter under `name` using `odx_mode_flags_t` and optional native `bound_size`. */
odx_status_t odx_link_param_range_val(odx_link_t *link, const char *name, odx_val_type_t type, void *bound_ptr,
                                      uint8_t bound_size, const odx_link_val_t *min_v, const odx_link_val_t *max_v,
                                      odx_mode_flags_t flags);
/** @brief Register enumerated parameter under `name` using `odx_mode_flags_t` and `ODX_ENUM` descriptor. */
odx_status_t odx_link_param_enum_flat(odx_link_t *link, const char *name, odx_val_type_t type, void *bound_ptr,
                                      const odx_enum_desc_t *desc, uint8_t bound_size, odx_mode_flags_t flags);
/** @brief Register outbound telemetry stream under `name` using `period_ms` and `odx_mode_flags_t`. */
odx_status_t odx_link_stream_flat(odx_link_t *link, const char *name, odx_val_type_t type, void *bound_ptr,
                                  uint8_t bound_size, uint32_t period_ms, odx_mode_flags_t flags);
/** @brief Register enumerated outbound telemetry stream under `name` using `odx_mode_flags_t`. */
odx_status_t odx_link_stream_enum_flat(odx_link_t *link, const char *name, odx_val_type_t type, void *bound_ptr,
                                       const odx_enum_desc_t *desc, uint8_t bound_size, uint32_t period_ms,
                                       odx_mode_flags_t flags);
/** @brief Flat command handler registration under `name` using `odx_mode_flags_t`. */
odx_status_t odx_cmd(odx_link_t *link, const char *name, odx_cmd_fn_t fn, void *user_ctx, odx_mode_flags_t flags);
/** @brief Flat static byte buffer registration under `name` with auto-assigned ID. */
odx_status_t odx_buf(odx_link_t *link, const char *name, uint8_t *rx_buf, size_t rx_cap, odx_mode_flags_t flags,
                     odx_buf_ready_fn_t on_ready, void *user_ctx);
/** @brief Flat streaming zero-RAM BLOB sink registration under `name` with auto-assigned ID. */
odx_status_t odx_blob(odx_link_t *link, const char *name, odx_mode_flags_t flags, odx_blob_chunk_fn_t on_chunk,
                      odx_blob_commit_fn_t on_commit, odx_blob_abort_fn_t on_abort, void *user_ctx);
/** @brief Transmit arbitrary-length buffer/BLOB to remote symbolic target `name` at `ODX_QOS_BULK`. */
odx_status_t odx_send(odx_link_t *link, const char *name, const uint8_t *data, uint32_t len, odx_cmd_done_fn_t on_done,
                      void *user_ctx);
/** @brief Stream arbitrary-length buffer/BLOB to remote symbolic target `name` via pull reader. */
odx_status_t odx_send_reader(odx_link_t *link, const char *name, uint32_t total_len, odx_buf_reader_fn_t reader,
                             void *reader_ctx, odx_cmd_done_fn_t on_done, void *user_ctx);
/** @brief Assign `unit_code` and `si_prefix` to local published entry matching symbolic `name`. */
odx_status_t odx_set_unit_name(odx_link_t *link, const char *name, uint16_t unit_code, int8_t si_prefix);

/** @cond INTERNAL */
#define ODX_FLAT_SCALAR_HELPERS_(sfx, ctype, vtype, bsz)                                                               \
    static inline odx_status_t odx_link_param_mode_##sfx(odx_link_t *link, const char *name, ctype *ptr,               \
                                                         odx_mode_flags_t flags) {                                     \
        return odx_link_param_flat(link, name, (vtype), ptr, (bsz), flags);                                            \
    }                                                                                                                  \
    static inline odx_status_t odx_link_stream_mode_##sfx(odx_link_t *link, const char *name, ctype *ptr,              \
                                                          uint32_t period_ms, odx_mode_flags_t flags) {                \
        return odx_link_stream_flat(link, name, (vtype), ptr, (bsz), period_ms, flags);                                \
    }                                                                                                                  \
    static inline odx_status_t odx_link_stream_rx_mode_##sfx(odx_link_t *link, const char *name, ctype *ptr) {         \
        return odx_link_stream_rx_add_sized(link, name, (vtype), ptr, 0U, (bsz));                                      \
    }

ODX_FLAT_SCALAR_HELPERS_(bool, bool, ODX_VAL_BOOL, 0U)
ODX_FLAT_SCALAR_HELPERS_(i8, int8_t, ODX_VAL_I32, 1U)
ODX_FLAT_SCALAR_HELPERS_(u8, uint8_t, ODX_VAL_U32, 1U)
ODX_FLAT_SCALAR_HELPERS_(i16, int16_t, ODX_VAL_I32, 2U)
ODX_FLAT_SCALAR_HELPERS_(u16, uint16_t, ODX_VAL_U32, 2U)
ODX_FLAT_SCALAR_HELPERS_(i32, int32_t, ODX_VAL_I32, 0U)
ODX_FLAT_SCALAR_HELPERS_(u32, uint32_t, ODX_VAL_U32, 0U)
ODX_FLAT_SCALAR_HELPERS_(i64, int64_t, ODX_VAL_I64, 0U)
ODX_FLAT_SCALAR_HELPERS_(u64, uint64_t, ODX_VAL_U64, 0U)
ODX_FLAT_SCALAR_HELPERS_(f32, float, ODX_VAL_F32, 0U)
ODX_FLAT_SCALAR_HELPERS_(f64, double, ODX_VAL_F64, 0U)
#undef ODX_FLAT_SCALAR_HELPERS_

#define ODX_FLAT_RANGE_HELPER_(sfx, ctype, vtype, bsz, uf)                                                             \
    static inline odx_status_t odx_link_param_range_##sfx(odx_link_t *link, const char *name, ctype *ptr, ctype min_v, \
                                                          ctype max_v, odx_mode_flags_t flags) {                       \
        odx_link_val_t lo, hi;                                                                                         \
        lo.type = ODX_CAST_(uint8_t, vtype);                                                                           \
        lo.v.uf = min_v;                                                                                               \
        hi.type = ODX_CAST_(uint8_t, vtype);                                                                           \
        hi.v.uf = max_v;                                                                                               \
        return odx_link_param_range_val(link, name, (vtype), ptr, (bsz), &lo, &hi, flags);                             \
    }                                                                                                                  \
    static inline odx_status_t odx_link_push_val_##sfx(odx_link_t *link, const char *name, ctype val) {                \
        odx_link_val_t v;                                                                                              \
        v.type = ODX_CAST_(uint8_t, vtype);                                                                            \
        v.v.uf = val;                                                                                                  \
        return odx_link_push_auto_name(link, name, &v);                                                                \
    }                                                                                                                  \
    static inline odx_status_t odx_link_set_val_##sfx(odx_link_t *link, const char *name, ctype val,                   \
                                                      odx_cmd_done_fn_t cb, void *ctx) {                               \
        odx_link_val_t v;                                                                                              \
        v.type = ODX_CAST_(uint8_t, vtype);                                                                            \
        v.v.uf = val;                                                                                                  \
        return odx_link_param_set_name_sbo(link, name, &v, -1, 0U, cb, ctx);                                           \
    }

ODX_FLAT_RANGE_HELPER_(bool, bool, ODX_VAL_BOOL, 0U, b)
static inline int32_t odx_flat_i8_to_i32_(int8_t v) {
    uint8_t u = ODX_CAST_(uint8_t, v);
    return ODX_CAST_(int32_t, u & 0x7FU) - (ODX_CAST_(int32_t, u >> 7U) * 128);
}
static inline odx_status_t odx_link_param_range_i8(odx_link_t *link, const char *name, int8_t *ptr, int8_t min_v,
                                                   int8_t max_v, odx_mode_flags_t flags) {
    odx_link_val_t lo, hi;
    lo.type = ODX_CAST_(uint8_t, ODX_VAL_I32);
    lo.v.i32 = odx_flat_i8_to_i32_(min_v);
    hi.type = ODX_CAST_(uint8_t, ODX_VAL_I32);
    hi.v.i32 = odx_flat_i8_to_i32_(max_v);
    return odx_link_param_range_val(link, name, ODX_VAL_I32, ptr, 1U, &lo, &hi, flags);
}
static inline odx_status_t odx_link_push_val_i8(odx_link_t *link, const char *name, int8_t val) {
    odx_link_val_t v;
    v.type = ODX_CAST_(uint8_t, ODX_VAL_I32);
    v.v.i32 = odx_flat_i8_to_i32_(val);
    return odx_link_push_auto_name(link, name, &v);
}
static inline odx_status_t odx_link_set_val_i8(odx_link_t *link, const char *name, int8_t val, odx_cmd_done_fn_t cb,
                                               void *ctx) {
    odx_link_val_t v;
    v.type = ODX_CAST_(uint8_t, ODX_VAL_I32);
    v.v.i32 = odx_flat_i8_to_i32_(val);
    return odx_link_param_set_name_sbo(link, name, &v, -1, 0U, cb, ctx);
}
static inline odx_status_t odx_link_push_enum_i64_(odx_link_t *link, const char *name, int64_t val) {
    odx_link_val_t v;
    v.type = ODX_CAST_(uint8_t, ODX_VAL_I64);
    v.v.i64 = val;
    return odx_link_push_auto_name(link, name, &v);
}
static inline odx_status_t odx_link_set_enum_i64_(odx_link_t *link, const char *name, int64_t val, odx_cmd_done_fn_t cb,
                                                  void *ctx) {
    odx_link_val_t v;
    v.type = ODX_CAST_(uint8_t, ODX_VAL_I64);
    v.v.i64 = val;
    return odx_link_param_set_name_sbo(link, name, &v, -1, 0U, cb, ctx);
}
ODX_FLAT_RANGE_HELPER_(u8, uint8_t, ODX_VAL_U32, 1U, u32)
ODX_FLAT_RANGE_HELPER_(i16, int16_t, ODX_VAL_I32, 2U, i32)
ODX_FLAT_RANGE_HELPER_(u16, uint16_t, ODX_VAL_U32, 2U, u32)
ODX_FLAT_RANGE_HELPER_(i32, int32_t, ODX_VAL_I32, 0U, i32)
ODX_FLAT_RANGE_HELPER_(u32, uint32_t, ODX_VAL_U32, 0U, u32)
ODX_FLAT_RANGE_HELPER_(i64, int64_t, ODX_VAL_I64, 0U, i64)
ODX_FLAT_RANGE_HELPER_(u64, uint64_t, ODX_VAL_U64, 0U, u64)
ODX_FLAT_RANGE_HELPER_(f32, float, ODX_VAL_F32, 0U, f32)
ODX_FLAT_RANGE_HELPER_(f64, double, ODX_VAL_F64, 0U, f64)
#undef ODX_FLAT_RANGE_HELPER_

#ifndef __cplusplus
#define ODX_ENUM_VAL_TYPE_(E)                                                                                          \
    ((ODX_CAST_(E, -1) > ODX_CAST_(E, 0)) ? ((sizeof(E) <= 4U) ? ODX_VAL_U32 : ODX_VAL_U64)                            \
                                          : ((sizeof(E) <= 4U) ? ODX_VAL_I32 : ODX_VAL_I64))
#else
}
extern "C++" {
template <typename E> constexpr odx_val_type_t odx_cpp_enum_val_type() noexcept {
    using U = std::underlying_type_t<E>;
    if constexpr (std::is_signed_v<U>) {
        return (sizeof(E) <= 4U) ? ODX_VAL_I32 : ODX_VAL_I64;
    } else {
        return (sizeof(E) <= 4U) ? ODX_VAL_U32 : ODX_VAL_U64;
    }
}
}
extern "C" {
#define ODX_ENUM_VAL_TYPE_(E) odx_cpp_enum_val_type<E>()
#endif
/** @endcond */

#if !defined(__cplusplus) || defined(ODX_DOXYGEN)
/** @brief Flat C11 parameter registration inferring scalar type from `*(ptr)`. */
#define odx_param(link, ptr, name, flags)                                                                              \
    _Generic(*(ptr),                                                                                                   \
        bool: odx_link_param_mode_bool,                                                                                \
        int8_t: odx_link_param_mode_i8,                                                                                \
        uint8_t: odx_link_param_mode_u8,                                                                               \
        int16_t: odx_link_param_mode_i16,                                                                              \
        uint16_t: odx_link_param_mode_u16,                                                                             \
        int32_t: odx_link_param_mode_i32,                                                                              \
        uint32_t: odx_link_param_mode_u32,                                                                             \
        int64_t: odx_link_param_mode_i64,                                                                              \
        uint64_t: odx_link_param_mode_u64,                                                                             \
        float: odx_link_param_mode_f32,                                                                                \
        double: odx_link_param_mode_f64)((link), (name), (ptr), (flags))

/** @brief Flat C11 range-bounded parameter registration inferring scalar type from `*(ptr)`. */
#define odx_param_range(link, ptr, name, min_v, max_v, flags)                                                          \
    _Generic(*(ptr),                                                                                                   \
        bool: odx_link_param_range_bool,                                                                               \
        int8_t: odx_link_param_range_i8,                                                                               \
        uint8_t: odx_link_param_range_u8,                                                                              \
        int16_t: odx_link_param_range_i16,                                                                             \
        uint16_t: odx_link_param_range_u16,                                                                            \
        int32_t: odx_link_param_range_i32,                                                                             \
        uint32_t: odx_link_param_range_u32,                                                                            \
        int64_t: odx_link_param_range_i64,                                                                             \
        uint64_t: odx_link_param_range_u64,                                                                            \
        float: odx_link_param_range_f32,                                                                               \
        double: odx_link_param_range_f64)((link), (name), (ptr), (min_v), (max_v), (flags))

/** @brief Flat C11 outbound telemetry stream registration inferring scalar type from `*(ptr)`. */
#define odx_stream(link, ptr, name, period_ms, flags)                                                                  \
    _Generic(*(ptr),                                                                                                   \
        bool: odx_link_stream_mode_bool,                                                                               \
        int8_t: odx_link_stream_mode_i8,                                                                               \
        uint8_t: odx_link_stream_mode_u8,                                                                              \
        int16_t: odx_link_stream_mode_i16,                                                                             \
        uint16_t: odx_link_stream_mode_u16,                                                                            \
        int32_t: odx_link_stream_mode_i32,                                                                             \
        uint32_t: odx_link_stream_mode_u32,                                                                            \
        int64_t: odx_link_stream_mode_i64,                                                                             \
        uint64_t: odx_link_stream_mode_u64,                                                                            \
        float: odx_link_stream_mode_f32,                                                                               \
        double: odx_link_stream_mode_f64)((link), (name), (ptr), (period_ms), (flags))

/** @brief Flat C11 inbound stream RX sink binding inferring scalar type from `*(ptr)`. */
#define odx_stream_rx(link, ptr, name)                                                                                 \
    _Generic(*(ptr),                                                                                                   \
        bool: odx_link_stream_rx_mode_bool,                                                                            \
        int8_t: odx_link_stream_rx_mode_i8,                                                                            \
        uint8_t: odx_link_stream_rx_mode_u8,                                                                           \
        int16_t: odx_link_stream_rx_mode_i16,                                                                          \
        uint16_t: odx_link_stream_rx_mode_u16,                                                                         \
        int32_t: odx_link_stream_rx_mode_i32,                                                                          \
        uint32_t: odx_link_stream_rx_mode_u32,                                                                         \
        int64_t: odx_link_stream_rx_mode_i64,                                                                          \
        uint64_t: odx_link_stream_rx_mode_u64,                                                                         \
        float: odx_link_stream_rx_mode_f32,                                                                            \
        double: odx_link_stream_rx_mode_f64)((link), (name), (ptr))
#endif

/** @brief Flat parameter registration binding an `ODX_ENUM` dictionary and exact enum width. */
#define odx_param_enum(link, ptr, name, enum_type, flags)                                                              \
    (ODX_CAST_(void, sizeof(char[(sizeof(*(ptr)) == sizeof(enum_type)) ? 1 : -1])),                                    \
     odx_link_param_enum_flat((link), (name), ODX_ENUM_VAL_TYPE_(enum_type), (ptr), &odx_enum_desc_##enum_type,        \
                              ODX_CAST_(uint8_t, sizeof(enum_type)), (flags)))

/** @brief Flat outbound stream registration binding an `ODX_ENUM` dictionary and exact enum width. */
#define odx_stream_enum(link, ptr, name, enum_type, period_ms, flags)                                                  \
    (ODX_CAST_(void, sizeof(char[(sizeof(*(ptr)) == sizeof(enum_type)) ? 1 : -1])),                                    \
     odx_link_stream_enum_flat((link), (name), ODX_ENUM_VAL_TYPE_(enum_type), (ptr), &odx_enum_desc_##enum_type,       \
                               ODX_CAST_(uint8_t, sizeof(enum_type)), (period_ms), (flags)))

/** @brief Declare a zero-heap static `odx_link_t` instance and backing buffers (`0 B` on stack). */
#define ODX_LINK_STATIC(name, max_entries, frame_max)                                                                  \
    static uint8_t name##_dtx_buf_[frame_max];                                                                         \
    static uint8_t name##_pipe_rx_buf_[2U * (frame_max)];                                                              \
    static uint8_t name##_pipe_tx_buf_[frame_max];                                                                     \
    static odx_link_entry_t name##_entries_[max_entries];                                                              \
    static odx_link_rx_sample_t name##_rx_cache_[max_entries];                                                         \
    static odx_link_t name;                                                                                            \
    static const odx_link_static_buffers_t name##_bufs_ = {name##_dtx_buf_,                                            \
                                                           ODX_CAST_(uint16_t, sizeof(name##_dtx_buf_)),               \
                                                           name##_pipe_rx_buf_,                                        \
                                                           sizeof(name##_pipe_rx_buf_),                                \
                                                           name##_pipe_tx_buf_,                                        \
                                                           sizeof(name##_pipe_tx_buf_),                                \
                                                           name##_entries_,                                            \
                                                           ODX_CAST_(uint16_t, max_entries),                           \
                                                           name##_rx_cache_,                                           \
                                                           ODX_CAST_(uint16_t, max_entries),                           \
                                                           ODX_CAST_(uint16_t, frame_max)}

/** @brief Start a static `ODX_LINK_STATIC` bundle in single-pipe unified mode (`boot_id != 0`). */
#define ODX_START_PIPE(name, node_id, boot_id, pipe_io_ptr, pipe_ctx)                                                  \
    odx_link_start_static_abi(&(name), &(name##_bufs_), (node_id), (boot_id), NULL, NULL, (pipe_io_ptr), (pipe_ctx),   \
                              NULL, NULL, ODX_ABI_STAMP)

/** @brief Start a static `ODX_LINK_STATIC` bundle in dual datagram + reliable pipe mode. */
#define ODX_START_DUAL(name, node_id, boot_id, dgram_io_ptr, dgram_ctx, pipe_io_ptr, pipe_ctx)                         \
    odx_link_start_static_abi(&(name), &(name##_bufs_), (node_id), (boot_id), (dgram_io_ptr), (dgram_ctx),             \
                              (pipe_io_ptr), (pipe_ctx), NULL, NULL, ODX_ABI_STAMP)

/** @brief Flat inbound stream RX binding sized to `sizeof(enum_type)`. */
#define odx_stream_rx_enum(link, ptr, name, enum_type)                                                                 \
    (ODX_CAST_(void, sizeof(char[(sizeof(*(ptr)) == sizeof(enum_type)) ? 1 : -1])),                                    \
     odx_link_stream_rx_add_sized((link), (name), ODX_ENUM_VAL_TYPE_(enum_type), (ptr), 0U,                            \
                                  ODX_CAST_(uint8_t, sizeof(enum_type))))

#if !defined(__cplusplus) || defined(ODX_DOXYGEN)
/** @brief Poll `link` using the bound transport clock (`odx_link_now_ms`). */
static inline odx_status_t odx_poll(odx_link_t *link) { return odx_link_poll(link, odx_link_now_ms(link)); }

/** @brief Push typed scalar value onto local stream `name` inheriting QoS and clock. */
#define odx_push(link_ptr, name, scalar_val)                                                                           \
    _Generic((scalar_val),                                                                                             \
        bool: odx_link_push_val_bool,                                                                                  \
        int8_t: odx_link_push_val_i8,                                                                                  \
        uint8_t: odx_link_push_val_u8,                                                                                 \
        int16_t: odx_link_push_val_i16,                                                                                \
        uint16_t: odx_link_push_val_u16,                                                                               \
        int32_t: odx_link_push_val_i32,                                                                                \
        uint32_t: odx_link_push_val_u32,                                                                               \
        int64_t: odx_link_push_val_i64,                                                                                \
        uint64_t: odx_link_push_val_u64,                                                                               \
        float: odx_link_push_val_f32,                                                                                  \
        double: odx_link_push_val_f64)((link_ptr), (name), (scalar_val))

/** @brief Push enumerated value onto local stream `name` inheriting QoS and clock. */
#define odx_push_enum(link_ptr, name, enum_val)                                                                        \
    odx_link_push_enum_i64_((link_ptr), (name), ODX_CAST_(int64_t, (enum_val)))

/** @brief Write remote parameter `name` with typed scalar and automatic SBO detection. */
#define odx_set(link_ptr, name, scalar_val, on_done, user_ctx)                                                         \
    _Generic((scalar_val),                                                                                             \
        bool: odx_link_set_val_bool,                                                                                   \
        int8_t: odx_link_set_val_i8,                                                                                   \
        uint8_t: odx_link_set_val_u8,                                                                                  \
        int16_t: odx_link_set_val_i16,                                                                                 \
        uint16_t: odx_link_set_val_u16,                                                                                \
        int32_t: odx_link_set_val_i32,                                                                                 \
        uint32_t: odx_link_set_val_u32,                                                                                \
        int64_t: odx_link_set_val_i64,                                                                                 \
        uint64_t: odx_link_set_val_u64,                                                                                \
        float: odx_link_set_val_f32,                                                                                   \
        double: odx_link_set_val_f64)((link_ptr), (name), (scalar_val), (on_done), (user_ctx))

/** @brief Write remote enumerated parameter `name` with automatic SBO detection. */
#define odx_set_enum(link_ptr, name, enum_val, on_done, user_ctx)                                                      \
    odx_link_set_enum_i64_((link_ptr), (name), ODX_CAST_(int64_t, (enum_val)), (on_done), (user_ctx))

/** @brief Invoke remote command `name` with automatic SBO detection and default timeout. */
#define odx_call(link_ptr, name, arg_i64, on_done, user_ctx)                                                           \
    odx_link_cmd_send_name_sbo((link_ptr), (name), (arg_i64), -1, 0U, (on_done), (user_ctx))

/** @brief Asynchronously read remote parameter `name` with default timeout. */
#define odx_get(link_ptr, name, on_val, user_ctx) odx_link_param_get_name((link_ptr), (name), 0U, (on_val), (user_ctx))
#endif

#ifdef __cplusplus
}
#endif

#if defined(__cplusplus) && !defined(ODX_DOXYGEN)
extern "C++" {
inline odx_status_t odx_poll(odx_link_t *l) { return odx_link_poll(l, odx_link_now_ms(l)); }
inline odx_status_t odx_call(odx_link_t *l, const char *n, int64_t a, odx_cmd_done_fn_t cb, void *c) {
    return odx_link_cmd_send_name_sbo(l, n, a, -1, 0U, cb, c);
}
inline odx_status_t odx_get(odx_link_t *l, const char *n, odx_link_param_get_fn_t cb, void *c) {
    return odx_link_param_get_name(l, n, 0U, cb, c);
}
template <typename EnumT> inline odx_status_t odx_push_enum(odx_link_t *l, const char *n, EnumT val) {
    return odx_link_push_enum_i64_(l, n, static_cast<int64_t>(val));
}
template <typename EnumT>
inline odx_status_t odx_set_enum(odx_link_t *l, const char *n, EnumT val, odx_cmd_done_fn_t cb, void *c) {
    return odx_link_set_enum_i64_(l, n, static_cast<int64_t>(val), cb, c);
}
#define ODX_CPP_SCALAR_OVL_(sfx, ctype)                                                                                \
    static inline odx_status_t odx_param(odx_link_t *l, ctype *p, const char *n, odx_mode_flags_t f) {                 \
        return odx_link_param_mode_##sfx(l, n, p, f);                                                                  \
    }                                                                                                                  \
    static inline odx_status_t odx_param_range(odx_link_t *l, ctype *p, const char *n, ctype mn, ctype mx,             \
                                               odx_mode_flags_t f) {                                                   \
        return odx_link_param_range_##sfx(l, n, p, mn, mx, f);                                                         \
    }                                                                                                                  \
    static inline odx_status_t odx_stream(odx_link_t *l, ctype *p, const char *n, uint32_t ms, odx_mode_flags_t f) {   \
        return odx_link_stream_mode_##sfx(l, n, p, ms, f);                                                             \
    }                                                                                                                  \
    static inline odx_status_t odx_stream_rx(odx_link_t *l, ctype *p, const char *n) {                                 \
        return odx_link_stream_rx_mode_##sfx(l, n, p);                                                                 \
    }                                                                                                                  \
    static inline odx_status_t odx_push(odx_link_t *l, const char *n, ctype v) {                                       \
        return odx_link_push_val_##sfx(l, n, v);                                                                       \
    }                                                                                                                  \
    static inline odx_status_t odx_set(odx_link_t *l, const char *n, ctype v, odx_cmd_done_fn_t cb, void *c) {         \
        return odx_link_set_val_##sfx(l, n, v, cb, c);                                                                 \
    }

ODX_CPP_SCALAR_OVL_(bool, bool)
ODX_CPP_SCALAR_OVL_(i8, int8_t)
ODX_CPP_SCALAR_OVL_(u8, uint8_t)
ODX_CPP_SCALAR_OVL_(i16, int16_t)
ODX_CPP_SCALAR_OVL_(u16, uint16_t)
ODX_CPP_SCALAR_OVL_(i32, int32_t)
ODX_CPP_SCALAR_OVL_(u32, uint32_t)
ODX_CPP_SCALAR_OVL_(i64, int64_t)
ODX_CPP_SCALAR_OVL_(u64, uint64_t)
ODX_CPP_SCALAR_OVL_(f32, float)
ODX_CPP_SCALAR_OVL_(f64, double)
#undef ODX_CPP_SCALAR_OVL_
}
#endif

#endif /* ODX_LINK_OPTS_H */
