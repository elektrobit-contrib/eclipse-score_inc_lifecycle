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

#ifndef WATCHDOGEBCLFSAIMPL_HPP_INCLUDED
#define WATCHDOGEBCLFSAIMPL_HPP_INCLUDED

#include "score/mw/launch_manager/configuration/watchdog_config.hpp"
#include "score/mw/launch_manager/watchdog/IWatchdogIf.hpp"
#include "score/mw/launch_manager/watchdog/details/EbclfsaWatchdogOs.hpp"

#include <cstdint>

namespace score::mw::lifecycle::internal::watchdog
{

/// @brief IWatchdogIf implementation which triggers the EBcLfSA platform watchdog via comfwdlib.
/// @details Unlike the simple Linux/QNX watchdog device implementation, EBcLfSA aliveness is not
/// signaled through a device file but by periodically writing a heartbeat into a shared memory
/// region maintained by the hypervisor/platform (see comfwdlib's cfl_watchdog_do_heartbeat()).
/// Ceasing to feed the heartbeat lets the platform's own supervision eventually react.
class WatchdogEbclfsaImpl : public IWatchdogIf
{
  public:
    /// @brief Constructor
    /// @param[in] os The IEbclfsaWatchdogOs instance used to access the comfwdlib EBcLfSA watchdog API.
    ///        Defaults to the production singleton. A mock can be injected for testing.
    explicit WatchdogEbclfsaImpl(IEbclfsaWatchdogOs& os = EbclfsaWatchdogOsImpl::instance()) noexcept;

    /// @brief No copy constructor.
    WatchdogEbclfsaImpl(const WatchdogEbclfsaImpl&) = delete;

    /// @brief No move constructor.
    WatchdogEbclfsaImpl(WatchdogEbclfsaImpl&&) noexcept = delete;

    /// @brief No copy assignment operator
    WatchdogEbclfsaImpl& operator=(const WatchdogEbclfsaImpl&) & = delete;

    /// @brief No move assignment operator.
    WatchdogEbclfsaImpl& operator=(WatchdogEbclfsaImpl&&) & noexcept = delete;

    /// @brief Destructor
    ~WatchdogEbclfsaImpl() override = default;

    /// @copydoc IWatchdogIf::init()
    /// @note The device file and timeout fields of watchdog_config are not applicable to the
    /// EBcLfSA watchdog, which is configured out-of-band by the hypervisor/platform.
    bool init(
        const score::mw::lifecycle::internal::configuration::WatchdogConfig&& watchdog_config,
        std::int64_t cycle_time_ns) noexcept override;

    /// @copydoc IWatchdogIf::enable()
    bool enable() noexcept override;

    /// @copydoc IWatchdogIf::disable()
    void disable() noexcept override;

    /// @copydoc IWatchdogIf::serviceWatchdog()
    void serviceWatchdog() noexcept override;

    /// @copydoc IWatchdogIf::fireWatchdogReaction()
    void fireWatchdogReaction() noexcept override;

  protected:
    /// @brief Waits forever.
    /// This is the intended behavior after firing the watchdog.
    /// @note This function is intentionally virtual so we can overwrite it in tests
    virtual void waitForever() const noexcept;

  private:
    /// @brief Interface used to access the comfwdlib EBcLfSA watchdog API.
    IEbclfsaWatchdogOs& os_;
    /// @brief The internal state of this class
    ELibState state_;
    /// @brief True once init() has been called successfully.
    bool configured_;
    /// @brief Number of times serviceWatchdog() has been called.
    std::size_t service_count_;
};

}  // namespace score::mw::lifecycle::internal::watchdog

#endif  // WATCHDOGEBCLFSAIMPL_HPP_INCLUDED
