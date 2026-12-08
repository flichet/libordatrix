/* SPDX-License-Identifier: Apache-2.0 */
#include "tx_api.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>

namespace {

constexpr ULONG kTxMagic = 0x54584D4BUL;

struct TxMockMutex {
    std::mutex mu;
    std::condition_variable cv;
    std::thread::id owner{};
    bool has_owner{false};
    bool forced_busy{false};
    UINT inherit{TX_NO_INHERIT};
    UINT depth{0U};
};

struct TxMockEvt {
    std::mutex mu;
    std::condition_variable cv;
    ULONG flags{0UL};
    bool deleted{false};
    UINT waiters{0U};
};

struct TxMockThr {
    std::thread th;
    std::mutex mu;
    std::condition_variable cv;
    bool started{false};
    bool resume_ok{false};
    bool terminate_req{false};
    bool finished{false};
    VOID (*entry)(ULONG){nullptr};
    ULONG arg{0UL};
    TX_THREAD *tx_ptr{nullptr};
};

std::mutex g_tx_clk_mu;
ULONG g_tx_ticks = 0UL;
thread_local TX_THREAD *g_tx_cur_thr = nullptr;

std::chrono::milliseconds odx_tx_ticks_to_dur(ULONG ticks) {
    ULONG ms = static_cast<ULONG>(
        ((static_cast<uint64_t>(ticks) * 1000ULL) + static_cast<uint64_t>(TX_TIMER_TICKS_PER_SECOND) - 1ULL) /
        static_cast<uint64_t>(TX_TIMER_TICKS_PER_SECOND));
    if ((ticks > 0UL) && (ms == 0UL)) { ms = 1UL; }
    return std::chrono::milliseconds(ms);
}

bool odx_tx_flags_match(ULONG current, ULONG req, UINT opt) {
    if ((opt == TX_AND) || (opt == TX_AND_CLEAR)) { return (current & req) == req; }
    return (current & req) != 0UL;
}

void odx_tx_thr_tramp(TxMockThr *t) {
    g_tx_cur_thr = t->tx_ptr;
    bool run = false;
    VOID (*entry)(ULONG) = nullptr;
    ULONG entry_arg = 0UL;
    {
        std::unique_lock<std::mutex> lk(t->mu);
        t->cv.wait(lk, [&]() { return t->resume_ok || t->terminate_req; });
        run = !t->terminate_req;
        entry = t->entry;
        entry_arg = t->arg;
    }
    if (run && (entry != nullptr)) { entry(entry_arg); }
    g_tx_cur_thr = nullptr;
    {
        std::lock_guard<std::mutex> lk(t->mu);
        t->finished = true;
    }
    t->cv.notify_all();
}

} /* namespace */

extern "C" {

void odx_tx_mock_reset(void) {
    std::lock_guard<std::mutex> lk(g_tx_clk_mu);
    g_tx_ticks = 0UL;
}

void odx_tx_mock_set_time(ULONG ticks) {
    std::lock_guard<std::mutex> lk(g_tx_clk_mu);
    g_tx_ticks = ticks;
}

void odx_tx_mock_advance_time(ULONG delta_ticks) {
    std::lock_guard<std::mutex> lk(g_tx_clk_mu);
    g_tx_ticks += delta_ticks;
}

void odx_tx_mock_mutex_force_busy(TX_MUTEX *mutex_ptr, bool busy) {
    if ((mutex_ptr == nullptr) || (mutex_ptr->tx_mutex_id != kTxMagic) || (mutex_ptr->_mock_slot == nullptr)) {
        return;
    }
    auto *m = static_cast<TxMockMutex *>(mutex_ptr->_mock_slot);
    {
        std::lock_guard<std::mutex> lk(m->mu);
        m->forced_busy = busy;
    }
    if (!busy) { m->cv.notify_all(); }
}

ULONG tx_time_get(VOID) {
    std::lock_guard<std::mutex> lk(g_tx_clk_mu);
    return g_tx_ticks;
}

VOID tx_thread_relinquish(VOID) { std::this_thread::yield(); }

UINT tx_thread_sleep(ULONG timer_ticks) {
    if (timer_ticks > 0UL) {
        std::this_thread::sleep_for(odx_tx_ticks_to_dur(timer_ticks));
        odx_tx_mock_advance_time(timer_ticks);
    }
    return TX_SUCCESS;
}

TX_THREAD *tx_thread_identify(VOID) { return g_tx_cur_thr; }

UINT tx_mutex_create(TX_MUTEX *mutex_ptr, CHAR *name_ptr, UINT inherit) {
    if (mutex_ptr == nullptr) { return TX_PTR_ERROR; }
    std::memset(mutex_ptr, 0, sizeof(*mutex_ptr));
    auto *m = new TxMockMutex();
    m->inherit = inherit;
    mutex_ptr->tx_mutex_name = name_ptr;
    mutex_ptr->tx_mutex_inherit = inherit;
    mutex_ptr->tx_mutex_ownership_count = 0U;
    mutex_ptr->tx_mutex_id = kTxMagic;
    mutex_ptr->_mock_slot = m;
    return TX_SUCCESS;
}

UINT tx_mutex_delete(TX_MUTEX *mutex_ptr) {
    if ((mutex_ptr == nullptr) || (mutex_ptr->tx_mutex_id != kTxMagic)) { return TX_MUTEX_ERROR; }
    auto *m = static_cast<TxMockMutex *>(mutex_ptr->_mock_slot);
    delete m;
    std::memset(mutex_ptr, 0, sizeof(*mutex_ptr));
    return TX_SUCCESS;
}

UINT tx_mutex_get(TX_MUTEX *mutex_ptr, ULONG wait_option) {
    if ((mutex_ptr == nullptr) || (mutex_ptr->tx_mutex_id != kTxMagic) || (mutex_ptr->_mock_slot == nullptr)) {
        return TX_MUTEX_ERROR;
    }
    auto *m = static_cast<TxMockMutex *>(mutex_ptr->_mock_slot);
    const std::thread::id self = std::this_thread::get_id();
    std::unique_lock<std::mutex> lk(m->mu);
    auto can_take = [&]() { return !m->forced_busy && (!m->has_owner || (m->owner == self)); };
    if (!can_take()) {
        if (wait_option == TX_NO_WAIT) { return TX_NOT_AVAILABLE; }
        if (wait_option == TX_WAIT_FOREVER) {
            m->cv.wait(lk, can_take);
        } else if (!m->cv.wait_for(lk, odx_tx_ticks_to_dur(wait_option), can_take)) {
            return TX_NOT_AVAILABLE;
        }
    }
    m->owner = self;
    m->has_owner = true;
    m->depth++;
    mutex_ptr->tx_mutex_ownership_count = m->depth;
    return TX_SUCCESS;
}

UINT tx_mutex_put(TX_MUTEX *mutex_ptr) {
    if ((mutex_ptr == nullptr) || (mutex_ptr->tx_mutex_id != kTxMagic) || (mutex_ptr->_mock_slot == nullptr)) {
        return TX_MUTEX_ERROR;
    }
    auto *m = static_cast<TxMockMutex *>(mutex_ptr->_mock_slot);
    const std::thread::id self = std::this_thread::get_id();
    std::unique_lock<std::mutex> lk(m->mu);
    if (!m->has_owner || (m->owner != self) || (m->depth == 0U)) { return TX_MUTEX_ERROR; }
    m->depth--;
    mutex_ptr->tx_mutex_ownership_count = m->depth;
    if (m->depth == 0U) {
        m->has_owner = false;
        m->owner = std::thread::id{};
        lk.unlock();
        m->cv.notify_all();
    }
    return TX_SUCCESS;
}

UINT tx_event_flags_create(TX_EVENT_FLAGS_GROUP *group_ptr, CHAR *name_ptr) {
    if (group_ptr == nullptr) { return TX_PTR_ERROR; }
    std::memset(group_ptr, 0, sizeof(*group_ptr));
    auto *e = new TxMockEvt();
    group_ptr->tx_event_flags_group_name = name_ptr;
    group_ptr->tx_event_flags_group_id = kTxMagic;
    group_ptr->_mock_slot = e;
    return TX_SUCCESS;
}

UINT tx_event_flags_delete(TX_EVENT_FLAGS_GROUP *group_ptr) {
    if ((group_ptr == nullptr) || (group_ptr->tx_event_flags_group_id != kTxMagic)) { return TX_GROUP_ERROR; }
    auto *e = static_cast<TxMockEvt *>(group_ptr->_mock_slot);
    if (e != nullptr) {
        {
            std::unique_lock<std::mutex> lk(e->mu);
            e->deleted = true;
            e->cv.notify_all();
            e->cv.wait(lk, [&]() { return e->waiters == 0U; });
        }
        delete e;
    }
    std::memset(group_ptr, 0, sizeof(*group_ptr));
    return TX_SUCCESS;
}

UINT tx_event_flags_set(TX_EVENT_FLAGS_GROUP *group_ptr, ULONG flags_to_set, UINT set_option) {
    if ((group_ptr == nullptr) || (group_ptr->tx_event_flags_group_id != kTxMagic) ||
        (group_ptr->_mock_slot == nullptr)) {
        return TX_GROUP_ERROR;
    }
    auto *e = static_cast<TxMockEvt *>(group_ptr->_mock_slot);
    {
        std::lock_guard<std::mutex> lk(e->mu);
        if (set_option == TX_AND) {
            e->flags &= flags_to_set;
        } else {
            e->flags |= flags_to_set;
        }
        group_ptr->tx_event_flags_group_current = e->flags;
    }
    e->cv.notify_all();
    return TX_SUCCESS;
}

UINT tx_event_flags_get(TX_EVENT_FLAGS_GROUP *group_ptr, ULONG requested_flags, UINT get_option,
                        ULONG *actual_flags_ptr, ULONG wait_option) {
    if ((group_ptr == nullptr) || (group_ptr->tx_event_flags_group_id != kTxMagic) ||
        (group_ptr->_mock_slot == nullptr) || (actual_flags_ptr == nullptr)) {
        return TX_GROUP_ERROR;
    }
    auto *e = static_cast<TxMockEvt *>(group_ptr->_mock_slot);
    std::unique_lock<std::mutex> lk(e->mu);
    auto ready = [&]() { return e->deleted || odx_tx_flags_match(e->flags, requested_flags, get_option); };
    if (!ready()) {
        if (wait_option == TX_NO_WAIT) {
            *actual_flags_ptr = e->flags;
            return TX_NO_EVENTS;
        }
        e->waiters++;
        bool timed_out = false;
        if (wait_option == TX_WAIT_FOREVER) {
            e->cv.wait(lk, ready);
        } else if (!e->cv.wait_for(lk, odx_tx_ticks_to_dur(wait_option), ready)) {
            timed_out = true;
        }
        e->waiters--;
        if (e->deleted && (e->waiters == 0U)) { e->cv.notify_all(); }
        if (timed_out) {
            *actual_flags_ptr = e->flags;
            return TX_NO_EVENTS;
        }
    }
    if (e->deleted) {
        *actual_flags_ptr = 0UL;
        return TX_WAIT_ABORTED;
    }
    *actual_flags_ptr = e->flags;
    if ((get_option == TX_OR_CLEAR) || (get_option == TX_AND_CLEAR)) {
        e->flags &= ~requested_flags;
        group_ptr->tx_event_flags_group_current = e->flags;
    }
    return TX_SUCCESS;
}

UINT tx_thread_create(TX_THREAD *thread_ptr, CHAR *name_ptr, VOID (*entry_function)(ULONG), ULONG entry_input,
                      VOID *stack_start, ULONG stack_size, UINT priority, UINT preempt_threshold, ULONG time_slice,
                      UINT auto_start) {
    (void)stack_start;
    (void)stack_size;
    (void)preempt_threshold;
    (void)time_slice;
    if ((thread_ptr == nullptr) || (entry_function == nullptr)) { return TX_PTR_ERROR; }
    std::memset(thread_ptr, 0, sizeof(*thread_ptr));
    auto *t = new TxMockThr();
    t->entry = entry_function;
    t->arg = entry_input;
    t->tx_ptr = thread_ptr;
    t->resume_ok = (auto_start == TX_AUTO_START);
    thread_ptr->tx_thread_name = name_ptr;
    thread_ptr->tx_thread_entry = entry_function;
    thread_ptr->tx_thread_entry_input = entry_input;
    thread_ptr->tx_thread_priority = priority;
    thread_ptr->tx_thread_id = kTxMagic;
    thread_ptr->_mock_slot = t;
    t->th = std::thread(odx_tx_thr_tramp, t);
    t->started = true;
    return TX_SUCCESS;
}

UINT tx_thread_resume(TX_THREAD *thread_ptr) {
    if ((thread_ptr == nullptr) || (thread_ptr->tx_thread_id != kTxMagic) || (thread_ptr->_mock_slot == nullptr)) {
        return TX_THREAD_ERROR;
    }
    auto *t = static_cast<TxMockThr *>(thread_ptr->_mock_slot);
    {
        std::lock_guard<std::mutex> lk(t->mu);
        t->resume_ok = true;
    }
    t->cv.notify_all();
    return TX_SUCCESS;
}

UINT tx_thread_terminate(TX_THREAD *thread_ptr) {
    if ((thread_ptr == nullptr) || (thread_ptr->tx_thread_id != kTxMagic) || (thread_ptr->_mock_slot == nullptr)) {
        return TX_THREAD_ERROR;
    }
    auto *t = static_cast<TxMockThr *>(thread_ptr->_mock_slot);
    std::unique_lock<std::mutex> lk(t->mu);
    t->terminate_req = true;
    lk.unlock();
    t->cv.notify_all();
    lk.lock();
    t->cv.wait(lk, [&]() { return t->finished; });
    return TX_SUCCESS;
}

UINT tx_thread_delete(TX_THREAD *thread_ptr) {
    if ((thread_ptr == nullptr) || (thread_ptr->tx_thread_id != kTxMagic) || (thread_ptr->_mock_slot == nullptr)) {
        return TX_THREAD_ERROR;
    }
    auto *t = static_cast<TxMockThr *>(thread_ptr->_mock_slot);
    if (t->started && t->th.joinable()) {
        t->th.join();
        t->started = false;
    }
    delete t;
    std::memset(thread_ptr, 0, sizeof(*thread_ptr));
    return TX_SUCCESS;
}

} /* extern "C" */
