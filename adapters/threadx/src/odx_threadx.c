/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_threadx.h"

#include <string.h>

#if defined(_MSC_VER)
#include <intrin.h>
#endif

static bool odx_threadx_in_isr(void) {
#if defined(__ARM_ARCH) && defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M')
    uint32_t ipsr = 0U;
    __asm__ volatile("mrs %0, ipsr" : "=r"(ipsr));
    return (ipsr & 0x1FFU) != 0U;
#else
    return false;
#endif
}

static bool odx_tx_load_bool(const bool *p) {
#if defined(__GNUC__) || defined(__clang__)
    return __atomic_load_n(p, __ATOMIC_ACQUIRE);
#else
    return *(const volatile bool *)p;
#endif
}

static void odx_tx_store_bool(bool *p, bool v) {
#if defined(__GNUC__) || defined(__clang__)
    __atomic_store_n(p, v, __ATOMIC_RELEASE);
#elif defined(_MSC_VER)
    _InterlockedExchange8((volatile char *)p, v ? 1 : 0);
#else
    *(volatile bool *)p = v;
#endif
}

static void odx_tx_inc_u32(uint32_t *p) {
#if defined(__GNUC__) || defined(__clang__)
    (void)__atomic_add_fetch(p, 1U, __ATOMIC_RELAXED);
#elif defined(_MSC_VER)
    (void)_InterlockedIncrement((volatile long *)p);
#else
    ++(*p);
#endif
}

static odx_status_t odx_threadx_link_step(void *ctx, uint32_t now_ms) {
    return odx_link_poll((odx_link_t *)ctx, now_ms);
}

static uint32_t odx_threadx_link_wait(void *ctx, uint32_t now_ms) {
    return odx_link_next_wait((const odx_link_t *)ctx, now_ms);
}

uint32_t odx_threadx_ticks_to_ms_hz(ULONG ticks, ULONG ticks_per_sec) {
    if (ticks_per_sec == 0UL) { return 0U; }
    uint64_t ms = ((uint64_t)ticks * 1000ULL) / (uint64_t)ticks_per_sec;
    return (uint32_t)(ms & 0xFFFFFFFFULL);
}

ULONG odx_threadx_ms_to_ticks_hz(uint32_t wait_ms, ULONG ticks_per_sec) {
    if (wait_ms == 0U) { return TX_NO_WAIT; }
    if (wait_ms == UINT32_MAX) { return TX_WAIT_FOREVER; }
    if (ticks_per_sec == 0UL) { return 1UL; }
    uint64_t ticks = (((uint64_t)wait_ms * (uint64_t)ticks_per_sec) + 999ULL) / 1000ULL;
    if (ticks == 0ULL) { ticks = 1ULL; }
    if (ticks >= (uint64_t)TX_WAIT_FOREVER) { return TX_WAIT_FOREVER - 1UL; }
    return (ULONG)ticks;
}

uint32_t odx_threadx_tick_ms(void *ctx) {
    (void)ctx;
    return odx_threadx_ticks_to_ms_hz(tx_time_get(), (ULONG)TX_TIMER_TICKS_PER_SECOND);
}

ULONG odx_threadx_ms_to_ticks(uint32_t wait_ms) {
    return odx_threadx_ms_to_ticks_hz(wait_ms, (ULONG)TX_TIMER_TICKS_PER_SECOND);
}

odx_status_t odx_threadx_mutex_init(odx_threadx_mutex_t *m, const char *name) {
    if (m == NULL) { return ODX_ERR_INVALID_ARG; }
    memset(m, 0, sizeof(*m));
    const char *mname = (name != NULL) ? name : "odx_mtx";
    if (tx_mutex_create(&m->handle, (CHAR *)(uintptr_t)mname, TX_INHERIT) != TX_SUCCESS) { return ODX_ERR_IO; }
    m->initialized = true;
    return ODX_OK;
}

void odx_threadx_mutex_deinit(odx_threadx_mutex_t *m) {
    if ((m == NULL) || !m->initialized) { return; }
    (void)tx_mutex_delete(&m->handle);
    memset(m, 0, sizeof(*m));
}

odx_status_t odx_threadx_mutex_lock(odx_threadx_mutex_t *m, uint32_t wait_ms) {
    if ((m == NULL) || !m->initialized) { return ODX_ERR_INVALID_ARG; }
    if (odx_threadx_in_isr()) { return ODX_ERR_BUSY; }
    UINT rc = tx_mutex_get(&m->handle, odx_threadx_ms_to_ticks(wait_ms));
    if (rc == TX_SUCCESS) { return ODX_OK; }
    return (rc == TX_NOT_AVAILABLE) ? ODX_ERR_TX_BUSY : ODX_ERR_TIMEOUT;
}

bool odx_threadx_mutex_try_lock(void *mutex_ctx) {
    odx_threadx_mutex_t *m = (odx_threadx_mutex_t *)mutex_ctx;
    if ((m == NULL) || !m->initialized || odx_threadx_in_isr()) { return false; }
    return tx_mutex_get(&m->handle, TX_NO_WAIT) == TX_SUCCESS;
}

void odx_threadx_mutex_unlock(void *mutex_ctx) {
    odx_threadx_mutex_t *m = (odx_threadx_mutex_t *)mutex_ctx;
    if ((m == NULL) || !m->initialized || odx_threadx_in_isr()) { return; }
    (void)tx_mutex_put(&m->handle);
}

odx_status_t odx_threadx_runner_step_once(odx_threadx_runner_t *r) {
    if ((r == NULL) || (r->step_fn == NULL)) { return ODX_ERR_INVALID_ARG; }
    if (r->mutex != NULL) {
        odx_status_t lst = odx_threadx_mutex_lock(r->mutex, UINT32_MAX);
        if (lst != ODX_OK) { return lst; }
    }
    uint32_t now_ms = odx_threadx_tick_ms(NULL);
    odx_status_t st = r->step_fn(r->step_ctx, now_ms);
    odx_tx_inc_u32(&r->poll_cycles);
    if (r->mutex != NULL) { odx_threadx_mutex_unlock(r->mutex); }
    return st;
}

static bool odx_threadx_runner_step(odx_threadx_runner_t *r, uint32_t *out_wait_ms) {
    *out_wait_ms = UINT32_MAX;
    if ((r->mutex != NULL) && (odx_threadx_mutex_lock(r->mutex, UINT32_MAX) != ODX_OK)) { return false; }
    uint32_t now_ms = odx_threadx_tick_ms(NULL);
    (void)r->step_fn(r->step_ctx, now_ms);
    odx_tx_inc_u32(&r->poll_cycles);
    if (r->next_wait_fn != NULL) { *out_wait_ms = r->next_wait_fn(r->step_ctx, now_ms); }
    if (r->mutex != NULL) { odx_threadx_mutex_unlock(r->mutex); }
    return true;
}

static bool odx_threadx_runner_wait(odx_threadx_runner_t *r, uint32_t wait_ms) {
    ULONG wticks = (wait_ms == 0U) ? TX_NO_WAIT : odx_threadx_ms_to_ticks(wait_ms);
    ULONG actual = 0UL;
    UINT st = tx_event_flags_get(&r->events, ODX_THREADX_EVT_WAKE | ODX_THREADX_EVT_STOP, TX_OR_CLEAR, &actual, wticks);
    if ((st == TX_SUCCESS) && ((actual & ODX_THREADX_EVT_STOP) != 0UL)) { return false; }
    if ((st != TX_SUCCESS) && (st != TX_NO_EVENTS)) { return false; }
    if (wait_ms == 0U) { tx_thread_relinquish(); }
    return true;
}

static void odx_threadx_runner_entry(ULONG arg) {
    (void)arg;
    TX_THREAD *cur = tx_thread_identify();
    odx_threadx_runner_t *r =
        (cur != NULL) ? (odx_threadx_runner_t *)((uintptr_t)cur - offsetof(odx_threadx_runner_t, thread)) : NULL;
    if (r == NULL) { return; }
    for (;;) {
        ULONG early = 0UL;
        if (tx_event_flags_get(&r->events, ODX_THREADX_EVT_STOP, TX_OR, &early, TX_NO_WAIT) == TX_SUCCESS) { break; }
        uint32_t wait_ms = UINT32_MAX;
        if (!odx_threadx_runner_step(r, &wait_ms) || !odx_threadx_runner_wait(r, wait_ms)) { break; }
    }
}

odx_status_t odx_threadx_runner_init_custom_ex(odx_threadx_runner_t *r, odx_threadx_step_fn step_fn,
                                               odx_threadx_next_wait_fn next_wait_fn, void *step_ctx,
                                               odx_threadx_mutex_t *mutex, void *stack_mem, size_t stack_size,
                                               UINT priority, const char *name, bool auto_start) {
    if ((r == NULL) || (step_fn == NULL) || (stack_mem == NULL) || (stack_size < 256U)) { return ODX_ERR_INVALID_ARG; }
    memset(r, 0, sizeof(*r));
    r->mutex = mutex;
    r->step_fn = step_fn;
    r->next_wait_fn = next_wait_fn;
    r->step_ctx = step_ctx;

    const char *tname = (name != NULL) ? name : "odx_runner";
    if (tx_event_flags_create(&r->events, (CHAR *)(uintptr_t)tname) != TX_SUCCESS) { return ODX_ERR_IO; }
    odx_tx_store_bool(&r->events_created, true);

    UINT trc = tx_thread_create(&r->thread, (CHAR *)(uintptr_t)tname, odx_threadx_runner_entry, 0UL, stack_mem,
                                (ULONG)stack_size, priority, priority, 1UL, TX_DONT_START);
    if (trc != TX_SUCCESS) {
        odx_tx_store_bool(&r->events_created, false);
        (void)tx_event_flags_delete(&r->events);
        memset(r, 0, sizeof(*r));
        return ODX_ERR_IO;
    }
    odx_tx_store_bool(&r->thread_created, true);
    odx_tx_store_bool(&r->started, auto_start);
    if (auto_start && (tx_thread_resume(&r->thread) != TX_SUCCESS)) {
        odx_tx_store_bool(&r->started, false);
        odx_tx_store_bool(&r->thread_created, false);
        odx_tx_store_bool(&r->events_created, false);
        (void)tx_thread_delete(&r->thread);
        (void)tx_event_flags_delete(&r->events);
        memset(r, 0, sizeof(*r));
        return ODX_ERR_IO;
    }
    return ODX_OK;
}

odx_status_t odx_threadx_runner_init_custom(odx_threadx_runner_t *r, odx_threadx_step_fn step_fn,
                                            odx_threadx_next_wait_fn next_wait_fn, void *step_ctx,
                                            odx_threadx_mutex_t *mutex, void *stack_mem, size_t stack_size,
                                            UINT priority, const char *name) {
    return odx_threadx_runner_init_custom_ex(r, step_fn, next_wait_fn, step_ctx, mutex, stack_mem, stack_size, priority,
                                             name, true);
}

odx_status_t odx_threadx_runner_init_link_ex(odx_threadx_runner_t *r, odx_link_t *link, odx_threadx_mutex_t *mutex,
                                             void *stack_mem, size_t stack_size, UINT priority, const char *name,
                                             bool auto_start) {
    if (link == NULL) { return ODX_ERR_INVALID_ARG; }
    return odx_threadx_runner_init_custom_ex(r, odx_threadx_link_step, odx_threadx_link_wait, link, mutex, stack_mem,
                                             stack_size, priority, name, auto_start);
}

odx_status_t odx_threadx_runner_init_link(odx_threadx_runner_t *r, odx_link_t *link, odx_threadx_mutex_t *mutex,
                                          void *stack_mem, size_t stack_size, UINT priority, const char *name) {
    return odx_threadx_runner_init_link_ex(r, link, mutex, stack_mem, stack_size, priority, name, true);
}

odx_status_t odx_threadx_runner_start(odx_threadx_runner_t *r) {
    if ((r == NULL) || !odx_tx_load_bool(&r->thread_created)) { return ODX_ERR_INVALID_ARG; }
    if (odx_tx_load_bool(&r->started)) { return ODX_OK; }
    odx_tx_store_bool(&r->started, true);
    if (tx_thread_resume(&r->thread) != TX_SUCCESS) {
        odx_tx_store_bool(&r->started, false);
        return ODX_ERR_IO;
    }
    return ODX_OK;
}

void odx_threadx_runner_wake(void *runner_ctx) {
    odx_threadx_runner_t *r = (odx_threadx_runner_t *)runner_ctx;
    if ((r == NULL) || !odx_tx_load_bool(&r->events_created)) { return; }
    odx_tx_inc_u32(&r->wake_count);
    (void)tx_event_flags_set(&r->events, ODX_THREADX_EVT_WAKE, TX_OR);
}

void odx_threadx_runner_stop(odx_threadx_runner_t *r) {
    if (r == NULL) { return; }
    bool had_events = odx_tx_load_bool(&r->events_created);
    bool had_thread = odx_tx_load_bool(&r->thread_created);
    if (had_events) { (void)tx_event_flags_set(&r->events, ODX_THREADX_EVT_STOP, TX_OR); }
    if (odx_tx_load_bool(&r->started) && (r->mutex != NULL) && (tx_thread_identify() != &r->thread)) {
        if (odx_threadx_mutex_lock(r->mutex, 1000U) == ODX_OK) { odx_threadx_mutex_unlock(r->mutex); }
    }
    odx_tx_store_bool(&r->started, false);
    odx_tx_store_bool(&r->thread_created, false);
    odx_tx_store_bool(&r->events_created, false);
    if (had_thread) {
        (void)tx_thread_terminate(&r->thread);
        (void)tx_thread_delete(&r->thread);
    }
    if (had_events) { (void)tx_event_flags_delete(&r->events); }
    memset(r, 0, sizeof(*r));
}
