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

#ifndef EBCLFSAWATCHDOGOSMOCK_HPP_INCLUDED
#define EBCLFSAWATCHDOGOSMOCK_HPP_INCLUDED

#include "score/mw/launch_manager/watchdog/details/EbclfsaWatchdogOs.hpp"

#include <gmock/gmock.h>

namespace score::mw::lifecycle::internal::watchdog
{

/// @brief Reusable gmock mock for IEbclfsaWatchdogOs, for use by tests of WatchdogEbclfsaImpl.
class MockEbclfsaWatchdogOs : public IEbclfsaWatchdogOs
{
  public:
    MockEbclfsaWatchdogOs() = default;

    MOCK_METHOD(std::int32_t, shmInit, (), (noexcept, override));
    MOCK_METHOD(std::int32_t, shmDeinit, (), (noexcept, override));
    MOCK_METHOD(std::int32_t, doHeartbeat, (), (noexcept, override));
};

}  // namespace score::mw::lifecycle::internal::watchdog

#endif  // EBCLFSAWATCHDOGOSMOCK_HPP_INCLUDED
