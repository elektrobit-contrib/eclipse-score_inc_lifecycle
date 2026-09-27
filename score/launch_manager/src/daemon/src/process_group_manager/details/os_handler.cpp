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

#include "score/mw/launch_manager/process_group_manager/details/os_handler.hpp"
#include "score/mw/launch_manager/common/log.hpp"

#include <sys/wait.h>

namespace score::mw::lifecycle::internal
{

void OsHandler::poll()
{
    while (true)
    {
        int32_t wait_status = 0;
        auto result = sys_wait_.waitpid(-1, &wait_status, WNOHANG);

        // 0: children exist but none has terminated; error: no children (ECHILD) or EINTR
        if (!result.has_value() || (result.value() <= 0))
        {
            break;
        }

        if (score::mw::lifecycle::internal::SafeProcessMapReturnType::kInsertionError ==
            safe_process_map_.findTerminated(result.value(), wait_status))
        {
            LM_LOG_ERROR() << "No more resources available to track process with PID " << result.value()
                           << "(SafeProcessMap capacity exceeded).";
        }
    }
}

}  // namespace score::mw::lifecycle::internal
