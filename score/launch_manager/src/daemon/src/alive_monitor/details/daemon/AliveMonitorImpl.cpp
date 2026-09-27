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
#include <sys/types.h>
#include <iostream>

#include <score/assert.hpp>
#include <score/exception_compat.hpp>

#include "score/mw/launch_manager/alive_monitor/details/daemon/AliveMonitorImpl.hpp"
#include "score/mw/launch_manager/alive_monitor/details/daemon/PhmDaemon.hpp"

namespace score::mw::lifecycle::internal::saf::daemon
{

AliveMonitorImpl::AliveMonitorImpl(
    SptrIRecoveryClient recovery_client,
    AliveSupervisionConfig config,
    const std::size_t supervised_components)
    : m_recovery_client(recovery_client), config_(config), supervised_components_(supervised_components)
{
}

bool AliveMonitorImpl::init() noexcept
{
    SCORE_CPP_TRY
    {
        m_osClock.startMeasurement();

        m_daemon = std::make_unique<PhmDaemon>(m_osClock, supervised_components_);
        EInitCode initResult = m_daemon->init(m_recovery_client, config_);

        if (initResult == EInitCode::kNoError)
        {
            const long ms{m_osClock.endMeasurement()};
            LM_LOG_DEBUG() << "AliveMonitor: Initialization took " << ms << " ms";
            return true;
        }
        else
        {
            LM_LOG_ERROR() << "AliveMonitor: Initialization failed with error code:" << static_cast<int>(initResult);
        }
    }
    SCORE_CPP_CATCH(std::exception, e)
    {
        std::cerr << "AliveMonitor: Initialization failed due to standard exception: " << e.what() << ".\n";
    }
    SCORE_CPP_CATCH_ALL
    {
        std::cerr << "AliveMonitor: Initialization failed due to exception!\n";
    }

    return false;
}

void AliveMonitorImpl::startMonitoring() noexcept
{
    // HI application PoC: no monitoring thread (HI applications cannot create threads), see pollMonitoring().
    SCORE_LANGUAGE_FUTURECPP_PRECONDITION_PRD_MESSAGE(
        m_daemon != nullptr, "HealthMonitor: Instance is not initialized!");
    monitoring_ = m_daemon->startCyclicPolling();
}

void AliveMonitorImpl::stopMonitoring() noexcept
{
    if (monitoring_)
    {
        LM_LOG_INFO() << "Phm Daemon: Received termination request - shutting down";
    }
    monitoring_ = false;
}

void AliveMonitorImpl::pollMonitoring() noexcept
{
    if (monitoring_)
    {
        m_daemon->pollCyclic();
    }
}

ISupervisionFactory& AliveMonitorImpl::getSupervisionFactory() const noexcept
{
    return *m_daemon;
}

}  // namespace score::mw::lifecycle::internal::saf::daemon
