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

#include <string_view>

#include <fcntl.h>
#include <grp.h>
#include <libgen.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#include <limits.h>
#include <signal.h>

#include "score/mw/launch_manager/common/log.hpp"
#include "score/mw/launch_manager/common/signal_safe_log.hpp"
#include "score/mw/launch_manager/osal/ipc_comms.hpp"
#include "score/mw/launch_manager/osal/security_policy.hpp"
#include "score/mw/launch_manager/osal/set_affinity.hpp"
#include "score/mw/launch_manager/osal/set_groups.hpp"
#include "score/mw/launch_manager/osal/sys_exit.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process_launcher.hpp"
#include "score/mw/launch_manager/process_group_manager/iprocess.hpp"
#include <charconv>
#include <score/thread_compat.hpp>
#include <algorithm>
#include <array>
#include <cerrno>
#include <csignal>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <memory>
#include <new>

constexpr int kPidZero = 0;  // This value is used to check if the process ID (uses pid_t) is valid or not.
constexpr int kPosixSuccess = 0;

#if defined(__linux__)
/// Stack for the child between clone() and execve(). The child only runs the setup code in
/// handleChildProcess() (no allocations, no deep call chains), so 64 KiB is plenty.
constexpr std::size_t kChildStackSize = 64U * 1024U;
#endif

namespace
{

using score::mw::lifecycle::internal::signal_safe_log;
using score::mw::lifecycle::internal::signal_safe_log_errno;
using score::mw::lifecycle::internal::osal::CommsType;
using score::mw::lifecycle::internal::osal::IpcCommsSync;
using score::mw::lifecycle::internal::osal::sysexit;

/// @brief Applies the given limit.
/// @details The implementation should be async signal safe.
/// @warning This will sysexit if the set is not succesful.
void applyLimitOrDie(const int resource, const rlimit& limit, const std::string_view rlimit_name) noexcept(false)
{
    if (::setrlimit(resource, &limit) == -1)
    {
        static_cast<void>(signal_safe_log_errno(errno, "Failed to apply rlimit ", rlimit_name));
        sysexit(EXIT_FAILURE);
    }
}

/// @brief Sets the limit if given a non-zero value, otherwise skips.
/// @details The implementation should be async signal safe.
/// @warning This will sysexit if the set is not succesful.
void setLimit(const int resource, const std::size_t amount, const std::string_view rlimit_name) noexcept
{
    if (amount == 0U)
    {
        return;
    }

    const struct rlimit limit{
        .rlim_cur = amount,
        .rlim_max = amount,
    };

    applyLimitOrDie(resource, limit, rlimit_name);
}

/// @details The implementation should be async signal safe.
void handleComms(score::mw::lifecycle::internal::osal::ChildProcessConfig& param)
{
    // kNoComms !fd3 & !fd4
    // kReporting  fd3 & !fd4
    // kControlClient  fd3 & fd4
    if (!param.shared_block)
    {
        // kNoComms, fds are CLOEXEC
        return;
    }

    param.fd = dup2(param.fd, IpcCommsSync::sync_fd);

    // It must be ensured that sync_fd and control_client_fd remain open depending on
    // the communication type. Flag FD_CLOEXEC is cleared conditionally to ensure that the
    // respective file descriptor remains open after the execve call.
    switch (param.shared_block->comms_type_)
    {
        case CommsType::kNoComms:
            // in the current implementation this case means param.shared_block == nullptr and is handled above
            break;
        case CommsType::kReporting:
            if (-1 == fcntl(IpcCommsSync::sync_fd, F_SETFD, 0))
            {
                static_cast<void>(signal_safe_log_errno(errno, "fcntl at line ", __LINE__, " failed"));
                sysexit(EXIT_FAILURE);
            }
            close(IpcCommsSync::control_client_fd);
            break;
        case CommsType::kControlClient:
            if (-1 == fcntl(IpcCommsSync::sync_fd, F_SETFD, 0))
            {
                static_cast<void>(signal_safe_log_errno(errno, "fcntl at line ", __LINE__, " failed"));
                sysexit(EXIT_FAILURE);
            }
            if ((-1 == dup2(param.control_fd, IpcCommsSync::control_client_fd)) ||
                (-1 == fcntl(IpcCommsSync::control_client_fd, F_SETFD, 0)))
            {
                static_cast<void>(
                    signal_safe_log_errno(errno, "control client fd setup at line ", __LINE__, " failed"));
                sysexit(EXIT_FAILURE);
            }
            break;
        default:
            static_cast<void>(signal_safe_log(
                "at line ",
                __LINE__,
                " unknown CommsType ",
                static_cast<std::int32_t>(param.shared_block->comms_type_)));
            sysexit(EXIT_FAILURE);
            break;
    }
}

/// @details The implementation should be async signal safe.
void changeCurrentWorkingDirectory(const score::mw::lifecycle::internal::configuration::DeploymentConfig& config)
{
    // working_dir is set by configuration, so it should always be valid.
    // If not, chdir will fail anyway and we will log an error and exit.
    if (-1 == chdir(config.working_dir.c_str()))
    {
        static_cast<void>(signal_safe_log_errno(errno, "chdir(", config.working_dir, ") failed."));
        sysexit(EXIT_FAILURE);
    }
}

/// @details The implementation should be async signal safe.
void implementMemoryResourceLimits(const score::mw::lifecycle::internal::configuration::Sandbox& config)
{
    if (config.max_memory_usage.has_value())
    {
        setLimit(RLIMIT_DATA, config.max_memory_usage.value(), "RLIMIT_DATA");
        setLimit(RLIMIT_AS, config.max_memory_usage.value(), "RLIMIT_AS");
    }

    // Stack limit - not in new config, skip
    // setLimit(RLIMIT_STACK, 0, "RLIMIT_STACK");

    // Note about cpu limit:
    // Using setrlimit, this imposes a maximum time that a process will run for, which might not be
    // what you intend? Probably you'll want a maximum time in a time-slice, but you don't get that
    // with limits set by setrlimit...
    if (config.max_cpu_usage.has_value())
    {
        setLimit(RLIMIT_CPU, config.max_cpu_usage.value(), "RLIMIT_CPU");
    }
}

/// @details The implementation should be async signal safe.
void changeSecurityPolicy(const score::mw::lifecycle::internal::configuration::Sandbox& config)
{
    if (config.security_policy.has_value() && !config.security_policy.value().empty())
    {
        if (score::mw::lifecycle::internal::osal::setSecurityPolicy(config.security_policy.value().c_str()) != 0)
        {
            static_cast<void>(
                signal_safe_log_errno(errno, "changeSecurityPolicy(", config.security_policy.value(), ") failed"));
            sysexit(EXIT_FAILURE);
        }
    }
}

}  // namespace

namespace score::mw::lifecycle::internal::osal
{

OsalReturnType ProcessLauncher::startProcess(
    ProcessID& pid,
    IpcCommsP& block,
    const score::mw::lifecycle::internal::configuration::ComponentConfig& config)
{
    OsalReturnType result = OsalReturnType::kFail;

    if (!config.component_properties.binary_name.empty())
    {
        std::string executable_path = config.deployment_config.bin_dir + "/" + config.component_properties.binary_name;
        if (access(executable_path.c_str(), X_OK) != 0)
        {
            static_cast<void>(signal_safe_log("File does not exist or is not executable: ", executable_path));
            return result;
        }

        int fd = -1;
        int control_fd = -1;
        pid = -1;
        block = nullptr;
        bool comms_result = true;

        auto app_type = config.component_properties.application_profile.application_type;
        if (app_type != score::mw::lifecycle::internal::configuration::ApplicationType::Native)
        {
            comms_result = setupComms(block, fd, control_fd, config);
        }

        if (comms_result)
        {
            /// @todo need to recheck after logging framework implementation.
            static_cast<void>(fflush(stdout));

            // Everything the child needs for execve() is prepared here, in the parent. The child
            // must not allocate: launch_manager is multi-threaded, and a malloc lock held by
            // another thread at clone time stays locked forever in the child's copy of memory.
            // (Environment::envp() rebuilds a std::vector and therefore allocates, too.)
            std::array<const char*, kArgvArraySize> argv{};
            std::size_t arg_idx = 0U;
            argv[arg_idx++] = executable_path.c_str();
            for (const auto& arg : config.component_properties.process_arguments)
            {
                if (arg_idx < kArgvArraySize - 1U)
                {
                    argv[arg_idx++] = arg.c_str();
                }
            }
            argv[arg_idx] = nullptr;
            char* const* envp = config.deployment_config.environmental_variables.envp();

            ChildProcessConfig param = {config, fd, control_fd, block};

#if defined(__linux__)
            // EB corbos Linux for Safety Applications (HI application) PoC: fork() -> clone().
            //
            // fork() (and vfork()) issue clone(SIGCHLD, stack=0); aarch64 has no fork syscall.
            // The LKP kernel hook in kernel_clone() reports args->stack, i.e. 0, to the MoniLisa
            // hypervisor monitor as the child's stack pointer. MoniLisa's Safees then expects
            // sp == 0 when the child first returns to user space, finds the real (inherited) sp,
            // and raises "Safees: mismatch in execution state" -> safe state.
            //
            // clone() with an explicit stack reports that stack as the child's sp, which matches.
            //
            // CLONE_VM | CLONE_VFORK, as in the HI app-starter: without CLONE_VM the kernel copies the
            // address space copy-on-write, and the parent's next store to a shared page replaces the
            // PTE outside an mmap-like syscall -> "Safemem: illegal page table modification".
            // The child therefore runs on launch_manager's memory until execve(), like after vfork():
            // handleChildProcess() must not allocate or change state the parent relies on. The parent
            // is suspended until then, so the stack may be freed once clone() returns.
            struct ChildStartArgs
            {
                ProcessLauncher* launcher;
                ChildProcessConfig* param;
                const char* const* argv;
                char* const* envp;
            };
            ChildStartArgs start_args{this, &param, argv.data(), envp};

            const auto child_entry = [](void* arg) -> int {
                auto* args = static_cast<ChildStartArgs*>(arg);
                args->launcher->handleChildProcess(*args->param, args->argv, args->envp);
                return EXIT_FAILURE;  // not reached: handleChildProcess() either execs or exits
            };

            const std::unique_ptr<std::byte[]> child_stack{new (std::nothrow) std::byte[kChildStackSize]};
            if (child_stack)
            {
                pid = ::clone(
                    child_entry,
                    std::next(child_stack.get(), static_cast<std::ptrdiff_t>(kChildStackSize)),
                    CLONE_VM | CLONE_VFORK | SIGCHLD,
                    &start_args);
            }
            else
            {
                pid = -1;
                LM_LOG_ERROR() << "Unable to allocate the child stack for" << executable_path;
            }

            if (pid > kPidZero)
            {
                result = OsalReturnType::kSuccess;
            }
            else
            {
                LM_LOG_ERROR() << "clone failed: Unable to create a new process. Error:" << errno_message(errno);
            }
#else
            pid = fork();

            if (pid == kPosixSuccess)
            {
                /*
                 * From this point on, only async signal safe functions can be
                 * used. `fork` only copies the current thread, so any locks
                 * which were held at that time will never be released.
                 * See `man 2 fork`.
                 */
                handleChildProcess(param, argv.data(), envp);
                result = OsalReturnType::kSuccess;
            }
            else if (pid > kPidZero)
            {
                result = OsalReturnType::kSuccess;
            }
            else
            {
                LM_LOG_ERROR() << "Fork failed: Unable to create a new process.";
            }
#endif
            if ((result == OsalReturnType::kSuccess) && block)
            {
                block->pid_ = pid;
            }
        }
        else
        {
            LM_LOG_ERROR() << "IPC socket creation failed: Unable to create the kRunning / Control Client channel.";
        }

        if (fd >= 0)
        {
            close(fd);
        }
        if (control_fd >= 0)
        {
            close(control_fd);
        }
    }
    else
    {
        LM_LOG_ERROR() << "Invalid input parameters: Ensure config and binary_name are correctly provided.";

        return result;
    }

    return result;
}

bool ProcessLauncher::setupComms(
    IpcCommsP& block,
    int& fd,
    int& control_fd,
    const configuration::ComponentConfig& config)
{
    // Map application type to CommsType for backward compatibility
    CommsType comms_type = CommsType::kReporting;
    switch (config.component_properties.application_profile.application_type)
    {
        case configuration::ApplicationType::StateManager:
            comms_type = CommsType::kControlClient;
            break;
        case configuration::ApplicationType::Native:
            comms_type = CommsType::kNoComms;
            break;
        case configuration::ApplicationType::Reporting:
        case configuration::ApplicationType::ReportingAndSupervised:
        default:
            comms_type = CommsType::kReporting;
            break;
    }

    block = IpcCommsSync::create(comms_type, fd, control_fd);
    if (!block)
    {
        LM_LOG_ERROR() << "IPC socket creation failed for" << config.name << ":" << errno_message(errno);
        return false;
    }

    return true;
}

/// @details The implementation should be async signal safe.
OsalReturnType ProcessLauncher::setSchedulingAndSecurity(const configuration::Sandbox& config)
{
    OsalReturnType retval = OsalReturnType::kSuccess;

    // Set process group id to be equal to the pid
    if (0 != setpgid(0, getpid()))
    {
        static_cast<void>(signal_safe_log_errno(errno, "setpgid() failed"));
        retval = OsalReturnType::kFail;
    }
    // Set scheduling policy with sched_setscheduler
    sched_param sch_param{};

    sch_param.sched_priority = config.scheduling_priority;

    if (sch_param.sched_priority < sched_get_priority_min(config.scheduling_policy))
    {
        static_cast<void>(signal_safe_log(
            "Scheduling priority ",
            sch_param.sched_priority,
            " is below minimum for policy ",
            config.scheduling_policy,
            ", setting to minimum"));
        sch_param.sched_priority = sched_get_priority_min(config.scheduling_policy);
    }
    else if (sch_param.sched_priority > sched_get_priority_max(config.scheduling_policy))
    {
        static_cast<void>(signal_safe_log(
            "Scheduling priority ",
            sch_param.sched_priority,
            " is above maximum for policy ",
            config.scheduling_policy,
            ", setting to maximum"));
        sch_param.sched_priority = sched_get_priority_max(config.scheduling_policy);
    }

#if defined(__linux__)
    // lisa-libc (musl) implements sched_setscheduler() as a stub that always fails with ENOSYS, which
    // made every child exit before execve(). The raw syscall (119) is allowed for HI applications and,
    // in the single-threaded child, has the intended per-process effect.
    const long scheduler_result = ::syscall(SYS_sched_setscheduler, 0, config.scheduling_policy, &sch_param);
#else
    const int scheduler_result = sched_setscheduler(0, config.scheduling_policy, &sch_param);
#endif

    if (-1 == scheduler_result)
    {
        static_cast<void>(signal_safe_log_errno(errno, "sched_setscheduler() failed"));
        retval = OsalReturnType::kFail;
    }

    // Set core affinity using OS specific functionality in osal - not in new config, skip
    // if (-1 == osal::setaffinity(0))
    // {
    //     static_cast<void>(signal_safe_log_errno(errno, "setaffinity failed"));
    //     retval = OsalReturnType::kFail;
    // }

    // Set group ID
    if (-1 == setgid(config.gid))
    {
        static_cast<void>(signal_safe_log_errno(errno, "setgid(", config.gid, ") failed"));
        retval = OsalReturnType::kFail;
    }
    // Set supplementary group ids
    size_t supplementary_gids_number = config.supplementary_group_ids.size();

    // Note: the type of the first parameter of setgroups() differs in Linux and QNX, so we use osal
    if (supplementary_gids_number > 0 &&
        -1 == osal::setgroups(supplementary_gids_number, config.supplementary_group_ids.data()))
    {
        static_cast<void>(signal_safe_log_errno(errno, "setgroups() failed"));
        retval = OsalReturnType::kFail;
    }

    // Set user ID
    if (-1 == setuid(config.uid))
    {
        static_cast<void>(signal_safe_log_errno(errno, "setuid(", config.uid, ") failed"));
        retval = OsalReturnType::kFail;
    }

    return retval;
}

/// @details The implementation should be async signal safe.
void ProcessLauncher::handleChildProcess(ChildProcessConfig& param, const char* const* argv, char* const* envp)
{
    handleComms(param);

    if (OsalReturnType::kSuccess != setSchedulingAndSecurity(param.config.deployment_config.sandbox))
    {
        sysexit(EXIT_FAILURE);
    }

    changeCurrentWorkingDirectory(param.config.deployment_config);
    implementMemoryResourceLimits(param.config.deployment_config.sandbox);
    changeSecurityPolicy(param.config.deployment_config.sandbox);

    // launch_manager blocks its termination signals in all threads and polls them instead of
    // installing handlers (see ProcessGroupManager::blockTerminationSignals()). The signal mask
    // survives execve(), so start the application with an empty mask, as it would have had before.
    sigset_t no_signals;
    static_cast<void>(sigemptyset(&no_signals));
    static_cast<void>(sigprocmask(SIG_SETMASK, &no_signals, nullptr));

    // Finally, execute the process, passing all the arguments and environment variables

    // RULECHECKER_comment(1, 1, check_pointer_qualifier_cast_const, "Remove const for standard library with char type
    // arguments.", true);
    if (-1 == execve(argv[0], const_cast<char* const*>(argv), envp))
    {
        static_cast<void>(signal_safe_log_errno(errno, "execve failed: Unable to execute the ", argv[0], " app."));
        sysexit(EXIT_FAILURE);
    }
}

OsalReturnType ProcessLauncher::requestTermination(ProcessID pid)
{
    LM_LOG_DEBUG() << "Request termination received for" << pid;

    OsalReturnType result = OsalReturnType::kFail;

    if (pid > kPidZero)
    {
        if (kill(pid, SIGTERM) == kPosixSuccess)
        {
            result = OsalReturnType::kSuccess;
        }
        else
        {
            LM_LOG_ERROR() << "SIGTERM failed: Unable to send SIGTERM to process ID" << pid
                           << ". Error:" << errno_message(errno);
        }
    }
    else
    {
        LM_LOG_ERROR() << "Invalid process ID: The process ID" << pid << "is invalid.";
    }

    return result;
}

OsalReturnType ProcessLauncher::forceTermination(ProcessID pid)
{
    LM_LOG_DEBUG() << "Forced termination received for pid" << pid;

    OsalReturnType result = OsalReturnType::kFail;

    if (pid > kPidZero)
    {
        if (kill(pid, SIGKILL) == kPosixSuccess)
        {
            result = OsalReturnType::kSuccess;
        }
        else if (errno == ESRCH)
        {
            LM_LOG_WARN() << "SIGKILL failed: Process is already gone (ESRCH) for process ID" << pid;
        }
        else
        {
            LM_LOG_FATAL() << "SIGKILL failed: Unable to send SIGKILL to process ID" << pid;
        }
    }
    else
    {
        LM_LOG_ERROR() << "Invalid process ID: The process ID" << pid << "is invalid.";
    }

    return result;
}

OsalReturnType ProcessLauncher::waitForTermination(osal::ProcessID& pid, int32_t& status)
{
    int32_t wait_status;
    osal::OsalReturnType result = osal::OsalReturnType::kFail;

    pid_t terminated_pid = wait(&wait_status);

    if (terminated_pid > 0)
    {
        result = osal::OsalReturnType::kSuccess;
        pid = terminated_pid;
        status = wait_status;
    }
    else
    {
        /// exiting with pid == 0 is perfectly normal behaviour when all process groups are in the Off state.
        LM_LOG_DEBUG() << "wait failed: Unable to wait for any child process to terminate. Error:"
                       << errno_message(errno);
    }

    return result;
}

OsalReturnType ProcessLauncher::ignoreRunning(IpcCommsP sync)
{
    if (!sync)
    {
        LM_LOG_ERROR() << "Invalid IPC channel: The IPC channel pointer is null.";
        return OsalReturnType::kFail;
    }

    // Pre-acknowledge, so that a later kRunning report of the child does not block.
    IpcMessage ack{};
    ack.type = IpcMessageType::kRunningAck;
    if (!ipc::sendMessage(sync->fd_, ack))
    {
        LM_LOG_ERROR() << "Sending kRunning acknowledgement failed:" << errno_message(errno);
        return OsalReturnType::kFail;
    }
    return OsalReturnType::kSuccess;
}

OsalReturnType ProcessLauncher::waitForkRunning(IpcCommsP sync, std::chrono::milliseconds timeout)
{
    if (!sync)
    {
        LM_LOG_ERROR() << "Invalid IPC channel: The IPC channel pointer is null.";
        return OsalReturnType::kFail;
    }

    using Clock = score::cpp::compat::steady_clock;
    const auto deadline = Clock::now() + timeout;

    // Reports from other processes that inherited the socket (e.g. forked grandchildren) are rejected,
    // and the wait goes on for the process Launch Manager started.
    while (true)
    {
        const auto remaining =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::max(deadline - Clock::now(), Clock::duration{}));
        IpcMessage msg{};
        const auto received = ipc::receiveMessage(sync->fd_, msg, remaining, &sync->cancelled_);
        if (received != IpcReceiveResult::kOk)
        {
            if (received != IpcReceiveResult::kCancelled)
            {
                LM_LOG_ERROR() << "No kRunning report from pid" << sync->pid_ << "within the specified timeout.";
            }
            return OsalReturnType::kFail;
        }
        if (msg.type != IpcMessageType::kRunning)
        {
            continue;
        }

        const bool valid = msg.pid == sync->pid_;
        IpcMessage reply{};
        reply.type = valid ? IpcMessageType::kRunningAck : IpcMessageType::kRunningNack;
        if (!ipc::sendMessage(sync->fd_, reply))
        {
            LM_LOG_ERROR() << "Sending kRunning acknowledgement failed:" << errno_message(errno);
            return OsalReturnType::kFail;
        }
        if (valid)
        {
            break;
        }
        LM_LOG_WARN() << "Rejected kRunning report from pid" << msg.pid << ", expected pid" << sync->pid_;
    }

    IpcMessage done{};
    const auto received = ipc::receiveMessage(sync->fd_, done, std::chrono::milliseconds(100), &sync->cancelled_);
    return ((received == IpcReceiveResult::kOk) && (done.type == IpcMessageType::kRunningDone))
               ? OsalReturnType::kSuccess
               : OsalReturnType::kFail;
}

OsalReturnType ProcessLauncher::pollForkRunning(IpcCommsP sync)
{
    if (!sync)
    {
        LM_LOG_ERROR() << "Invalid IPC channel: The IPC channel pointer is null.";
        return OsalReturnType::kFail;
    }

    // Polled once per main loop cycle, so the kRunningDone deadline is larger than in waitForkRunning().
    constexpr std::chrono::milliseconds kDoneTimeout{500};
    using Clock = score::cpp::compat::steady_clock;
    const auto now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();

    IpcMessage msg{};
    while (true)
    {
        const auto received = ipc::receiveMessage(sync->fd_, msg, std::chrono::milliseconds{0});
        if (received == IpcReceiveResult::kTimeout)
        {
            if (sync->running_acked_ && (now_ns >= sync->done_deadline_ns_))
            {
                LM_LOG_ERROR() << "No kRunning completion from pid" << sync->pid_;
                return OsalReturnType::kFail;
            }
            return OsalReturnType::kTimeout;
        }
        if (received != IpcReceiveResult::kOk)
        {
            return OsalReturnType::kFail;
        }

        if (sync->running_acked_)
        {
            if (msg.type == IpcMessageType::kRunningDone)
            {
                return OsalReturnType::kSuccess;
            }
            continue;
        }
        if (msg.type != IpcMessageType::kRunning)
        {
            continue;
        }

        // Reports from other processes that inherited the socket (e.g. forked grandchildren) are rejected.
        const bool valid = msg.pid == sync->pid_;
        IpcMessage reply{};
        reply.type = valid ? IpcMessageType::kRunningAck : IpcMessageType::kRunningNack;
        if (!ipc::sendMessage(sync->fd_, reply))
        {
            LM_LOG_ERROR() << "Sending kRunning acknowledgement failed:" << errno_message(errno);
            return OsalReturnType::kFail;
        }
        if (!valid)
        {
            LM_LOG_WARN() << "Rejected kRunning report from pid" << msg.pid << ", expected pid" << sync->pid_;
            continue;
        }
        sync->running_acked_ = true;
        sync->done_deadline_ns_ = now_ns + std::chrono::nanoseconds{kDoneTimeout}.count();
    }
}

}  // namespace score::mw::lifecycle::internal::osal
