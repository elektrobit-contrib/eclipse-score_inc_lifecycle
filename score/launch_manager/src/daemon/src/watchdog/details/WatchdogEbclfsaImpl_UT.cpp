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

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <memory>
#include <utility>

#include "score/mw/launch_manager/configuration/watchdog_config.hpp"
#include "score/mw/launch_manager/watchdog/details/WatchdogEbclfsaImpl.hpp"
#include "score/mw/launch_manager/watchdog/details/mock_EbclfsaWatchdogOs.hpp"

using ::testing::_;
using ::testing::Return;

using score::mw::lifecycle::internal::configuration::WatchdogConfig;
using score::mw::lifecycle::internal::watchdog::IWatchdogIf;
using score::mw::lifecycle::internal::watchdog::MockEbclfsaWatchdogOs;
using score::mw::lifecycle::internal::watchdog::WatchdogEbclfsaImpl;

namespace
{

/// @brief Cycle time of 50ms in nanoseconds, used as the default for tests that don't care about the exact value.
constexpr std::int64_t kDefaultCycleTimeNs{50'000'000};

/// @brief WatchdogEbclfsaImpl subclass that mocks waitForever() so fireWatchdogReaction() returns for testing.
class WatchdogEbclfsaImpl_FireWatchdogMock : public WatchdogEbclfsaImpl
{
  public:
    explicit WatchdogEbclfsaImpl_FireWatchdogMock(MockEbclfsaWatchdogOs& os) noexcept : WatchdogEbclfsaImpl{os}
    {
    }

    MOCK_METHOD(void, waitForever, (), (const, noexcept, override));
};

class WatchdogEbclfsaImplTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        RecordProperty("TestType", "interface-test");
        RecordProperty("DerivationTechnique", "equivalence-classes");
    }

    /// @brief Creates a new WatchdogEbclfsaImpl with a mocked OS interface injected.
    std::unique_ptr<WatchdogEbclfsaImpl> makeWatchdog()
    {
        return std::make_unique<WatchdogEbclfsaImpl>(osMock_);
    }

    /// @brief Creates a WatchdogEbclfsaImpl_FireWatchdogMock with a mocked OS interface injected.
    std::unique_ptr<WatchdogEbclfsaImpl_FireWatchdogMock> makeWatchdogFireMock()
    {
        return std::make_unique<WatchdogEbclfsaImpl_FireWatchdogMock>(osMock_);
    }

    ::testing::NiceMock<MockEbclfsaWatchdogOs> osMock_{};
};

// ═══════════════════════════════════════════════════════════
// init() tests
// ═══════════════════════════════════════════════════════════

TEST_F(WatchdogEbclfsaImplTest, InitSucceedsWithValidCycleTime)
{
    RecordProperty("Description", "init() succeeds when called once with a positive cycle time.");

    auto wdg = makeWatchdog();

    EXPECT_TRUE(wdg->init(WatchdogConfig{}, kDefaultCycleTimeNs));
}

TEST_F(WatchdogEbclfsaImplTest, InitFailsWithNonPositiveCycleTime)
{
    RecordProperty("Description", "init() fails when given a cycle time of zero or less.");

    auto wdg = makeWatchdog();

    EXPECT_FALSE(wdg->init(WatchdogConfig{}, 0));
}

TEST_F(WatchdogEbclfsaImplTest, InitFailsWhenAlreadyConfigured)
{
    RecordProperty("Description", "A second call to init() fails once the watchdog has already been configured.");

    auto wdg = makeWatchdog();

    ASSERT_TRUE(wdg->init(WatchdogConfig{}, kDefaultCycleTimeNs));
    EXPECT_FALSE(wdg->init(WatchdogConfig{}, kDefaultCycleTimeNs));
}

// ═══════════════════════════════════════════════════════════
// enable() tests
// ═══════════════════════════════════════════════════════════

TEST_F(WatchdogEbclfsaImplTest, EnableIsNoopWithoutConfiguration)
{
    RecordProperty("Description", "enable() is a no-op success if init() has not been called.");

    auto wdg = makeWatchdog();

    EXPECT_CALL(osMock_, shmInit).Times(0);
    EXPECT_TRUE(wdg->enable());
}

TEST_F(WatchdogEbclfsaImplTest, EnableInitializesSharedMemoryAndActivates)
{
    RecordProperty("Description", "enable() calls shmInit() and activates the watchdog on success.");

    auto wdg = makeWatchdog();
    ASSERT_TRUE(wdg->init(WatchdogConfig{}, kDefaultCycleTimeNs));

    EXPECT_CALL(osMock_, shmInit).WillOnce(Return(0));
    EXPECT_TRUE(wdg->enable());
}

TEST_F(WatchdogEbclfsaImplTest, EnableFailsWhenSharedMemoryInitFails)
{
    RecordProperty("Description", "enable() fails and does not activate the watchdog if shmInit() fails.");

    auto wdg = makeWatchdog();
    ASSERT_TRUE(wdg->init(WatchdogConfig{}, kDefaultCycleTimeNs));

    EXPECT_CALL(osMock_, shmInit).WillOnce(Return(-1));
    EXPECT_FALSE(wdg->enable());

    // Since enable() failed, the watchdog should still be idle and a heartbeat must not be serviced.
    EXPECT_CALL(osMock_, doHeartbeat).Times(0);
    wdg->serviceWatchdog();
}

TEST_F(WatchdogEbclfsaImplTest, EnableFailsIfAlreadyActivated)
{
    RecordProperty("Description", "enable() fails if the watchdog has already been activated.");

    auto wdg = makeWatchdog();
    ASSERT_TRUE(wdg->init(WatchdogConfig{}, kDefaultCycleTimeNs));

    EXPECT_CALL(osMock_, shmInit).WillOnce(Return(0));
    ASSERT_TRUE(wdg->enable());

    EXPECT_FALSE(wdg->enable());
}

// ═══════════════════════════════════════════════════════════
// serviceWatchdog() tests
// ═══════════════════════════════════════════════════════════

TEST_F(WatchdogEbclfsaImplTest, ServiceWatchdogIsNoopWhenNotActivated)
{
    RecordProperty("Description", "serviceWatchdog() does not call doHeartbeat() when not activated.");

    auto wdg = makeWatchdog();

    EXPECT_CALL(osMock_, doHeartbeat).Times(0);
    wdg->serviceWatchdog();
}

TEST_F(WatchdogEbclfsaImplTest, ServiceWatchdogSignalsHeartbeatWhenActivated)
{
    RecordProperty("Description", "serviceWatchdog() calls doHeartbeat() exactly once when activated.");

    auto wdg = makeWatchdog();
    ASSERT_TRUE(wdg->init(WatchdogConfig{}, kDefaultCycleTimeNs));
    EXPECT_CALL(osMock_, shmInit).WillOnce(Return(0));
    ASSERT_TRUE(wdg->enable());

    EXPECT_CALL(osMock_, doHeartbeat).Times(1).WillOnce(Return(0));
    wdg->serviceWatchdog();
}

// ═══════════════════════════════════════════════════════════
// fireWatchdogReaction() tests
// ═══════════════════════════════════════════════════════════

TEST_F(WatchdogEbclfsaImplTest, FireWatchdogReactionIsNoopWhenNotActivated)
{
    RecordProperty(
        "Description", "fireWatchdogReaction() does not call waitForever() when the watchdog is not activated.");

    auto wdg = makeWatchdogFireMock();
    ASSERT_TRUE(wdg->init(WatchdogConfig{}, kDefaultCycleTimeNs));

    EXPECT_CALL(*wdg, waitForever).Times(0);
    wdg->fireWatchdogReaction();
}

TEST_F(WatchdogEbclfsaImplTest, FireWatchdogReactionStopsHeartbeatAndWaitsForever)
{
    RecordProperty(
        "Description",
        "fireWatchdogReaction() calls waitForever() once activated, and no further heartbeat is issued.");

    auto wdg = makeWatchdogFireMock();
    ASSERT_TRUE(wdg->init(WatchdogConfig{}, kDefaultCycleTimeNs));
    EXPECT_CALL(osMock_, shmInit).WillOnce(Return(0));
    ASSERT_TRUE(wdg->enable());

    EXPECT_CALL(*wdg, waitForever).Times(1);
    wdg->fireWatchdogReaction();

    EXPECT_CALL(osMock_, doHeartbeat).Times(0);
    wdg->serviceWatchdog();
}

// ═══════════════════════════════════════════════════════════
// disable() tests
// ═══════════════════════════════════════════════════════════

TEST_F(WatchdogEbclfsaImplTest, DisableIsNoopWhenNotActivated)
{
    RecordProperty("Description", "disable() does not call shmDeinit() when the watchdog is not activated.");

    auto wdg = makeWatchdog();

    EXPECT_CALL(osMock_, shmDeinit).Times(0);
    wdg->disable();
}

TEST_F(WatchdogEbclfsaImplTest, DisableTearsDownSharedMemoryWhenActivated)
{
    RecordProperty("Description", "disable() calls shmDeinit() and returns to idle when activated.");

    auto wdg = makeWatchdog();
    ASSERT_TRUE(wdg->init(WatchdogConfig{}, kDefaultCycleTimeNs));
    EXPECT_CALL(osMock_, shmInit).WillOnce(Return(0));
    ASSERT_TRUE(wdg->enable());

    EXPECT_CALL(osMock_, shmDeinit).Times(1).WillOnce(Return(0));
    wdg->disable();

    // Once disabled, serviceWatchdog() must be a no-op again.
    EXPECT_CALL(osMock_, doHeartbeat).Times(0);
    wdg->serviceWatchdog();
}

}  // namespace
