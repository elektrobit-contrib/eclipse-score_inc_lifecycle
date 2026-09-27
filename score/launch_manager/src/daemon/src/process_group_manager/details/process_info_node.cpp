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

#include "process_info_node.hpp"
#include "score/launch_manager/src/daemon/src/configuration/component_config.hpp"
#include "score/mw/launch_manager/common/log.hpp"
#include "score/mw/launch_manager/osal/ifile_waiter.hpp"
#include "score/mw/launch_manager/osal/ipc_comms.hpp"
#include "score/mw/launch_manager/process_group_manager/details/safe_process_map.hpp"
#include <score/assert.hpp>
#include <score/thread_compat.hpp>
#include <unistd.h>
#include <cstring>

namespace score::mw::lifecycle::internal
{

ProcessInfoNode::ProcessInfoNode(configuration::ComponentConfig&& config, ProcessHandling process_handling)
    : has_semaphore_(false),
      pid_(0),
      exit_code_(0),
      config_(std::move(config)),
      process_handling_(std::move(process_handling)),
      identifier_(config_.name)
{
    if (config_.deployment_config.ready_recovery_action.has_value())
    {
        start_tries_ = config_.deployment_config.ready_recovery_action->number_of_attempts + 1;
    }

    const configuration::ApplicationProfile& app_profile = config_.component_properties.application_profile;

    if (app_profile.application_type == configuration::ApplicationType::ReportingAndSupervised)
    {
        SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG_MESSAGE(
            app_profile.alive_supervision.has_value(), "Supervised process did not have alive supervision config");
        const uid_t uid = config_.deployment_config.sandbox.uid;

        LM_LOG_DEBUG() << "Setting up alive supervision for" << identifier_;

        supervision_handle_ = process_handling_.supervision_factory.constructSupervision(
            identifier_, uid, app_profile.alive_supervision.value());

        if (!supervision_handle_)
        {
            LM_LOG_ERROR() << "Failed to set up alive supervision for" << identifier_;
        }
        else
        {
            LM_LOG_DEBUG() << "Successfully set up alive supervision for" << identifier_;
        }

        config_.deployment_config.environmental_variables.add(
            "LCM_ALIVE_INTERFACE_PATH", supervision_handle_->getConnectionId());
    }
}

IComponent::RequestResult ProcessInfoNode::tryReportCompletion(score::mw::lifecycle::ProcessState new_state)
{
    ProcessState desired_state;

    const auto& ready_condition = config_.component_properties.ready_condition;

    std::visit(
        [&desired_state](auto&& arg) {
            using ReadyCondT = std::decay_t<decltype(arg)>;
            if constexpr (std::is_same_v<ReadyCondT, configuration::ProcessState>)
            {
                switch (arg)
                {
                    case configuration::ProcessState::Running:
                        desired_state = ProcessState::kRunning;
                        break;
                    case configuration::ProcessState::Terminated:
                        desired_state = ProcessState::kTerminated;
                        break;
                }
            }
            else if constexpr (std::is_same_v<ReadyCondT, configuration::FileState>)
            {
                desired_state = ProcessState::kRunning;
            }
        },
        ready_condition);

    if (new_state == ProcessState::kFailed)
    {
        // Didn't reach running or startup
        return tryReportError(ComponentError::kErrorBeforeReady);
    }
    if (new_state == desired_state)
    {
        return tryReportSuccess();
    }
    return {IComponent::RequestState::kWaiting};
}

IComponent::RequestResult ProcessInfoNode::tryReportSuccess()
{
    if (!success_returned_.test_and_set())
    {
        reached_ready_.store(true);

        return {RequestState::kSuccess};
    }
    return {IComponent::RequestState::kWaiting};
}

std::optional<timespec> ProcessInfoNode::getTimeForAliveState() const
{
    if (isSupervised() && supervision_handle_)
    {
        timespec timestamp{};
        static_cast<void>(clock_gettime(CLOCK_MONOTONIC, &timestamp));
        return timestamp;
    }

    return std::nullopt;
}

IComponent::RequestResult ProcessInfoNode::tryReportError(ComponentError error)
{
    if (!success_returned_.test_and_set())
    {
        // Activation failed to reach its ready condition.
        return score::cpp::make_unexpected(error);
    }
    return {IComponent::RequestState::kWaiting};
}

bool ProcessInfoNode::setState(score::mw::lifecycle::ProcessState new_state)
{
    bool success = true;
    score::mw::lifecycle::ProcessState old_state = getState();

    if (new_state > old_state || (new_state == old_state && new_state == ProcessState::kIdle))
    {
        success = process_state_.compare_exchange_strong(old_state, new_state);
    }
    else if (
        new_state == score::mw::lifecycle::ProcessState::kIdle &&
        (old_state == score::mw::lifecycle::ProcessState::kTerminated || old_state == ProcessState::kFailed))
    {
        process_state_.store(new_state);
    }
    else
    {
        success = false;
    }

    return success;
}

void ProcessInfoNode::unblockSync()
{
    auto sync = sync_;  // take a copy as the pointer otherwise may become invalidated
    if (sync)
    {
        sync->cancelWait();
    }
}

IComponent::RequestResult ProcessInfoNode::tryHandleTermination(int32_t process_status)
{
    LM_LOG_DEBUG() << "Process" << identifier_ << "( pid" << pid_ << ") terminated with exit code" << process_status;
    exit_code_ = process_status;
    IComponent::RequestResult res = {IComponent::RequestState::kWaiting};
    ProcessState starting = ProcessState::kStarting;

    if (config_.component_properties.application_profile.is_self_terminating && process_status == 0)
    {
        termination_result_ = TeminationResult::kOk;
    }
    else
    {
        termination_result_ = TeminationResult::kError;
    }

    if (has_semaphore_.exchange(false))  // Termination was requested
    {
        // We don't care if the termination was valid, we requested it (e.g. a SIGKILL will set exit code to 9)
        setState(ProcessState::kTerminated);

        unblockSync();
    }
    else if (process_state_.compare_exchange_strong(starting, ProcessState::kTerminated))  // Process still starting
    {
        // In this case, we can't return anything because any definite result given here would invalidate startup
        // recovery actions
        unblockSync();
    }
    else  // This is a termination during normal execution
    {
        setState(ProcessState::kTerminated);

        if (termination_result_ == TeminationResult::kOk)
        {
            res = tryReportCompletion(ProcessState::kTerminated);
        }
        else
        {
            LM_LOG_WARN() << "unexpected termination of process" << identifier_ << "( pid" << pid_ << "exit code"
                          << exit_code_ << ")";
            res = score::cpp::make_unexpected(IComponent::ComponentError::kErrorAfterReady);
        }
    }

    ControlClientChannelP channel{getControlClientChannel()};
    if (channel)
    {
        channel->releaseParentMapping();
        std::lock_guard<score::cpp::compat::mutex> lock{control_client_channel_mutex_};
        control_client_channel_.reset();
    }

    return res;
}

bool ProcessInfoNode::isReporting() const
{
    return config_.component_properties.application_profile.application_type != configuration::ApplicationType::Native;
}

bool ProcessInfoNode::isSupervised() const
{
    const auto app_type = config_.component_properties.application_profile.application_type;
    return app_type == configuration::ApplicationType::ReportingAndSupervised ||
           app_type == configuration::ApplicationType::StateManager;
}

IComponent::RequestResult ProcessInfoNode::runStartAttempts()
{
    while (attempts_left_ != 0U)
    {
        attempts_left_--;

        // setState(kIdle) will fail if the state is:
        // - Starting: this would mean we did not set state to kFailed on failure or exit when we successfully launched
        SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG_MESSAGE(getState() != ProcessState::kStarting, "Process state is invalid");
        // - Running: we should already have exited the loop
        SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG_MESSAGE(
            getState() != ProcessState::kRunning, "Restart attempted even though process is running");
        // - Terminating: A termination is in progress (allowed)
        if (!setState(score::mw::lifecycle::ProcessState::kIdle))
        {
            LM_LOG_WARN() << "Starting process" << this << "failed: termination in progress";
            start_error_ = ComponentError::kErrorBeforeReady;
            return concludeStart();
        }

        pid_ = 0;
        exit_code_ = 0;
        start_error_.reset();
        termination_result_ = TeminationResult::kNone;
        static_cast<void>(setState(score::mw::lifecycle::ProcessState::kStarting));  // Cannot fail by design

        if (osal::OsalReturnType::kSuccess != process_handling_.process_interface_->startProcess(pid_, sync_, config_))
        {
            setState(score::mw::lifecycle::ProcessState::kFailed);
            start_error_ = ComponentError::kErrorBeforeReady;
            return concludeStart();
        }

        LM_LOG_DEBUG() << "startProcess pid" << pid_ << "received for process:" << identifier_
                       << "( startup time:" << std::chrono::round<std::chrono::microseconds>(Clock::now() - start_time_)
                       << ")";

        if (configuration::ApplicationType::StateManager ==
            config_.component_properties.application_profile.application_type)
        {
            setupControlClientChannel();
        }

        switch (process_handling_.process_map_->insertIfNotTerminated(pid_, this))
        {
            case score::mw::lifecycle::internal::SafeProcessMapReturnType::kOk:  // Normal case, entry was put in
                                                                                 // the map, process still running
                return beginReadyWait();
            case score::mw::lifecycle::internal::SafeProcessMapReturnType::kYield:
            {
                // Process has already exited and tryHandleTermination has completed.
                const auto res = handleProcessAlreadyTerminated();
                if (res.has_value())
                {
                    return concludeStart();
                }
                recordAttemptFailure(res.error());
                break;
            }
            default:
                // really bad fatal error, should not happen, treat as a failure to set the state & kill the process
                LM_LOG_ERROR() << "Could not add PID to map!";
                static_cast<void>(process_handling_.process_interface_->forceTermination(pid_));
                setState(score::mw::lifecycle::ProcessState::kFailed);
                start_error_ = ComponentError::kErrorBeforeReady;
                return concludeStart();
        }
    }

    return concludeStart();
}

void ProcessInfoNode::recordAttemptFailure(ComponentError error)
{
    // Ordinary failure happened after the process started, e.g. kRunning timeout
    SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG_MESSAGE(
        getState() == ProcessState::kTerminated, "Process was not terminated after failed startup");
    start_error_ = error;
    sync_.reset();
}

IComponent::RequestResult ProcessInfoNode::concludeStart()
{
    LM_LOG_DEBUG() << "startProcess for process (" << config_.name << ") done, took"
                   << std::chrono::round<std::chrono::milliseconds>(Clock::now() - start_time_);

    if (start_error_.has_value())
    {
        return tryReportError(start_error_.value());
    }

    if (setState(ProcessState::kRunning))
    {
        return tryReportCompletion(ProcessState::kRunning);
    }

    // We have terminated after starting up
    SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG_MESSAGE(
        termination_result_ != TerminationResult::kNone, "setState(kRunning) failed without a termination result");
    // Assuming we have already waited for all ready conditions that require waiting, we have now started up and
    // terminated. Therefore, as long as the termination was valid, we have satisfied any running or terminated
    // condition.
    if (termination_result_ == TeminationResult::kOk)
    {
        return tryReportSuccess();
    }

    // We successfully reached kRunning, but reached kTerminated in error. This affects whether the error
    // occurred before or after reaching the ready state
    return tryReportError(getErrorAfterState(ProcessState::kRunning));
}

IComponent::ComponentError ProcessInfoNode::getErrorAfterState(ProcessState state_reached) const
{
    if (const configuration::ProcessState* state_condition =
            std::get_if<configuration::ProcessState>(&config_.component_properties.ready_condition))
    {
        if (*state_condition == configuration::ProcessState::Terminated && state_reached == ProcessState::kRunning)
        {
            return IComponent::ComponentError::kErrorBeforeReady;
        }
    }
    if (state_reached < ProcessState::kRunning)
    {
        return IComponent::ComponentError::kErrorBeforeReady;
    }
    return IComponent::ComponentError::kErrorAfterReady;
}

void ProcessInfoNode::setupControlClientChannel()
{
    // Make sure we store the control_client_channel before waiting for kRunning
    ControlClientChannelP channel{ControlClientChannel::getControlClientChannel(sync_)};
    std::lock_guard<score::cpp::compat::mutex> lock{control_client_channel_mutex_};
    control_client_channel_ = std::move(channel);
}

IComponent::RequestResult ProcessInfoNode::beginReadyWait()
{
    const auto now = Clock::now();
    deadline_ = now + std::chrono::milliseconds(config_.deployment_config.ready_timeout_ms);
    next_check_ = now;

    // req-id: comp_req__launch_man__path_condition_check
    if (std::holds_alternative<configuration::FileState>(config_.component_properties.ready_condition))
    {
        if (isReporting())
        {
            // currently we do not support multiple ready conditions so we need
            // to ignore the krunning signal.
            static_cast<void>(process_handling_.process_interface_->ignoreRunning(sync_));
        }
        operation_ = Operation::kWaitingForFile;
    }
    else if (isReporting())
    {
        operation_ = Operation::kWaitingForRunning;
    }
    else
    {
        // A native process does not report kRunning, so its exit code is the only readiness indication.
        return onReadyChecked((exit_code_ == 0) ? ReadyCheck::kMet : ReadyCheck::kNotMet);
    }

    return continueReadyWait();
}

IComponent::RequestResult ProcessInfoNode::continueReadyWait()
{
    const ReadyCheck check = checkReady();
    if (check == ReadyCheck::kPending)
    {
        return {RequestState::kWaiting};
    }
    operation_ = Operation::kNone;
    return onReadyChecked(check);
}

ProcessInfoNode::ReadyCheck ProcessInfoNode::checkReady()
{
    const auto now = Clock::now();
    const auto met_if_exit_ok = (exit_code_ == 0) ? ReadyCheck::kMet : ReadyCheck::kNotMet;

    if (operation_ == Operation::kWaitingForRunning)
    {
        const auto poll_res = process_handling_.process_interface_->pollForkRunning(sync_);
        if (poll_res == osal::OsalReturnType::kSuccess)
        {
            return met_if_exit_ok;
        }
        if ((poll_res != osal::OsalReturnType::kTimeout) || (getState() == ProcessState::kTerminated) ||
            (now >= deadline_))
        {
            return ReadyCheck::kNotMet;
        }
        return ReadyCheck::kPending;
    }

    if (now < next_check_)
    {
        return ReadyCheck::kPending;
    }
    const auto& file = std::get<configuration::FileState>(config_.component_properties.ready_condition);
    const auto wait_res = process_handling_.file_waiter_->waitForFile(
        file.file_path, file.state, std::chrono::milliseconds{0}, file.polling_interval, stop_token_);
    if (wait_res == osal::OsalReturnType::kSuccess)
    {
        return met_if_exit_ok;
    }
    if ((wait_res == osal::OsalReturnType::kTimeout) && (now < deadline_))
    {
        next_check_ = now + file.polling_interval;
        return ReadyCheck::kPending;
    }
    LM_LOG_ERROR() << "Error Waiting for file";
    return ReadyCheck::kNotMet;
}

IComponent::RequestResult ProcessInfoNode::onReadyChecked(ReadyCheck check)
{
    if (check == ReadyCheck::kMet)
    {
        handleProcessRunning();
        return concludeStart();
    }

    if (getState() == ProcessState::kTerminated)
    {
        recordAttemptFailure(ComponentError::kErrorBeforeReady);
        return runStartAttempts();
    }

    LM_LOG_WARN() << "Got kRunning timeout for process (" << identifier_ << ")";
    if (beginTermination())
    {
        operation_ = Operation::kTerminatingForRetry;
        return {RequestState::kWaiting};
    }
    recordAttemptFailure(ComponentError::kActivationTimedOut);
    return runStartAttempts();
}

score::cpp::expected_blank<IComponent::ComponentError> ProcessInfoNode::handleProcessAlreadyTerminated()
{
    // The process did start successfully, but didn't report properly.
    if (isReporting())
    {
        return score::cpp::make_unexpected(IComponent::ComponentError::kErrorBeforeReady);
    }
    // In all other cases, the process did successfully reach the running state (because pid_ was set).
    return {};
}

void ProcessInfoNode::handleProcessRunning()
{
    if (!isReporting())
    {
        LM_LOG_DEBUG() << "Considered kRunning for Non Reporting Process pid" << pid_ << "(" << identifier_ << ")";
    }
    else
    {
        LM_LOG_DEBUG() << "Got kRunning for pid" << pid_ << "(" << identifier_ << ")";
    }
}

bool ProcessInfoNode::beginTermination()
{
    LM_LOG_DEBUG() << "terminating process (" << identifier_ << ")";

    if (!setState(score::mw::lifecycle::ProcessState::kTerminating))
    {
        return false;
    }

    has_semaphore_.store(true);
    LM_LOG_DEBUG() << "Requesting termination of process pid" << pid_ << "(" << identifier_ << ")";
    if (process_handling_.process_interface_->requestTermination(pid_) == osal::OsalReturnType::kFail)
    {
        has_semaphore_.store(false);
        return false;
    }

    deadline_ = Clock::now() + std::chrono::milliseconds(config_.deployment_config.shutdown_timeout_ms);
    killing_ = false;
    return true;
}

bool ProcessInfoNode::pollTermination()
{
    // tryHandleTermination() sets kTerminated once OsHandler::poll() has reaped the process
    if (getState() == ProcessState::kTerminated)
    {
        LM_LOG_DEBUG() << "terminateProcess for process (" << identifier_ << ") done";
        return true;
    }

    const auto now = Clock::now();
    if (now < deadline_)
    {
        return false;
    }

    if (!killing_)
    {
        LM_LOG_WARN() << "Process (" << identifier_ << ") did not respond to SIGTERM, sending SIGKILL";
        killing_ = true;
    }
    else
    {
        LM_LOG_FATAL() << "Process (" << identifier_ << ") did not respond to SIGKILL!!";
    }

    if (osal::OsalReturnType::kSuccess != process_handling_.process_interface_->forceTermination(pid_))
    {
        has_semaphore_.store(false);
        return true;
    }
    deadline_ = now + score::mw::lifecycle::internal::kMaxSigKillDelay;
    return false;
}

IComponent::RequestResult ProcessInfoNode::finishActivation(RequestResult result)
{
    if (operation_ != Operation::kNone)
    {
        return {RequestState::kWaiting};
    }
    if (result.has_value())
    {
        if (auto time = getTimeForAliveState())
        {
            supervision_handle_->activateSupervision(time.value());
        }
    }
    return result;
}

IComponent::RequestResult ProcessInfoNode::activate(score::cpp::stop_token stop_token)
{
    success_returned_.clear();
    if (reached_ready_.load())
    {  // Already activated (still active — even if the process has since self-terminated),
       // nothing to do. A component is only restarted after it has been deactivated.
        return tryReportSuccess();
    }

    LM_LOG_DEBUG() << "Starting process (" << identifier_ << ") from executable" << config_.deployment_config.bin_dir
                   << "/" << config_.component_properties.binary_name;

    stop_token_ = std::move(stop_token);
    attempts_left_ = start_tries_;
    start_error_.reset();
    start_time_ = Clock::now();
    return finishActivation(runStartAttempts());
}

IComponent::RequestResult ProcessInfoNode::deactivate(score::cpp::stop_token stop_token)
{
    static_cast<void>(stop_token);  // Not yet supported

    if (operation_ != Operation::kNone)
    {
        LM_LOG_WARN() << "Deactivating process (" << identifier_ << ") while an operation is pending";
    }

    success_returned_.clear();
    reached_ready_.store(false);
    if (auto time = getTimeForAliveState())
    {
        supervision_handle_->deactivateSupervision(time.value());
    }

    if (beginTermination())
    {
        operation_ = Operation::kTerminating;
        return {RequestState::kWaiting};
    }
    setState(ProcessState::kIdle);
    return IComponent::RequestState::kSuccess;
}

bool ProcessInfoNode::operationPending() const
{
    return operation_ != Operation::kNone;
}

IComponent::RequestResult ProcessInfoNode::continueOperation()
{
    switch (operation_)
    {
        case Operation::kWaitingForRunning:
        case Operation::kWaitingForFile:
            return finishActivation(continueReadyWait());

        case Operation::kTerminatingForRetry:
            if (!pollTermination())
            {
                return {RequestState::kWaiting};
            }
            operation_ = Operation::kNone;
            recordAttemptFailure(ComponentError::kActivationTimedOut);
            return finishActivation(runStartAttempts());

        case Operation::kTerminating:
            if (!pollTermination())
            {
                return {RequestState::kWaiting};
            }
            operation_ = Operation::kNone;
            setState(ProcessState::kIdle);
            return IComponent::RequestState::kSuccess;

        case Operation::kNone:
        default:
            return {RequestState::kWaiting};
    }
}

bool ProcessInfoNode::active() const
{
    return reached_ready_.load();
}

osal::ProcessID ProcessInfoNode::getPid() const
{
    return pid_;
}

score::mw::lifecycle::ProcessState ProcessInfoNode::getState() const
{
    return process_state_.load();
}

std::chrono::milliseconds ProcessInfoNode::getTerminationTimeout() const
{
    return std::chrono::milliseconds{config_.deployment_config.shutdown_timeout_ms};
}

IdentifierHash ProcessInfoNode::getIdentifier() const
{
    return identifier_;
}

ControlClientChannelP ProcessInfoNode::getControlClientChannel() const
{
    std::lock_guard<score::cpp::compat::mutex> lock{control_client_channel_mutex_};
    return control_client_channel_;
}

}  // namespace score::mw::lifecycle::internal
