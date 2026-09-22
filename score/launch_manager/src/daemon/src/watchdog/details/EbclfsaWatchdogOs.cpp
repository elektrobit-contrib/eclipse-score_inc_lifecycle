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

#include "score/mw/launch_manager/watchdog/details/EbclfsaWatchdogOs.hpp"

#include "comfwdlib/shm.h"
#include "comfwdlib/watchdog.h"

namespace score::mw::lifecycle::internal::watchdog
{

EbclfsaWatchdogOsImpl& EbclfsaWatchdogOsImpl::instance() noexcept
{
    static EbclfsaWatchdogOsImpl instance{};
    return instance;
}

std::int32_t EbclfsaWatchdogOsImpl::shmInit() noexcept
{
    return static_cast<std::int32_t>(cfl_shm_init());
}

std::int32_t EbclfsaWatchdogOsImpl::shmDeinit() noexcept
{
    return static_cast<std::int32_t>(cfl_shm_deinit());
}

std::int32_t EbclfsaWatchdogOsImpl::doHeartbeat() noexcept
{
    return static_cast<std::int32_t>(cfl_watchdog_do_heartbeat());
}

}  // namespace score::mw::lifecycle::internal::watchdog
