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

#ifndef PROCESS_LAUNCHER_HPP_INCLUDED
#define PROCESS_LAUNCHER_HPP_INCLUDED

#include "score/mw/launch_manager/process_group_manager/iprocess.hpp"
#include <atomic>

namespace score::mw::lifecycle::internal::osal
{

/// @brief POSIX implementation of IProcess, managing child processes via clone/exec (fork/exec on non-Linux).
class ProcessLauncher final : public IProcess
{
  public:
    /// @see IProcess::startProcess() for details
    OsalReturnType startProcess(
        ProcessID& pid,
        IpcCommsP& sync,
        const score::mw::lifecycle::internal::configuration::ComponentConfig& config) override;

    /// @see IProcess::requestTermination() for details
    OsalReturnType requestTermination(ProcessID pid) override;

    /// @see IProcess::forceTermination() for details
    OsalReturnType forceTermination(ProcessID pid) override;

    /// @see IProcess::waitForTermination() for details
    OsalReturnType waitForTermination(ProcessID& pid, int32_t& status) override;

    /// @see IProcess::waitForkRunning() for details
    OsalReturnType waitForkRunning(IpcCommsP sync, std::chrono::milliseconds timeout) override;

    /// @see IProcess::pollForkRunning() for details
    OsalReturnType pollForkRunning(IpcCommsP sync) override;

    /// @see IProcess::waitForkRunning() for details
    OsalReturnType ignoreRunning(IpcCommsP sync) override;

  private:
    /// @brief Creates the IPC sockets for a child process.
    /// @param[out] sync Launch Manager's end of the channels.
    /// @param[out] fd Child end of the kRunning socket.
    /// @param[out] control_fd Child end of the Control Client socket, or -1.
    /// @param[in] config Configuration of the child process.
    /// @return True if the sockets were created, false otherwise.
    bool setupComms(
        IpcCommsP& sync,
        int& fd,
        int& control_fd,
        const score::mw::lifecycle::internal::configuration::ComponentConfig& config);

    /// @brief Handles the execution of the child process after clone()/fork().
    /// @details Must be async signal safe and must not allocate (see startProcess()).
    /// @param[in] param Reference to child process configuration.
    /// @param[in] argv Null-terminated argument vector, prepared by the parent; argv[0] is the executable.
    /// @param[in] envp Null-terminated environment vector, prepared by the parent.
    void handleChildProcess(ChildProcessConfig& param, const char* const* argv, char* const* envp);

    /// @brief Sets up all the scheduling and security parameters described in the config, for the current process.
    /// @param config the configuration to use
    /// @return kFail if any operation fails, kSuccess otherwise
    static OsalReturnType setSchedulingAndSecurity(
        const score::mw::lifecycle::internal::configuration::Sandbox& config);
};

}  // namespace score::mw::lifecycle::internal::osal

#endif  // PROCESS_LAUNCHER_HPP_INCLUDED
