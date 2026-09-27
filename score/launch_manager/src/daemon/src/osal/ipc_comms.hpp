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

#ifndef OSAL_IPC_COMMS_HPP_INCLUDED
#define OSAL_IPC_COMMS_HPP_INCLUDED

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>

#include "return_types.hpp"

// EB corbos Linux for Safety Applications (HI application) PoC: Launch Manager and its children used to
// share semaphores and message slots in writable MAP_SHARED memory. MoniLisa forbids writable memory
// shared by an HI process ("Safemem: writable shared process memory page not allowed"), so the same
// handshakes now run as fixed-size messages over connected AF_UNIX SOCK_SEQPACKET sockets.
// socketpair(), sendmsg() and recvmsg() are not allowed; socket/bind/listen/connect/accept4,
// sendto/recvfrom and ppoll are.

namespace score::mw::lifecycle::internal::osal
{

struct IpcCommsSync;
using IpcCommsP = std::shared_ptr<IpcCommsSync>;

/// @brief Message types exchanged between Launch Manager and its child processes.
enum class IpcMessageType : std::uint32_t
{
    kNone = 0U,
    kRunning = 1U,           ///< child -> LM: kRunning reached; `pid` is the sender's pid
    kRunningAck = 2U,        ///< LM -> child: kRunning accepted
    kRunningNack = 3U,       ///< LM -> child: sender is not the process LM started
    kRunningDone = 4U,       ///< child -> LM: kRunning handshake finished
    kControlRequest = 16U,   ///< state manager -> LM, payload: ControlClientMessage
    kControlAck = 17U,       ///< LM -> state manager, payload: ControlClientMessage (immediate response)
    kControlResponse = 18U,  ///< LM -> state manager, payload: ControlClientMessage (asynchronous response)
};

/// @brief One datagram on an IPC socket. Both ends are built from the same sources, so a raw copy is fine.
struct IpcMessage final
{
    static constexpr std::size_t kMaxPayload = 128U;

    IpcMessageType type{IpcMessageType::kNone};
    std::int32_t pid{0};
    std::array<std::byte, kMaxPayload> payload{};
};

enum class IpcReceiveResult : std::uint8_t
{
    kOk,
    kTimeout,
    kClosed,
    kCancelled,
    kError,
};

namespace ipc
{

/// @brief Emulates socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC) with syscalls MoniLisa allows.
bool createConnectedPair(int& first_fd, int& second_fd) noexcept;

/// @brief Sends one message; never blocks and never raises SIGPIPE.
bool sendMessage(int fd, const IpcMessage& msg) noexcept;

/// @brief Receives one message. A zero timeout only checks for a pending message.
/// @param cancel Optional flag that aborts the wait (checked at least every 10 ms).
IpcReceiveResult receiveMessage(
    int fd,
    IpcMessage& msg,
    std::chrono::milliseconds timeout,
    const std::atomic_bool* cancel = nullptr) noexcept;

/// @return true if fd is an open socket.
bool isSocket(int fd) noexcept;

}  // namespace ipc

/// @brief Launch Manager's end of the communication channels with one child process.
/// The object lives in Launch Manager's private memory; the child only gets the socket file descriptors.
struct IpcCommsSync final
{
    /// @brief fd of the kRunning socket in the child.
    static const int sync_fd = 111;

    /// @brief fd of the Control Client socket in a state manager child.
    static const int control_client_fd = 4;

    /// @brief Creates the sockets for a child.
    /// @param[in] comms_type kReporting or kControlClient.
    /// @param[out] child_fd Child end of the kRunning socket (close after clone).
    /// @param[out] child_control_fd Child end of the Control Client socket or -1 (close after clone).
    static IpcCommsP create(CommsType comms_type, int& child_fd, int& child_control_fd) noexcept;

    IpcCommsSync() = default;
    IpcCommsSync(const IpcCommsSync&) = delete;
    IpcCommsSync(IpcCommsSync&&) = delete;
    IpcCommsSync& operator=(const IpcCommsSync&) = delete;
    IpcCommsSync& operator=(IpcCommsSync&&) = delete;
    ~IpcCommsSync();

    /// @brief Aborts a pending waitForkRunning() for this process.
    void cancelWait() noexcept
    {
        cancelled_.store(true);
    }

    /// @brief Process ID of the child, set by Launch Manager after clone()/fork().
    ProcessID pid_{0};

    /// @brief Whether the child reports kRunning (`kReporting`) or is a state manager (`kControlClient`).
    CommsType comms_type_{CommsType::kNoComms};

    /// @brief Launch Manager's end of the kRunning socket.
    int fd_{-1};

    /// @brief Launch Manager's end of the Control Client socket (kControlClient only).
    int control_fd_{-1};

    /// @brief Set by cancelWait().
    std::atomic_bool cancelled_{false};

    /// @brief pollForkRunning(): kRunning was acknowledged, waiting for kRunningDone until done_deadline_ns_.
    bool running_acked_{false};

    /// @brief pollForkRunning(): deadline for kRunningDone, in steady clock nanoseconds.
    std::int64_t done_deadline_ns_{0};
};

}  // namespace score::mw::lifecycle::internal::osal

#endif  // OSAL_IPC_COMMS_HPP_INCLUDED
