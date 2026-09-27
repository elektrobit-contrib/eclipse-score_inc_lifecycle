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

#ifndef THREAD_POOL_HPP_INCLUDED
#define THREAD_POOL_HPP_INCLUDED

#include "score/mw/launch_manager/common/concurrency/mpmc_concurrent_queue.hpp"
#include "score/mw/launch_manager/common/constants.hpp"
#include "score/mw/launch_manager/common/log.hpp"
#include "score/mw/launch_manager/process_group_manager/details/icomponent_controller.hpp"
#include <memory>
#include <vector>

#include <score/thread_compat.hpp>

namespace score::mw::lifecycle::internal
{

/// @brief Executes jobs from a queue on the calling thread.
/// @details EB corbos Linux for Safety Applications (HI application) PoC: this used to be a pool of worker
/// threads. HI applications cannot create threads (MoniLisa rejects the kernel's tid writes of
/// pthread_create()), so poll() is called from the Launch Manager main loop instead. Jobs must not block:
/// components report long-running work through IComponent::operationPending() and the controller's poll().
/// @tparam T The type of the jobs in the queue.
template <class T>
class ThreadPool final
{
    using Queue = MPMCConcurrentQueue<std::optional<T>, static_cast<std::size_t>(ProcessLimits::kMaxProcesses)>;

  public:
    /// @param queue The MpmcQueue from which jobs are taken.
    /// @param num_threads Unused, kept for interface compatibility.
    /// @param component_controller_ The controller to delegate work to.
    ThreadPool(std::shared_ptr<Queue> queue, uint32_t num_threads, IComponentController& component_controller)
        : the_job_queue_(queue), component_controller_(component_controller)
    {
        static_cast<void>(num_threads);
    }

    ~ThreadPool() = default;

    // Rule of five
    /// @brief Copy constructor is deleted to prevent copying.
    ThreadPool(const ThreadPool&) = delete;

    /// @brief Copy assignment operator is deleted to prevent copying.
    ThreadPool& operator=(const ThreadPool&) = delete;

    /// @brief Move constructor is deleted to prevent moving.
    ThreadPool(ThreadPool&&) = delete;

    /// @brief Move assignment operator is deleted to prevent moving.
    ThreadPool& operator=(ThreadPool&&) = delete;

    /// @brief No more jobs are executed after this call.
    void stop()
    {
        stopped_ = true;
        static_cast<void>(the_job_queue_->stop());
    }

    /// @brief Starts all queued jobs, then advances the jobs that are still in progress.
    void poll()
    {
        while (!stopped_)
        {
            auto job = the_job_queue_->tryPop();
            if (!job)
            {
                if ((job.error() != ConcurrencyErrc::kTimeout) && (job.error() != ConcurrencyErrc::kStopped))
                {
                    LM_LOG_ERROR() << "Got an error getting a job: " << job.error();
                }
                break;
            }
            component_controller_.doWork(std::move(**job));
        }
        if (!stopped_)
        {
            component_controller_.poll();
        }
    }

  private:
    /// @brief The queue from which jobs are taken.
    std::shared_ptr<Queue> the_job_queue_{};

    IComponentController& component_controller_;

    bool stopped_{false};
};

}  // namespace score::mw::lifecycle::internal

#endif  // THREAD_POOL_HPP_INCLUDED
