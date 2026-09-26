/********************************************************************************
 * Copyright (c) 2025 Contributors to the Eclipse Foundation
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

#include <cerrno>
#include <chrono>

#include <score/thread_compat.hpp>

#include "score/mw/launch_manager/osal/semaphore.hpp"

namespace score::mw::lifecycle::internal::osal
{

OsalReturnType Semaphore::init(uint32_t value, bool shared)
{
    OsalReturnType result = OsalReturnType::kFail;
    int pshared = shared ? 1 : 0;

    if (sem_init(&sem_, pshared, value) == 0)
    {
        result = OsalReturnType::kSuccess;
    }

    return result;
}

OsalReturnType Semaphore::deinit()
{
    OsalReturnType result = OsalReturnType::kFail;

    if (sem_destroy(&sem_) == 0)
    {
        result = OsalReturnType::kSuccess;
    }

    return result;
}

OsalReturnType Semaphore::timedWait(std::chrono::milliseconds delay)
{
    // Cannot use sem_timedwait because it relies on the absolute time of
    // the system clock, which is not monotonic and could be changed
    // by another thread.

    // To minimise busy time, the resolution of the timer is set at 2 ms.
    const auto resolution = std::chrono::milliseconds(2U);

    // Calculate when the timeout will be reached. This avoids accumulating
    // errors because `sleep_for` may block for longer than requested.
    const auto deadline = score::cpp::compat::steady_clock::now() + delay;

    while (true)
    {
        if (sem_trywait(&sem_) == 0)
            return OsalReturnType::kSuccess;

        switch (errno)
        {
            case (EINTR):
                continue;

            case (EAGAIN):
                if (score::cpp::compat::steady_clock::now() >= deadline)
                    return OsalReturnType::kTimeout;

                score::cpp::compat::this_thread::sleep_for(resolution);
                continue;

            default:
                return osal::OsalReturnType::kFail;
        }
    };
}

OsalReturnType Semaphore::post()
{
    OsalReturnType result = OsalReturnType::kFail;

    if (sem_post(&sem_) == 0)
    {
        result = OsalReturnType::kSuccess;
    }

    return result;
}

OsalReturnType Semaphore::wait()
{
    // EB corbos Linux for Safety Applications (HI application) PoC: never block in sem_wait().
    // A sem_wait() on an empty semaphore sleeps in futex(FUTEX_WAIT), and futex (syscall 98) is
    // not on MoniLisa's syscall allowlist. Poll with sem_trywait() + a short sleep (nanosleep is
    // allowed) instead, like timedWait() already does. musl's sem_post() only issues a futex wake
    // when a waiter has set the semaphore's waiter bit, which only a blocking sem_wait() or
    // sem_timedwait() does. So sem_post() stays futex-free as long as nobody else, including a child
    // process sharing the semaphore, blocks in sem_wait() on it.
    // Cost: up to 2 ms extra wake-up latency and a few wake-ups per second while idle.
    const auto resolution = std::chrono::milliseconds(2U);

    while (true)
    {
        if (sem_trywait(&sem_) == 0)
            return OsalReturnType::kSuccess;

        switch (errno)
        {
            case (EINTR):
                continue;

            case (EAGAIN):
                score::cpp::compat::this_thread::sleep_for(resolution);
                continue;

            default:
                return osal::OsalReturnType::kFail;
        }
    }
}

}  // namespace score::mw::lifecycle::internal::osal
