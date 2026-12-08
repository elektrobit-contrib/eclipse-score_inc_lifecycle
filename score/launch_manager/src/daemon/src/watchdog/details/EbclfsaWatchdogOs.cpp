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

extern "C" {
#include "shmlib_shm.h"
}

#include <cerrno>
#include <cstddef>
#include <cstdint>

namespace
{

constexpr std::size_t kMinimumWatchdogRegionSize = 4U * sizeof(std::uint32_t);

struct ShmlibState
{
    struct shmlib_shm shm{};
    struct shmlib_watchdog watchdog{};
    bool initialized{false};
};

ShmlibState& shmlibState() noexcept
{
    static ShmlibState state{};
    return state;
}

}  // namespace

namespace score::mw::lifecycle::internal::watchdog
{

EbclfsaWatchdogOsImpl& EbclfsaWatchdogOsImpl::instance() noexcept
{
    static EbclfsaWatchdogOsImpl instance{};
    return instance;
}

std::int32_t EbclfsaWatchdogOsImpl::shmInit() noexcept
{
    auto& state = shmlibState();
    if (state.initialized)
    {
        return -EBUSY;
    }

    const int init_result = shmlib_shm_init(&state.shm);
    if (init_result != 0)
    {
        return static_cast<std::int32_t>(init_result);
    }

    struct shmlib_shm_ptr watchdog_shm{};
    const int get_watchdog_result = shmlib_shm_get_watchdog(&state.shm, &watchdog_shm);
    if (get_watchdog_result != 0)
    {
        static_cast<void>(shmlib_shm_deinit(&state.shm));
        return static_cast<std::int32_t>(get_watchdog_result);
    }

    if (watchdog_shm.watchdog == nullptr)
    {
        static_cast<void>(shmlib_shm_deinit(&state.shm));
        return -EFAULT;
    }

    if (watchdog_shm.size < kMinimumWatchdogRegionSize)
    {
        static_cast<void>(shmlib_shm_deinit(&state.shm));
        return -ENOSPC;
    }

    shmlib_watchdog_init(&state.watchdog, watchdog_shm.watchdog);
    state.initialized = true;
    return 0;
}

std::int32_t EbclfsaWatchdogOsImpl::shmDeinit() noexcept
{
    auto& state = shmlibState();
    if (!state.initialized)
    {
        return 0;
    }

    const int deinit_result = shmlib_shm_deinit(&state.shm);
    state.watchdog.enabled = false;
    state.initialized = false;
    return static_cast<std::int32_t>(deinit_result);
}

std::int32_t EbclfsaWatchdogOsImpl::doHeartbeat() noexcept
{
    auto& state = shmlibState();
    if (!state.initialized)
    {
        return -EIO;
    }

    return static_cast<std::int32_t>(shmlib_watchdog_do_heartbeat(&state.watchdog));
}

}  // namespace score::mw::lifecycle::internal::watchdog
