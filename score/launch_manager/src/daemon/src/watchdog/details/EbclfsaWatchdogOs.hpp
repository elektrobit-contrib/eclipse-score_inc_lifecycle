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

#ifndef EBCLFSAWATCHDOGOS_HPP_INCLUDED
#define EBCLFSAWATCHDOGOS_HPP_INCLUDED

#include <cstdint>

namespace score::mw::lifecycle::internal::watchdog
{

/// @brief Thin seam around the comfwdlib EBcLfSA watchdog C API so it can be mocked in unit tests.
class IEbclfsaWatchdogOs
{
  public:
    virtual ~IEbclfsaWatchdogOs() noexcept = default;

    /// @brief Wraps cfl_shm_init(), initializing the comfwdlib shared memory interface.
    /// @return 0 on success, negative errno on failure.
    virtual std::int32_t shmInit() noexcept = 0;

    /// @brief Wraps cfl_shm_deinit(), tearing down the comfwdlib shared memory interface.
    /// @return 0 on success, negative errno on failure.
    virtual std::int32_t shmDeinit() noexcept = 0;

    /// @brief Wraps cfl_watchdog_do_heartbeat(), signaling aliveness to the EBcLfSA platform watchdog.
    /// @return 0 on success, negative errno on failure.
    virtual std::int32_t doHeartbeat() noexcept = 0;

  protected:
    IEbclfsaWatchdogOs() = default;
    IEbclfsaWatchdogOs(const IEbclfsaWatchdogOs&) = default;
    IEbclfsaWatchdogOs(IEbclfsaWatchdogOs&&) noexcept = default;
    IEbclfsaWatchdogOs& operator=(const IEbclfsaWatchdogOs&) = default;
    IEbclfsaWatchdogOs& operator=(IEbclfsaWatchdogOs&&) noexcept = default;
};

/// @brief Production implementation of IEbclfsaWatchdogOs, forwarding calls to comfwdlib.
class EbclfsaWatchdogOsImpl final : public IEbclfsaWatchdogOs
{
  public:
    /// @brief Returns the process-wide singleton instance.
    static EbclfsaWatchdogOsImpl& instance() noexcept;

    /// @copydoc IEbclfsaWatchdogOs::shmInit()
    std::int32_t shmInit() noexcept override;

    /// @copydoc IEbclfsaWatchdogOs::shmDeinit()
    std::int32_t shmDeinit() noexcept override;

    /// @copydoc IEbclfsaWatchdogOs::doHeartbeat()
    std::int32_t doHeartbeat() noexcept override;

  private:
    EbclfsaWatchdogOsImpl() = default;
};

}  // namespace score::mw::lifecycle::internal::watchdog

#endif  // EBCLFSAWATCHDOGOS_HPP_INCLUDED
