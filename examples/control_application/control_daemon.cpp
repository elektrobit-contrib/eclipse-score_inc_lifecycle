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
#ifndef _GNU_SOURCE
#define _GNU_SOURCE  // struct ucred
#endif
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <score/thread_compat.hpp>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <ctime>
#include <iostream>

#include "control.hpp"
#include <score/mw/lifecycle/control_client.h>
#include <score/mw/lifecycle/report_running.h>

namespace
{

// HI apps must not use signal handlers, so SIGINT/SIGTERM stay blocked and are polled here.
bool exitRequested(const sigset_t& exit_signals)
{
    const timespec no_wait{0, 0};
    return sigtimedwait(&exit_signals, nullptr, &no_wait) > 0;
}

int createControlSocket()
{
    const int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0)
    {
        return -1;
    }
    sockaddr_un address{};
    const socklen_t address_length = makeControlSocketAddress(address);
    if ((bind(fd, reinterpret_cast<const sockaddr*>(&address), address_length) != 0) || (listen(fd, 4) != 0))
    {
        const int error = errno;
        static_cast<void>(close(fd));
        errno = error;
        return -1;
    }
    return fd;
}

// Abstract sockets have no file permissions, so only root and the daemon's own user are accepted.
bool receiveRequest(const int listen_fd, RunTargetInfo& info)
{
    const int fd = accept4(listen_fd, nullptr, nullptr, SOCK_CLOEXEC);
    if (fd < 0)
    {
        return false;
    }

    bool received = false;
    ucred peer{};
    socklen_t peer_length = sizeof(peer);
    if ((getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &peer_length) != 0) ||
        ((peer.uid != 0U) && (peer.uid != geteuid())))
    {
        std::cerr << "Rejected control request from uid " << peer.uid << std::endl;
    }
    else
    {
        pollfd poll_fd{fd, POLLIN, 0};
        timespec timeout{1, 0};
        if ((ppoll(&poll_fd, 1U, &timeout, nullptr) == 1) && (recv(fd, &info, sizeof(info), MSG_DONTWAIT) > 0))
        {
            info.runTargetName[sizeof(info.runTargetName) - 1U] = '\0';
            received = true;
        }
    }
    static_cast<void>(close(fd));
    return received;
}

}  // namespace

int main()
{
    sigset_t exit_signals{};
    static_cast<void>(sigemptyset(&exit_signals));
    static_cast<void>(sigaddset(&exit_signals, SIGINT));
    static_cast<void>(sigaddset(&exit_signals, SIGTERM));
    static_cast<void>(sigprocmask(SIG_BLOCK, &exit_signals, nullptr));

    score::mw::lifecycle::report_running();

    // A previous instance may still hold the socket name while it is exiting, so retry for a while.
    constexpr auto kCreateRetryInterval = std::chrono::milliseconds(100);
    constexpr int kCreateMaxAttempts = 100;
    int listen_fd = -1;
    int create_error = 0;
    for (int attempt = 1; attempt <= kCreateMaxAttempts; ++attempt)
    {
        listen_fd = createControlSocket();
        if (listen_fd >= 0)
        {
            break;
        }
        create_error = errno;
        if (exitRequested(exit_signals))
        {
            return EXIT_SUCCESS;
        }
        score::cpp::compat::this_thread::sleep_for(kCreateRetryInterval);
    }
    if (listen_fd < 0)
    {
        std::cerr << "Could not create control socket (" << std::strerror(create_error) << ")" << std::endl;
        return EXIT_FAILURE;
    }

    score::mw::lifecycle::ControlClient client;

    score::safecpp::Scope<> scope{};
    while (!exitRequested(exit_signals))
    {
        // Without threads there is no response thread; this runs the Then() callbacks below.
        client.PollResponses();

        RunTargetInfo info{};
        if (receiveRequest(listen_fd, info))
        {

            std::string runTargetName{info.runTargetName};
            std::cout << "Activating Run Target: " << runTargetName << std::endl;
            client.ActivateRunTarget(runTargetName).Then({scope, [runTargetName](auto& result) noexcept {
                                                              if (!result)
                                                              {
                                                                  std::cerr << "Activating Run Target " << runTargetName
                                                                            << " failed with error: "
                                                                            << result.error().Message() << std::endl;
                                                              }
                                                              else
                                                              {
                                                                  std::cout << "Activating Run Target " << runTargetName
                                                                            << " succeeded" << std::endl;
                                                              }
                                                          }});
        }

        score::cpp::compat::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    static_cast<void>(close(listen_fd));
    return EXIT_SUCCESS;
}
