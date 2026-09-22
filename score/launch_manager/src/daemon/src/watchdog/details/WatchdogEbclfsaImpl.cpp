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

#include "score/mw/launch_manager/watchdog/details/WatchdogEbclfsaImpl.hpp"
#include "score/launch_manager/src/daemon/src/common/log.hpp"

#include "score/mw/launch_manager/alive_monitor/details/timers/OsClockInterface.hpp"

#include <iostream>

namespace score::mw::lifecycle::internal::watchdog
{

WatchdogEbclfsaImpl::WatchdogEbclfsaImpl(IEbclfsaWatchdogOs& os) noexcept
    : IWatchdogIf(), os_(os), state_(ELibState::idle), configured_(false)
{
    LM_LOG_ERROR() << "Watchdog: Constructor called";
    std::cout << "Watchdog: Constructor called" << std::endl;
}

bool WatchdogEbclfsaImpl::init(
    const score::mw::lifecycle::internal::configuration::WatchdogConfig&& watchdog_config,
    std::int64_t cycle_time_ns) noexcept
{
    // Device file path and timeout bounds are not applicable to the EBcLfSA watchdog.
    static_cast<void>(watchdog_config);

    if ((state_ != ELibState::idle) || configured_)
    {
        LM_LOG_ERROR() << "Watchdog: EBcLfSA watchdog has already been configured. Watchdog initialization failed.";
        return false;
    }

    if (cycle_time_ns <= 0)
    {
        LM_LOG_ERROR() << "Watchdog: Invalid cycle time" << cycle_time_ns << "ns. Watchdog initialization failed.";
        return false;
    }

    configured_ = true;
    LM_LOG_ERROR() << "Watchdog: Initialization succeeded";
    std::cout << "Watchdog: Initialization succeeded" << std::endl;
    return true;
}

bool WatchdogEbclfsaImpl::enable() noexcept
{
    if (state_ != ELibState::idle)
    {
        return false;
    }

    if (!configured_)
    {
        // noop if the watchdog has not been configured
        return true;
    }

    if (os_.shmInit() < 0)
    {
        LM_LOG_ERROR() << "Watchdog: Failed to initialize EBcLfSA watchdog shared memory interface.";
        return false;
    }

    state_ = ELibState::activated;
    LM_LOG_ERROR() << "Watchdog: Enable succeeded";
    std::cout << "Watchdog: Enable succeeded" << std::endl;
    return true;
}

void WatchdogEbclfsaImpl::disable() noexcept
{
    if (state_ != ELibState::activated)
    {
        return;
    }

    // Save to ignore return value here, cleanup is best effort only.
    static_cast<void>(os_.shmDeinit());
    state_ = ELibState::idle;
    LM_LOG_ERROR() << "Watchdog: Disabled";
    std::cout << "Watchdog: Disabled" << std::endl;
}

void WatchdogEbclfsaImpl::serviceWatchdog() noexcept
{
    if (state_ != ELibState::activated)
    {
        return;
    }

    // Save to ignore return value here. If the heartbeat fails, the watchdog will eventually fire.
    static_cast<void>(os_.doHeartbeat());
    LM_LOG_ERROR() << "Watchdog: Service triggered";
    std::cout << "Watchdog: Service triggered" << std::endl;
}

void WatchdogEbclfsaImpl::fireWatchdogReaction() noexcept
{
    if (state_ != ELibState::activated)
    {
        return;
    }

    state_ = ELibState::react;

    // This log message is introduced as a result of FMEA
    LM_LOG_FATAL() << "Watchdog: Ceasing EBcLfSA watchdog heartbeat to trigger a platform reaction";
    std::cout << "Watchdog: Ceasing EBcLfSA watchdog heartbeat to trigger a platform reaction" << std::endl;

    waitForever();
}

#if defined(__CTC__) && defined(__CODE_COVERAGE_ANNOTATION__)
/* RULECHECKER_comment(1:0,2:0, check_pragma_usage, "External tooling requires pragma", true_no_defect) */
#pragma CTC ANNOTATION This function cannot be covered in tests as it implements an infinite loop.
#pragma CTC SKIP
#endif
/* RULECHECKER_comment(1:0,1:0, check_member_function_missing_static, "Intentionally not static for testing",
 * true_no_defect) */
void WatchdogEbclfsaImpl::waitForever() const noexcept
{
    // This code cannot be covered in tests, as it blocks execution forever
    const score::mw::lifecycle::internal::saf::timers::OsClockInterface clock{};
    struct timespec sleeptime = {};
    sleeptime.tv_sec = 1;
    sleeptime.tv_nsec = 0;
    while (true)
    {
        static_cast<void>(clock.clockNanosleep(0, &sleeptime, NULL));
    }
}
#if defined(__CTC__) && defined(__CODE_COVERAGE_ANNOTATION__)
/* RULECHECKER_comment(1:0,1:0, check_pragma_usage, "External tooling requires pragma", true_no_defect) */
#pragma CTC ENDSKIP
#endif

}  // namespace score::mw::lifecycle::internal::watchdog
