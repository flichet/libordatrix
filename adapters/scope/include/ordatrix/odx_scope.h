/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_scope.h
 * @brief Deterministic zero-heap pre-trigger RAM ring oscilloscope and zero-copy BLOB stream
 * exporter.
 */
#ifndef ODX_SCOPE_H
#define ODX_SCOPE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ordatrix/odx_link.h"
#include "ordatrix/odx_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Fixed binary export header magic (`"XOSP"`, `0x50534F58` Little-Endian). */
#define ODX_SCOPE_MAGIC 0x50534F58U
/** @brief Byte length of the exported scope metadata header. */
#define ODX_SCOPE_HDR_SIZE 24U
/** @brief Byte length of each exported channel descriptor record. */
#define ODX_SCOPE_CH_DESC_SIZE 4U
/** @brief Maximum simultaneously recorded scalar channels per `odx_scope_t`. */
#define ODX_SCOPE_MAX_CHANNELS 8U
/** @brief Timestamp prefix width in bytes at the start of every sample row. */
#define ODX_SCOPE_TS_SIZE 4U
/** @brief Worst-case sample row byte stride (`4 B timestamp + 8 * 8 B f64`). */
#define ODX_SCOPE_MAX_STRIDE (ODX_SCOPE_TS_SIZE + (ODX_SCOPE_MAX_CHANNELS * 8U))

/** @brief Acquisition trigger condition mode for `odx_scope_arm`. */
typedef enum {
    ODX_SCOPE_TRIG_MANUAL = 0,    /**< Capture freezes only when `odx_scope_force_trigger` is called. */
    ODX_SCOPE_TRIG_RISING = 1,    /**< Trigger when `prev < thresh_a` and `curr >= thresh_a`. */
    ODX_SCOPE_TRIG_FALLING = 2,   /**< Trigger when `prev > thresh_a` and `curr <= thresh_a`. */
    ODX_SCOPE_TRIG_WINDOW_OUT = 3 /**< Trigger when `curr < thresh_a` or `curr > thresh_b`. */
} odx_scope_trig_mode_t;

/** @brief Acquisition engine lifecycle state. */
typedef enum {
    ODX_SCOPE_STATE_IDLE = 0,           /**< Initialized but not yet armed. */
    ODX_SCOPE_STATE_ARMED_FILL_PRE = 1, /**< Filling mandatory pre-trigger ring history. */
    ODX_SCOPE_STATE_ARMED_READY = 2,    /**< Pre-history filled; monitoring trigger condition. */
    ODX_SCOPE_STATE_POST_TRIGGER = 3,   /**< Trigger fired; collecting post-trigger rows. */
    ODX_SCOPE_STATE_CAPTURED = 4        /**< Buffer frozen until read out or re-armed. */
} odx_scope_state_t;

/** @brief Runtime binding descriptor for a single sampled scalar channel. */
typedef struct odx_scope_channel {
    const void *var_ptr; /**< Pointer to caller variable (`bool`, `i32/u32/f32`, or `i64/u64/f64`). */
    odx_val_type_t type; /**< Scalar wire type identifying byte width and comparison type. */
    uint16_t channel_id; /**< Application channel identifier stored in export descriptor. */
    uint8_t byte_size;   /**< Wire/storage byte width (`1`, `4`, or `8`). */
    uint8_t row_offset;  /**< Byte offset within a sample row (`>= 4`). */
} odx_scope_channel_t;

/** @brief Arm-time trigger, decimation, and pre-trigger geometry configuration. */
typedef struct odx_scope_trig_cfg {
    odx_scope_trig_mode_t mode;   /**< Trigger evaluation rule. */
    uint8_t channel_idx;          /**< Zero-based channel index monitored by trigger. */
    double thresh_a;              /**< Primary threshold (lower bound for `WINDOW_OUT`). */
    double thresh_b;              /**< Upper bound for `WINDOW_OUT` (`thresh_a <= thresh_b`). */
    uint32_t decimation;          /**< Tick divisor (`1` = sample every `odx_scope_tick`). */
    uint32_t pre_trigger_samples; /**< Pre-trigger row depth in `[0 .. sample_depth - 1]`. */
} odx_scope_trig_cfg_t;

/** @brief Caller-provided static storage configuration passed to `odx_scope_init`. */
typedef struct odx_scope_cfg {
    uint8_t *sample_buf;   /**< Caller-owned ring backing storage (`>= sample_depth * row_stride`). */
    size_t sample_buf_cap; /**< Byte capacity of @p sample_buf. */
    uint32_t sample_depth; /**< Number of chronological sample rows (`>= 2`). */
} odx_scope_cfg_t;

/** @brief Deterministic zero-heap pre-trigger RAM oscilloscope instance. */
typedef struct odx_scope {
    odx_scope_cfg_t cfg;                                  /**< Backing RAM buffer and row geometry. */
    odx_scope_channel_t channels[ODX_SCOPE_MAX_CHANNELS]; /**< Registered live variable bindings. */
    odx_scope_trig_cfg_t trig;                            /**< Armed trigger and pre-trigger configuration. */
    odx_scope_state_t state;                              /**< Current capture state machine phase. */
    uint8_t channel_count;                                /**< Number of registered scalar channels. */
    uint32_t row_stride;                                  /**< Packed byte size of one `[tick_ms | channels]` row. */
    uint32_t write_idx;                                   /**< Next circular row write index. */
    uint32_t valid_rows;     /**< Number of valid sample rows stored (`<= sample_depth`). */
    uint32_t post_remaining; /**< Post-trigger rows left to capture after trigger. */
    uint32_t pre_trig_index; /**< Trigger-firing row position in circular ring. */
    uint32_t decim_counter;  /**< Sample decimation tick divider counter. */
    double prev_trig_val;    /**< Previous trigger sample for edge detection. */
    bool has_prev;           /**< True once at least one trigger sample was seen. */
    bool initialized;        /**< True after valid `odx_scope_init`. */
} odx_scope_t;

/** @brief Initialize @p scope with caller-owned row storage (`sample_depth >= 2`). */
odx_status_t odx_scope_init(odx_scope_t *scope, const odx_scope_cfg_t *cfg);

/**
 * @brief Bind a scalar variable to the next free scope channel (`0 .. ODX_SCOPE_MAX_CHANNELS - 1`).
 *
 * @param scope      Initialized scope handle (must not be actively capturing/armed unless
 * `IDLE`/`CAPTURED`).
 * @param channel_id Application-defined 16-bit channel identifier.
 * @param type       Scalar type (`ODX_VAL_BOOL` through `ODX_VAL_F64`).
 * @param var_ptr    Non-null pointer to the caller's live variable.
 * @warning @p var_ptr is sampled at exact wire width (`1 B` for `ODX_VAL_BOOL`, `4 B` for `I32`/`U32`/`F32`,
 *          `8 B` for `I64`/`U64`/`F64`) and must NOT point to narrower `1 B`/`2 B` storage (e.g. narrow C enums;
 *          use `odx::Scope::add_channel` or widen into a `uint32_t`/`int32_t` shadow word in C11).
 * @return ODX_OK on success, `ODX_ERR_BUFFER_TOO_SMALL` if buffer/channel capacity exceeded, or
 * `ODX_ERR_INVALID_ARG`.
 */
odx_status_t odx_scope_add_channel(odx_scope_t *scope, uint16_t channel_id, odx_val_type_t type, const void *var_ptr);

/**
 * @brief Arm @p scope for capture using @p trig settings, rejecting non-finite thresholds.
 *
 * @param scope Initialized scope handle with `>= 1` bound channels.
 * @param trig  Trigger, decimation (`>= 1`), and pre-trigger sample depth configuration.
 * @return ODX_OK on success or `ODX_ERR_INVALID_ARG`.
 */
odx_status_t odx_scope_arm(odx_scope_t *scope, const odx_scope_trig_cfg_t *trig);

/** @brief Force immediate trigger transition while armed (`ARMED_FILL_PRE` or `ARMED_READY`). */
odx_status_t odx_scope_force_trigger(odx_scope_t *scope);

/** @brief Record one decimated tick row stamped with @p timestamp and evaluate trigger conditions.
 */
odx_status_t odx_scope_tick(odx_scope_t *scope, uint32_t timestamp);

/** @brief Return total serialized byte length of the captured scope stream (0 if not `CAPTURED`).
 */
uint32_t odx_scope_export_size(const odx_scope_t *scope);

/**
 * @brief Zero-copy `odx_buf_reader_fn_t` implementation linearizing the captured ring on demand.
 *
 * @param user_ctx Captured `odx_scope_t *` handle.
 * @param offset   Byte offset into the virtual capture stream `[0 .. export_size)`.
 * @param dst      Destination chunk buffer provided by `odx_send_buf_reader`.
 * @param len      Requested chunk length in bytes.
 * @return Bytes written (`0 .. len`), or negative `odx_status_t` if invalid/not captured.
 */
int32_t odx_scope_read_chunk(void *user_ctx, uint32_t offset, uint8_t *dst, uint16_t len);

/**
 * @brief Stream a frozen capture over @p link using zero extra linearization RAM.
 *
 * @param scope     Captured `odx_scope_t *` (`state == ODX_SCOPE_STATE_CAPTURED`).
 * @param link      Initialized high-level Ordatrix link.
 * @param target_id Remote `BUF`/`BLOB` catalog entry ID receiving the capture.
 * @param on_done   Optional transfer completion callback.
 * @param user_ctx  Opaque context forwarded to @p on_done.
 * @return ODX_OK if transfer started, or negative `odx_status_t`.
 */
odx_status_t odx_scope_send_via_link(odx_scope_t *scope, odx_link_t *link, uint16_t target_id,
                                     odx_cmd_done_fn_t on_done, void *user_ctx);

/**
 * @brief Stream a frozen capture to remote symbolic target @p name at `ODX_QOS_BULK`.
 */
odx_status_t odx_scope_send(odx_scope_t *scope, odx_link_t *link, const char *name, odx_cmd_done_fn_t on_done,
                            void *user_ctx);

#ifdef __cplusplus
}
#endif

#endif /* ODX_SCOPE_H */
