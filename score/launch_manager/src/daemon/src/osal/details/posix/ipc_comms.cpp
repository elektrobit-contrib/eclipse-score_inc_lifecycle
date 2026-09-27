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

#include "score/mw/launch_manager/osal/ipc_comms.hpp"

#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <score/thread_compat.hpp>

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <new>

namespace score::mw::lifecycle::internal::osal
{

namespace
{

constexpr std::chrono::milliseconds kCancelCheckInterval{10};

void closeFd(int& fd) noexcept
{
    if (fd >= 0)
    {
        static_cast<void>(::close(fd));
        fd = -1;
    }
}

}  // namespace

namespace ipc
{

bool createConnectedPair(int& first_fd, int& second_fd) noexcept
{
    static std::atomic_uint32_t counter{0U};

    first_fd = -1;
    second_fd = -1;

    // Abstract socket name: not visible in the file system, gone with the listening socket.
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const int name_length = std::snprintf(
        &address.sun_path[1],
        sizeof(address.sun_path) - 1U,
        "score-lm-%d-%u",
        static_cast<int>(::getpid()),
        static_cast<unsigned int>(counter.fetch_add(1U)));
    if ((name_length <= 0) || (static_cast<std::size_t>(name_length) >= (sizeof(address.sun_path) - 1U)))
    {
        return false;
    }
    const auto address_length =
        static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + 1U + static_cast<std::size_t>(name_length));

    int listener = ::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (listener < 0)
    {
        return false;
    }

    bool success = (::bind(listener, reinterpret_cast<const sockaddr*>(&address), address_length) == 0) &&
                   (::listen(listener, 1) == 0);
    if (success)
    {
        first_fd = ::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
        // An AF_UNIX connect() completes as soon as the connection is queued, so accept() cannot block here.
        success =
            (first_fd >= 0) && (::connect(first_fd, reinterpret_cast<const sockaddr*>(&address), address_length) == 0);
    }
    if (success)
    {
        second_fd = ::accept4(listener, nullptr, nullptr, SOCK_CLOEXEC);
        success = second_fd >= 0;
    }

    closeFd(listener);
    if (!success)
    {
        closeFd(first_fd);
        closeFd(second_fd);
    }
    return success;
}

bool sendMessage(int fd, const IpcMessage& msg) noexcept
{
    ssize_t sent{};
    do
    {
        sent = ::send(fd, &msg, sizeof(msg), MSG_DONTWAIT | MSG_NOSIGNAL);
    } while ((sent < 0) && (errno == EINTR));

    return sent == static_cast<ssize_t>(sizeof(msg));
}

IpcReceiveResult
receiveMessage(int fd, IpcMessage& msg, std::chrono::milliseconds timeout, const std::atomic_bool* cancel) noexcept
{
    using Clock = score::cpp::compat::steady_clock;
    const auto deadline = Clock::now() + timeout;

    while (true)
    {
        if ((cancel != nullptr) && cancel->load())
        {
            return IpcReceiveResult::kCancelled;
        }

        const ssize_t received = ::recv(fd, &msg, sizeof(msg), MSG_DONTWAIT);
        if (received == static_cast<ssize_t>(sizeof(msg)))
        {
            return IpcReceiveResult::kOk;
        }
        if (received == 0)
        {
            return IpcReceiveResult::kClosed;
        }
        if (received > 0)
        {
            return IpcReceiveResult::kError;  // truncated or foreign datagram
        }
        if ((errno != EAGAIN) && (errno != EWOULDBLOCK) && (errno != EINTR))
        {
            return IpcReceiveResult::kError;
        }

        const auto now = Clock::now();
        if (now >= deadline)
        {
            return IpcReceiveResult::kTimeout;
        }

        auto wait = std::chrono::ceil<std::chrono::milliseconds>(deadline - now);
        if (cancel != nullptr)
        {
            wait = std::min(wait, kCancelCheckInterval);
        }

        pollfd poll_fd{fd, POLLIN, 0};
        static_cast<void>(::poll(&poll_fd, 1U, static_cast<int>(wait.count())));
    }
}

bool isSocket(int fd) noexcept
{
    struct stat stats{};
    return (::fstat(fd, &stats) == 0) && S_ISSOCK(stats.st_mode);
}

}  // namespace ipc

IpcCommsP IpcCommsSync::create(CommsType comms_type, int& child_fd, int& child_control_fd) noexcept
{
    child_fd = -1;
    child_control_fd = -1;

    IpcCommsP comms{new (std::nothrow) IpcCommsSync{}};
    if (!comms)
    {
        return nullptr;
    }
    comms->comms_type_ = comms_type;

    if (!ipc::createConnectedPair(comms->fd_, child_fd))
    {
        return nullptr;
    }

    if ((comms_type == CommsType::kControlClient) && !ipc::createConnectedPair(comms->control_fd_, child_control_fd))
    {
        closeFd(child_fd);
        return nullptr;
    }

    return comms;
}

IpcCommsSync::~IpcCommsSync()
{
    closeFd(fd_);
    closeFd(control_fd_);
}

}  // namespace score::mw::lifecycle::internal::osal
