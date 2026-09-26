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

#ifndef MPSC_BOUNDED_QUEUE_HPP_INCLUDED
#define MPSC_BOUNDED_QUEUE_HPP_INCLUDED

#include <chrono>
#include <cstddef>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

#include "concurrency_error_domain.hpp"
#include "score/mw/launch_manager/common/concurrency/fixed_size_queue.hpp"
#include "score/mw/launch_manager/common/concurrency/spin_mutex.hpp"

#include <score/assert.hpp>
#include <score/expected.hpp>
#include <score/thread_compat.hpp>

namespace score::mw::lifecycle::internal
{

/// @brief Fixed-capacity queue for the multi-producer / single-consumer case,
///        built on a plain lock rather than a lock-free scheme.
/// @details Unlike MPMCConcurrentQueue, T does not need to be default-constructible: slots are
///          std::optional<T>, emplaced/reset under the lock rather than pre-constructed in place.
///          EB corbos Linux for Safety Applications (HI application) PoC: the lock is a SpinMutex
///          and wait() polls instead of using std::condition_variable, because both std::mutex and
///          std::condition_variable block in the futex syscall, which MoniLisa does not allow for
///          HI applications. See spin_mutex.hpp.
/// @warning Only one thread shall call wait()/tryPop(). Multiple threads can call push() concurrently.
/// @warning push() never blocks: if the queue is full, it returns ConcurrencyErrc::kOverflow.
template <typename T>
class MpscBoundedQueue
{

  public:
    MpscBoundedQueue() = delete;

    /// @brief Constructs a MpscBoundedQueue with a fixed runtime capacity.
    /// @details If the provided size is 0, the capacity automatically falls back to 1.
    /// @param size The desired maximum number of elements.
    explicit MpscBoundedQueue(std::size_t size) : queue_((size == 0U) ? 1U : size)
    {
    }

    ~MpscBoundedQueue()
    {
        SCORE_LANGUAGE_FUTURECPP_ASSERT_MESSAGE(
            is_stopped(),
            "Call stop() and join/shut down all threads"
            "that might still call wait()/tryPop()/push() only then let the queue be destroyed.");
    };

    MpscBoundedQueue(const MpscBoundedQueue&) = delete;
    MpscBoundedQueue& operator=(const MpscBoundedQueue&) = delete;
    MpscBoundedQueue(MpscBoundedQueue&&) = delete;
    MpscBoundedQueue& operator=(MpscBoundedQueue&&) = delete;

    /// @brief Enqueues an item.
    /// @return blank on success; ConcurrencyErrc::kOverflow if the queue is full, or
    ///         ConcurrencyErrc::kStopped if the queue has been stopped.
    [[nodiscard]] score::cpp::expected_blank<ConcurrencyErrc> push(T&& item)
    {
        return push_impl(std::move(item));
    }

    [[nodiscard]] score::cpp::expected_blank<ConcurrencyErrc> push(const T& item)
    {
        return push_impl(item);
    }

    /// @brief Waits up to `timeout` for at least one item to become available.
    /// @param timeout Maximum time to wait.
    /// @return blank if an item is available (caller should drain via tryPop());
    ///         ConcurrencyErrc::kTimeout if the timeout elapsed with none available, or
    ///         ConcurrencyErrc::kStopped if the queue has been stopped.
    [[nodiscard]] score::cpp::expected_blank<ConcurrencyErrc> wait(std::chrono::milliseconds timeout)
    {
        const auto deadline = score::cpp::compat::steady_clock::now() + timeout;

        while (true)
        {
            {
                std::lock_guard lock(mutex_);
                SCORE_LANGUAGE_FUTURECPP_ASSERT_MESSAGE(
                    ensure_single_consumer(), "Only a single consumer thread is allowed.");

                if (stopped_)
                {
                    return score::cpp::make_unexpected(ConcurrencyErrc::kStopped);
                }
                if (queue_.size() > 0U)
                {
                    return {};
                }
            }

            if (score::cpp::compat::steady_clock::now() >= deadline)
            {
                return score::cpp::make_unexpected(ConcurrencyErrc::kTimeout);
            }
            score::cpp::compat::this_thread::sleep_for(kPollInterval);
        }
    }

    /// @brief Non-blocking pop. Never waits, regardless of whether the queue has been stopped, so
    ///        that anything still queued at shutdown time can still be drained.
    /// @return The next item if any is available right now, or std::nullopt if empty.
    std::optional<T> tryPop()
    {
        std::lock_guard lock(mutex_);
        SCORE_LANGUAGE_FUTURECPP_ASSERT_MESSAGE(ensure_single_consumer(), "Only a single consumer thread is allowed.");

        return queue_.tryPop();
    }

    /// @brief Permanently marks the queue stopped. A thread currently in wait() notices this on its
    ///        next poll. After this call, push() and wait() always return
    ///        ConcurrencyErrc::kStopped. tryPop() is unaffected and continues to drain any
    ///        queued items.
    void stop()
    {
        std::lock_guard lock(mutex_);
        stopped_ = true;
    }

  private:
    /// @brief Checks whether the queue is stopped
    [[nodiscard]] bool is_stopped()
    {
        std::lock_guard lock(mutex_);
        return stopped_;
    }

    /// @brief Checks whether the consumer thread id is unchanged
    [[nodiscard]] bool ensure_single_consumer()
    {
        if (consumer_thread_id_ == score::cpp::compat::thread::id{})
        {
            consumer_thread_id_ = score::cpp::compat::this_thread::get_id();
        }
        return consumer_thread_id_ == score::cpp::compat::this_thread::get_id();
    }

    template <typename U>
    [[nodiscard]] score::cpp::expected_blank<ConcurrencyErrc> push_impl(U&& item)
    {
        std::lock_guard lock(mutex_);

        if (stopped_)
        {
            return score::cpp::make_unexpected(ConcurrencyErrc::kStopped);
        }

        if (!queue_.push(std::forward<U>(item)))
        {
            return score::cpp::make_unexpected(ConcurrencyErrc::kOverflow);
        }

        return {};
    }

    /// @brief How often wait() checks the queue. Bounds the extra latency of an event.
    static constexpr std::chrono::milliseconds kPollInterval{1};

    mutable SpinMutex mutex_{};
    /// @brief Queue holding the elements.
    FixedSizeQueue<T> queue_;
    /// @brief True if the queue has been stopped, false otherwise.
    bool stopped_{false};
    /// @brief Consumer thread id.
    score::cpp::compat::thread::id consumer_thread_id_{};
};

}  // namespace score::mw::lifecycle::internal

#endif  // MPSC_BOUNDED_QUEUE_HPP_INCLUDED
