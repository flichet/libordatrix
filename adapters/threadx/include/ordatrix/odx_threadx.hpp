/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_threadx.hpp
 * @brief Zero-allocation C++20 `ThreadxMutex` and `ThreadxRunner` facades for Eclipse ThreadX.
 */
#ifndef ODX_THREADX_HPP
#define ODX_THREADX_HPP

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

#include "ordatrix/odx_threadx.h"
#include "ordatrix/ordatrix.hpp"

namespace odx {

/**
 * @brief RAII Eclipse ThreadX priority-inheritance mutex (`TX_INHERIT`).
 * @note All mutex methods are thread-context only (only `odx_threadx_tick_ms` and `ThreadxRunner::wake()` are
 * ISR-safe).
 */
class ThreadxMutex {
public:
    /** @brief Construct an uninitialized mutex wrapper. */
    ThreadxMutex() noexcept = default;
    ThreadxMutex(const ThreadxMutex &) = delete;
    ThreadxMutex &operator=(const ThreadxMutex &) = delete;
    ThreadxMutex(ThreadxMutex &&) = delete;
    ThreadxMutex &operator=(ThreadxMutex &&) = delete;
    /** @brief Delete mutex cleanly if still initialized (thread-context only). */
    ~ThreadxMutex() noexcept { deinit(); }

    /** @brief Initialize the underlying ThreadX mutex with `TX_INHERIT` (thread-context only). */
    Status init(const char *name = "odx_mtx") noexcept { return to_status(odx_threadx_mutex_init(&raw_, name)); }
    /** @brief Delete the underlying ThreadX mutex (thread-context only). */
    void deinit() noexcept { odx_threadx_mutex_deinit(&raw_); }
    /** @brief Acquire mutex waiting up to `wait_ms` (`UINT32_MAX` = forever; thread-context only, `IPSR != 0` returns
     * `Status::TxBusy`). */
    Status lock(uint32_t wait_ms = UINT32_MAX) noexcept { return to_status(odx_threadx_mutex_lock(&raw_, wait_ms)); }
    /** @brief Non-blocking mutex acquisition returning `true` when locked. */
    bool try_lock() noexcept { return odx_threadx_mutex_try_lock(&raw_); }
    /** @brief Release previously acquired mutex ownership. */
    void unlock() noexcept { odx_threadx_mutex_unlock(&raw_); }
    /** @brief Return mutable pointer to underlying `odx_threadx_mutex_t`. */
    odx_threadx_mutex_t *raw() noexcept { return &raw_; }
    /** @brief Return const pointer to underlying `odx_threadx_mutex_t`. */
    const odx_threadx_mutex_t *raw() const noexcept { return &raw_; }

private:
    odx_threadx_mutex_t raw_{};
};

/**
 * @brief Zero-heap C++20 event-driven ThreadX runner owning stack, inheritance mutex, and thread state.
 *
 * @tparam StackBytes Stack allocation size in bytes (rounded up cleanly to `ULONG` words).
 */
template <size_t StackBytes = 2048U> class ThreadxRunner {
    static_assert(StackBytes >= 256U, "ThreadxRunner stack must be at least 256 bytes");

public:
    /** @brief Construct an uninitialized zero-heap runner. */
    ThreadxRunner() noexcept = default;
    ThreadxRunner(const ThreadxRunner &) = delete;
    ThreadxRunner &operator=(const ThreadxRunner &) = delete;
    ThreadxRunner(ThreadxRunner &&) = delete;
    ThreadxRunner &operator=(ThreadxRunner &&) = delete;
    /**
     * @brief Stop runner thread cleanly and delete ThreadX kernel objects on destruction (thread-context only).
     */
    ~ThreadxRunner() noexcept { stop(); }

    /**
     * @brief Initialize runner mutex and start background ThreadX worker driving `node.poll(now_ms)` (thread-context
     * only).
     *
     * Automatically wires `node.set_wake(&odx_threadx_runner_wake, raw())` when supported by `Node`
     * (for example `NetxDuoNode`, `Stm32f7Rs485Node`, `Stm32f7Rs422Node`).
     */
    template <typename Node> Status start(Node &node, UINT priority = 10U, const char *name = "odx_runner") noexcept {
        stop();
        Status st = mutex_.init("odx_runner_mtx");
        if (!ok(st)) { return st; }
        st = to_status(odx_threadx_runner_init_custom_ex(&raw_, &ThreadxRunner::step_node<Node>,
                                                         &ThreadxRunner::wait_node<Node>, &node, mutex_.raw(),
                                                         stack_.data(), sizeof(stack_), priority, name, false));
        if (!ok(st)) {
            mutex_.deinit();
            return st;
        }
        if constexpr (requires { node.set_wake(&odx_threadx_runner_wake, &raw_); }) {
            node.set_wake(&odx_threadx_runner_wake, &raw_);
            clear_wake_ = &ThreadxRunner::clear_node_wake<Node>;
            clear_ctx_ = &node;
        }
        st = to_status(odx_threadx_runner_start(&raw_));
        if (!ok(st)) { stop(); }
        return st;
    }

    /** @brief Wake runner event loop safely from ISR or peer callback context. */
    void wake() noexcept { odx_threadx_runner_wake(&raw_); }

    /** @brief Stop runner thread, detach `set_wake` hook if attached, and release kernel objects (thread-context only).
     */
    void stop() noexcept {
        if (clear_wake_ != nullptr) {
            clear_wake_(clear_ctx_);
            clear_wake_ = nullptr;
            clear_ctx_ = nullptr;
        }
        odx_threadx_runner_stop(&raw_);
        mutex_.deinit();
    }

    /** @brief Cooperatively run a single mutex-protected `poll(now_ms)` cycle on the calling thread (thread-context
     * only). */
    Status step_once() noexcept { return to_status(odx_threadx_runner_step_once(&raw_)); }

    /** @brief Execute callable `fn` while holding the runner's priority-inheritance mutex (thread-context only). */
    template <typename Fn> auto with_lock(Fn &&fn) noexcept(std::is_nothrow_invocable_v<Fn>) {
        struct Guard {
            ThreadxMutex &mtx;
            bool held;
            ~Guard() noexcept {
                if (held) { mtx.unlock(); }
            }
        };
        const bool locked = ok(mutex_.lock(UINT32_MAX));
        Guard guard{mutex_, locked};
        return std::forward<Fn>(fn)();
    }

    /** @brief Return mutable reference to owned `ThreadxMutex`. */
    ThreadxMutex &mutex() noexcept { return mutex_; }
    /** @brief Return const reference to owned `ThreadxMutex`. */
    const ThreadxMutex &mutex() const noexcept { return mutex_; }
    /** @brief Return mutable pointer to underlying C `odx_threadx_runner_t`. */
    odx_threadx_runner_t *raw() noexcept { return &raw_; }
    /** @brief Return const pointer to underlying C `odx_threadx_runner_t`. */
    const odx_threadx_runner_t *raw() const noexcept { return &raw_; }

private:
    template <typename Node> static odx_status_t step_node(void *ctx, uint32_t now_ms) noexcept {
        return static_cast<odx_status_t>(static_cast<Node *>(ctx)->poll(now_ms));
    }

    template <typename Node> static uint32_t wait_node(void *ctx, uint32_t now_ms) noexcept {
        return static_cast<const Node *>(ctx)->next_wait(now_ms);
    }

    template <typename Node> static void clear_node_wake(void *ctx) noexcept {
        if (ctx != nullptr) { static_cast<Node *>(ctx)->set_wake(nullptr, nullptr); }
    }

    static constexpr size_t kStackWords = (StackBytes + sizeof(ULONG) - 1U) / sizeof(ULONG);
    alignas(8) std::array<ULONG, kStackWords> stack_{};
    ThreadxMutex mutex_{};
    odx_threadx_runner_t raw_{};
    void (*clear_wake_)(void *){nullptr};
    void *clear_ctx_{nullptr};
};

} /* namespace odx */

#endif /* ODX_THREADX_HPP */
