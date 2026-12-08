/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_threadx.h
 * @brief Eclipse ThreadX (`tx_api.h`) clock, inheritance-mutex, and event-driven runner adapter.
 */
#ifndef ODX_THREADX_H
#define ODX_THREADX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ordatrix/odx_link.h"
#include "ordatrix/odx_types.h"
#include "tx_api.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef TX_TIMER_TICKS_PER_SECOND
/** @brief Default ThreadX RTOS tick rate in Hz when omitted by `tx_api.h`. */
#define TX_TIMER_TICKS_PER_SECOND 1000UL
#endif

/** @brief Event flag bit waking the ThreadX runner to step pending RX/TX work. */
#define ODX_THREADX_EVT_WAKE 0x01UL
/** @brief Event flag bit instructing the ThreadX runner thread to exit cleanly. */
#define ODX_THREADX_EVT_STOP 0x02UL

/** @brief Callback executed once per runner wake/timeout cycle to advance Ordatrix state. */
typedef odx_status_t (*odx_threadx_step_fn)(void *ctx, uint32_t now_ms);
/** @brief Callback computing sleep budget in ms until the next scheduled Ordatrix deadline. */
typedef uint32_t (*odx_threadx_next_wait_fn)(void *ctx, uint32_t now_ms);

/** @brief Priority-inheritance ThreadX mutex compatible with `odx_stm32_crc_ctx_t` lock hooks. */
typedef struct odx_threadx_mutex {
    TX_MUTEX handle;  /**< Underlying ThreadX mutex control block (`TX_INHERIT`). */
    bool initialized; /**< True after successful `odx_threadx_mutex_init`. */
} odx_threadx_mutex_t;

/** @brief Event-driven ThreadX runner thread binding `TX_EVENT_FLAGS_GROUP` and `TX_THREAD`. */
typedef struct odx_threadx_runner {
    TX_THREAD thread;                      /**< Underlying ThreadX thread control block. */
    TX_EVENT_FLAGS_GROUP events;           /**< Event flags receiving `WAKE` and `STOP` signals. */
    odx_threadx_mutex_t *mutex;            /**< Optional mutex held across `step_fn` and `next_wait_fn`. */
    odx_threadx_step_fn step_fn;           /**< Poll/step callback invoked inside runner loop. */
    odx_threadx_next_wait_fn next_wait_fn; /**< Optional next-deadline query driving sleep duration. */
    void *step_ctx;                        /**< Opaque caller context forwarded to callbacks. */
    bool events_created;                   /**< True while `events` control block is created. */
    bool thread_created;                   /**< True while `thread` control block is created. */
    bool started;                          /**< True once runner execution has started/resumed. */
    uint32_t poll_cycles;                  /**< Count of executed `step_fn` iterations. */
    uint32_t wake_count;                   /**< Count of `odx_threadx_runner_wake` calls. */
} odx_threadx_runner_t;

/** @brief Convert arbitrary ThreadX @p ticks at @p ticks_per_sec to 32-bit milliseconds. */
uint32_t odx_threadx_ticks_to_ms_hz(ULONG ticks, ULONG ticks_per_sec);
/** @brief Convert millisecond @p wait_ms at @p ticks_per_sec to ceiling-rounded ThreadX ticks. */
ULONG odx_threadx_ms_to_ticks_hz(uint32_t wait_ms, ULONG ticks_per_sec);

/** @brief Read ThreadX system clock scaled to milliseconds (`odx_io.h` `get_tick_ms` compatible). */
uint32_t odx_threadx_tick_ms(void *ctx);
/** @brief Convert millisecond timeout (`0` -> `TX_NO_WAIT`, `UINT32_MAX` -> `TX_WAIT_FOREVER`) to ticks. */
ULONG odx_threadx_ms_to_ticks(uint32_t wait_ms);

/** @brief Initialize a ThreadX mutex with `TX_INHERIT` priority inheritance (thread-context only). */
odx_status_t odx_threadx_mutex_init(odx_threadx_mutex_t *m, const char *name);
/** @brief Delete an initialized ThreadX mutex (thread-context only). */
void odx_threadx_mutex_deinit(odx_threadx_mutex_t *m);
/**
 * @brief Acquire `m` waiting up to `wait_ms` (`0` = no wait, `UINT32_MAX` = forever; thread-context only).
 * @warning Must not be called from ISR context (`IPSR != 0` returns `ODX_ERR_BUSY`).
 */
odx_status_t odx_threadx_mutex_lock(odx_threadx_mutex_t *m, uint32_t wait_ms);
/**
 * @brief Non-blocking mutex acquisition hook compatible with `odx_stm32_crc_ctx_t.try_lock`.
 * @warning Returns `false` when called from ISR context (`IPSR != 0`).
 */
bool odx_threadx_mutex_try_lock(void *mutex_ctx);
/**
 * @brief Mutex release hook compatible with `odx_stm32_crc_ctx_t.unlock`.
 * @warning No-op when called from ISR context (`IPSR != 0`).
 */
void odx_threadx_mutex_unlock(void *mutex_ctx);

/** @brief Initialize and auto-start an event-driven runner bound directly to `odx_link_t` (thread-context only).
 * @note Uses `TX_DONT_START` internally until runner state is initialized, then resumes the thread.
 */
odx_status_t odx_threadx_runner_init_link(odx_threadx_runner_t *r, odx_link_t *link, odx_threadx_mutex_t *mutex,
                                          void *stack_mem, size_t stack_size, UINT priority, const char *name);
/**
 * @brief Initialize an `odx_link_t` runner with explicit `auto_start` control (thread-context only).
 * @note @p stack_mem must meet ABI alignment (`alignas(8)` recommended) and `stack_size >= 256` bytes.
 */
odx_status_t odx_threadx_runner_init_link_ex(odx_threadx_runner_t *r, odx_link_t *link, odx_threadx_mutex_t *mutex,
                                             void *stack_mem, size_t stack_size, UINT priority, const char *name,
                                             bool auto_start);
/** @brief Initialize and auto-start a runner bound to custom callbacks (thread-context only). */
odx_status_t odx_threadx_runner_init_custom(odx_threadx_runner_t *r, odx_threadx_step_fn step_fn,
                                            odx_threadx_next_wait_fn next_wait_fn, void *step_ctx,
                                            odx_threadx_mutex_t *mutex, void *stack_mem, size_t stack_size,
                                            UINT priority, const char *name);
/** @brief Initialize a custom-callback runner with explicit `auto_start` control (thread-context only). */
odx_status_t odx_threadx_runner_init_custom_ex(odx_threadx_runner_t *r, odx_threadx_step_fn step_fn,
                                               odx_threadx_next_wait_fn next_wait_fn, void *step_ctx,
                                               odx_threadx_mutex_t *mutex, void *stack_mem, size_t stack_size,
                                               UINT priority, const char *name, bool auto_start);
/** @brief Start/resume a runner created with `auto_start = false` (thread-context only; idempotent). */
odx_status_t odx_threadx_runner_start(odx_threadx_runner_t *r);
/** @brief ISR-safe wakeup callback posting `ODX_THREADX_EVT_WAKE` into the runner's event flags. */
void odx_threadx_runner_wake(void *runner_ctx);
/** @brief Cooperatively execute one mutex-guarded step cycle on the calling thread (thread-context only). */
odx_status_t odx_threadx_runner_step_once(odx_threadx_runner_t *r);
/** @brief Request graceful stop via `ODX_THREADX_EVT_STOP` and free ThreadX objects (thread-context only). */
void odx_threadx_runner_stop(odx_threadx_runner_t *r);

#ifdef __cplusplus
}
#endif

#endif /* ODX_THREADX_H */
