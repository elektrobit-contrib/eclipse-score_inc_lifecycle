/********************************************************************************
 * Copyright (c) 2026 Contributors to the Eclipse Foundation
 *
 * See the NOTICE file(s) distributed with this work for additional
 * information regarding copyright ownership.
 *
 * This program and the accompanying materials are made available under the
 * terms of the Apache License Version 2.0 which is available at
 * https://www.apache.org/licenses/LICENSE-2.0
 *
 * SPDX-License-Identifier: Apache-2.0
 ********************************************************************************/

#ifndef SPIN_MUTEX_HPP_INCLUDED
#define SPIN_MUTEX_HPP_INCLUDED

#include <sched.h>
#include <atomic>

namespace score::mw::lifecycle::internal
{

/// @brief Mutex (Lockable) that never sleeps in the kernel.
/// @details EB corbos Linux for Safety Applications (HI application) PoC:
///          When launch_manager runs as a high-integrity (HI) application, the MoniLisa hypervisor
///          monitor only accepts syscalls from a fixed allowlist. `futex` is not on that list, and
///          a contended std::mutex (lisa-libc/musl `__lock`, libc++ `std::mutex`) ends up in
///          `futex(FUTEX_WAIT)`, which MoniLisa treats as a fatal fault.
///          SpinMutex waits by spinning and calling `sched_yield` (allowed) instead.
///          Only use it for short critical sections without blocking calls inside.
///          See internal/bringup/rpi4b-hi-launch-manager.md in the EB corbos Toolkit repository.
class SpinMutex final
{
  public:
    SpinMutex() noexcept = default;
    SpinMutex(const SpinMutex&) = delete;
    SpinMutex& operator=(const SpinMutex&) = delete;
    SpinMutex(SpinMutex&&) = delete;
    SpinMutex& operator=(SpinMutex&&) = delete;
    ~SpinMutex() noexcept = default;

    void lock() noexcept
    {
        while (locked_.exchange(true, std::memory_order_acquire))
        {
            // Spin on a plain load so waiters do not keep stealing the cache line from the owner.
            while (locked_.load(std::memory_order_relaxed))
            {
                // sched_yield() directly: lisa-libcxx is built without threads, so <thread> is empty.
                static_cast<void>(::sched_yield());
            }
        }
    }

    bool try_lock() noexcept
    {
        return !locked_.load(std::memory_order_relaxed) && !locked_.exchange(true, std::memory_order_acquire);
    }

    void unlock() noexcept
    {
        locked_.store(false, std::memory_order_release);
    }

  private:
    std::atomic<bool> locked_{false};
};

}  // namespace score::mw::lifecycle::internal

#endif  // SPIN_MUTEX_HPP_INCLUDED
