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

#include <unistd.h>
#include <atomic>
#include <cstdint>
#include <variant>

#include "score/result/result.h"

#include "score/mw/launch_manager/common/constants.hpp"
#include "score/mw/launch_manager/common/log.hpp"
#include "score/mw/launch_manager/osal/ipc_comms.hpp"
#include "score/mw/lifecycle/execution_error.h"
#include "score/mw/lifecycle/lifecycle_client/details/report_running_impl.hpp"

using namespace score::mw::lifecycle::internal::osal;

namespace score::mw::lifecycle
{
std::atomic_bool ReportRunningImpl::reported{false};

ReportRunningImpl::ReportRunningImpl() noexcept = default;

ReportRunningImpl::~ReportRunningImpl() noexcept = default;

score::Result<std::monostate> ReportRunningImpl::ReportRunningState() const noexcept
{
    score::Result<std::monostate> retVal{score::MakeUnexpected(ExecErrc::kCommunicationError)};

    if (reported)
    {
        LM_LOG_INFO() << "[Lifecycle Client] Reported Running state already!";
        retVal = score::Result<std::monostate>{score::MakeUnexpected(ExecErrc::kInvalidTransition)};
    }
    else
    {
        retVal = reportKRunningtoDaemon();
    }

    return retVal;
}

score::Result<std::monostate> ReportRunningImpl::reportKRunningtoDaemon() const noexcept
{
    score::Result<std::monostate> comms_error{score::MakeUnexpected(ExecErrc::kCommunicationError)};

    // Define necessary constants
    const int sync_fd = IpcCommsSync::sync_fd;

    if (!ipc::isSocket(sync_fd))
    {
        LM_LOG_ERROR() << "[Lifecycle client] FD " << sync_fd << " is invalid for kRunning report";
        return comms_error;
    }

    IpcMessage report{};
    report.type = IpcMessageType::kRunning;
    report.pid = static_cast<std::int32_t>(getpid());
    if (!ipc::sendMessage(sync_fd, report))
    {
        LM_LOG_ERROR() << "[Lifecycle Client] Sending kRunning to Launch Manager failed.";

        return comms_error;
    }

    IpcMessage reply{};
    if (ipc::receiveMessage(sync_fd, reply, score::mw::lifecycle::internal::kMaxRunningDelay) != IpcReceiveResult::kOk)
    {
        LM_LOG_ERROR() << "[Lifecycle Client] Launch Manager failed to acknowledge kRunning report.";

        return comms_error;
    }

    // Launch Manager checks the pid, which is our best safeguard against a process it did not start
    if (reply.type != IpcMessageType::kRunningAck)
    {
        LM_LOG_ERROR() << "[Lifecycle client] Cannot report kRunning from a non-reporting process or a process not "
                          "started by Launch Manager";
        return comms_error;
    }

    // Final message, so LM knows that the communication channel can be closed now
    IpcMessage done{};
    done.type = IpcMessageType::kRunningDone;
    if (!ipc::sendMessage(sync_fd, done))
    {
        LM_LOG_ERROR() << "[Lifecycle Client] Final synchronization message failed.";

        return comms_error;
    }

    // The Control Client of a state manager has its own socket (IpcCommsSync::control_client_fd)
    if (close(sync_fd) < 0)
    {
        LM_LOG_ERROR() << "[Lifecycle Client] Closing file descriptor failed.";

        return comms_error;
    }

    // Mark as reported if successful
    reported = true;
    // Set return value to success
    return score::Result<std::monostate>{};
}

}  // namespace score::mw::lifecycle
