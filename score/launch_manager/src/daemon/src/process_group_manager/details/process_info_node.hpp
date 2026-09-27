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

#ifndef _INCLUDED_PROCESSINFONODE_
#define _INCLUDED_PROCESSINFONODE_

#include "score/launch_manager/src/daemon/src/configuration/component_config.hpp"
#include "score/mw/launch_manager/alive_monitor/ialive_supervision_handle.hpp"
#include "score/mw/launch_manager/configuration/component_config.hpp"
#include "score/mw/launch_manager/control/control_client_channel.hpp"
#include "score/mw/launch_manager/osal/semaphore.hpp"
#include "score/mw/launch_manager/process_group_manager/details/icomponent.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process_handling.hpp"
#include "score/mw/launch_manager/process_group_manager/details/safe_process_map.hpp"
#include "score/mw/launch_manager/process_group_manager/process_state.hpp"
#include <score/stop_token.hpp>
#include <score/thread_compat.hpp>
#include <atomic>
#include <chrono>
#include <mutex>

namespace score::mw::lifecycle::internal
{

/// @brief Represents both a process and a component in the graph.
/// @details A ProcessInfoNode is a node in the dependency graph that represents an OS process and its associated
/// component. It manages the lifecycle of the process, including activation, deactivation, and state reporting. The
/// node tracks the process's PID, status, and state, and provides methods to activate or deactivate the process, as
/// well as to report its completion or error state. At the same time it implements the IComponent interface, allowing
/// it to be treated as a component in the graph's transition engine.
/// @note A Component and a Process have distinct state machines. The component may be in kActive state while the
/// process is in kTerminated state, for example, if the process self-terminates after reaching its ready condition.
///       In the future, this class shall be split up to properly separate Component and Process lifecycle.
class ProcessInfoNode final : public IComponent
{
    /// @brief Enum representing different outcomes of a termination.
    enum class TeminationResult : uint8_t
    {
        /// @brief Since the last startup, the process has not terminated.
        kNone,
        /// @brief The last termination was acceptable.
        kOk,
        /// @brief The last termination was invalid/unexpected.
        kError,
    };

  public:
    /// @brief Constructs a ProcessInfoNode.
    /// @param config Configuration for the OS process.
    /// @param process_handling The interfaces used to start, stop and report on the OS process.
    ProcessInfoNode(configuration::ComponentConfig&& config, ProcessHandling process_handling);

    /// @brief Explicit move constructor required due to atomics. PIN must be moveable to exist in the graph
    ProcessInfoNode(ProcessInfoNode&& other) noexcept
        : has_semaphore_(other.has_semaphore_.load()),
          pid_(other.pid_),
          exit_code_(other.exit_code_.load()),
          process_state_(other.process_state_.load()),
          reached_ready_(other.reached_ready_.load()),
          config_(std::move(other.config_)),
          control_client_channel_(std::move(other.control_client_channel_)),
          sync_(std::move(other.sync_)),
          process_handling_(std::move(other.process_handling_)),
          supervision_handle_(std::move(other.supervision_handle_)),
          identifier_(other.identifier_)
    {
    }

    ProcessInfoNode(const ProcessInfoNode& other) = delete;
    ProcessInfoNode& operator=(const ProcessInfoNode& other) = delete;
    ProcessInfoNode& operator=(ProcessInfoNode&& other) = delete;
    ~ProcessInfoNode() = default;

    [[nodiscard]] IdentifierHash getIdentifier() const override;

    RequestResult activate(score::cpp::stop_token stop_token) override;

    RequestResult deactivate(score::cpp::stop_token stop_token) override;

    RequestResult tryHandleTermination(int32_t process_status) override;

    [[nodiscard]] bool active() const override;

    [[nodiscard]] bool operationPending() const override;

    RequestResult continueOperation() override;

    /// @return The OS process ID, or zero if the process has never been started.
    [[nodiscard]] osal::ProcessID getPid() const;

    /// @return The current state of this process.
    [[nodiscard]] score::mw::lifecycle::ProcessState getState() const;

    /// @return The configured shutdown_timeout for this process, or zero
    std::chrono::milliseconds getTerminationTimeout() const;

    /// @return The ControlClientChannel for this process, or nullptr if none exists.
    [[nodiscard]] ControlClientChannelP getControlClientChannel() const;

  private:
    /// @brief Given that an error has occurred after the process has reached state @p state_reached, return an error
    /// indicating whether this was an error before the ready condition was satisfied, or after.
    ComponentError getErrorAfterState(ProcessState state_reached) const;

    /// @brief Returns true if the process is configured to report kRunning
    bool isReporting() const;

    /// @brief Returns true if the process is configured to report to alive monitor
    bool isSupervised() const;

    /// @brief Atomically transitions to new_state if the transition is valid. For reporting
    /// processes, also notifies the platform health manager of the state change.
    /// @param new_state The desired process state.
    /// @return True if the state was changed, false if the transition was not valid.
    bool setState(score::mw::lifecycle::ProcessState new_state);

    /// @brief Helper method to post on the semaphore waiting for kRunning if it exists
    void unblockSync();

    /// @brief If this process is successfully configured to report to alive monitor, return the current time
    [[nodiscard]] std::optional<timespec> getTimeForAliveState() const;

    /// @brief Get the request result corresponding to the new state reached. For example, if the ready state is
    /// terminated, the function will only return kSuccess if the new state is kTerminated.
    /// @return Success if the ready condition is satisfied and completion is not already reported, an error if the
    /// state is unrecoverable, waiting otherwise.
    RequestResult tryReportCompletion(score::mw::lifecycle::ProcessState new_state);

    /// @return The provided error if the result has not been reported yet. A waiting result otherwise.
    RequestResult tryReportError(ComponentError error);

    /// @return Success state if success has not been returned yet, waiting result otherwise.
    RequestResult tryReportSuccess();

    // HI application PoC: Launch Manager is single-threaded (HI applications cannot create threads), so
    // starting and stopping a process no longer blocks. activate()/deactivate() begin the operation and
    // continueOperation() advances it once per main loop cycle.

    /// @brief Operation in progress, see continueOperation().
    enum class Operation : std::uint8_t
    {
        kNone,
        kWaitingForRunning,     ///< waiting for the kRunning handshake until deadline_
        kWaitingForFile,        ///< waiting for the ready file, checked at next_check_, until deadline_
        kTerminatingForRetry,   ///< startup timed out; terminating before the next start attempt
        kTerminating,           ///< deactivation
    };

    enum class ReadyCheck : std::uint8_t
    {
        kPending,
        kMet,
        kNotMet,
    };

    using Clock = score::cpp::compat::steady_clock;

    /// @brief Starts the OS process, retrying up to attempts_left_ times on failure.
    /// @return The activation result, or kWaiting with operation_ set if the start has to wait.
    RequestResult runStartAttempts();

    /// @brief Records a failed start attempt that may be retried.
    void recordAttemptFailure(ComponentError error);

    /// @brief Final result of the start attempts.
    RequestResult concludeStart();

    /// @brief Begins waiting for the ready condition after the process was started.
    RequestResult beginReadyWait();

    /// @brief Checks the ready condition once and concludes the attempt if it is decided.
    RequestResult continueReadyWait();

    /// @brief Non-blocking check of the ready condition.
    ReadyCheck checkReady();

    /// @brief Concludes a start attempt once the ready condition is decided.
    RequestResult onReadyChecked(ReadyCheck check);

    /// @brief Adds the activation side effects once the activation result is final.
    RequestResult finishActivation(RequestResult result);

    /// @brief Sends SIGTERM if the process can be terminated.
    /// @return True if termination is in progress and pollTermination() has to be called.
    bool beginTermination();

    /// @brief Escalates to SIGKILL after the timeouts.
    /// @return True once the process has terminated (or cannot be signalled any more).
    bool pollTermination();

    /// @brief Handles the case where the process exited before the map insertion completed.
    /// @returns success only for self-terminating, non-reporting processes with exit status 0.
    score::cpp::expected_blank<ComponentError> handleProcessAlreadyTerminated();

    /// @brief Logs that the process has reached the running state.
    void handleProcessRunning();

    /// @brief Creates the ControlClientChannel from the process's IPC comms handle.
    void setupControlClientChannel();

    /// @brief The operation in progress
    Operation operation_{Operation::kNone};

    /// @brief Start attempts left in the current activation
    std::uint8_t attempts_left_{0U};

    /// @brief Error of the last start attempt
    std::optional<ComponentError> start_error_{};

    /// @brief Start of the current activation, for logging
    Clock::time_point start_time_{};

    /// @brief Deadline of the current wait (ready condition, SIGTERM or SIGKILL)
    Clock::time_point deadline_{};

    /// @brief Next check of a ready file
    Clock::time_point next_check_{};

    /// @brief True once SIGKILL has been sent
    bool killing_{false};

    /// @brief Stop token of the current activation
    score::cpp::stop_token stop_token_{};

    /// @brief True while a requested termination is in progress
    std::atomic_bool has_semaphore_{false};

    /// @brief The process id reported by the operating system when the process was started
    osal::ProcessID pid_ = 0;

    /// @brief The status reported by the operating system when the process terminated
    std::atomic<int32_t> exit_code_{0};

    /// @brief The current state of the OS process
    std::atomic<score::mw::lifecycle::ProcessState> process_state_{score::mw::lifecycle::ProcessState::kIdle};

    /// @brief Flag indicating whether the Ready Condition has been satisfied.
    /// The flag is reset when deactivate() is called.
    std::atomic_bool reached_ready_{false};

    /// @brief Pointer to config for this process
    configuration::ComponentConfig config_;

    /// @brief Pointer to the ControlClientChannel object if it exists
    ControlClientChannelP control_client_channel_{nullptr};

    /// @brief Guards control_client_channel_ (std::atomic_load/store on shared_ptr need libc++ threads)
    mutable score::cpp::compat::mutex control_client_channel_mutex_{};

    /// @brief Pointer to the comms for this process
    osal::IpcCommsP sync_{nullptr};

    /// @brief True if we have returned a success or failure for the current activation/deactivation
    std::atomic_flag success_returned_{false};

    /// @brief The interfaces used to control a OS process.
    ProcessHandling process_handling_;

    /// @brief Interface for managing the process's alive supervision.
    std::unique_ptr<IAliveSupervisionHandle> supervision_handle_;

    /// @brief Number ot times to try run the process.
    std::uint8_t start_tries_{1U};

    /// @brief Unique hash to identify this node.
    IdentifierHash identifier_;

    /// @brief The result of the last termination since the process started.
    TeminationResult termination_result_{};
};

}  // namespace score::mw::lifecycle::internal

#endif
