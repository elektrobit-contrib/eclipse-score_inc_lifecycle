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

#include <cerrno>
#include <cstring>
#include <type_traits>
#include <utility>

#include <score/assert.hpp>
#include <score/thread_compat.hpp>

#include "control_client_channel.hpp"
#include "score/mw/launch_manager/common/constants.hpp"
#include "score/mw/launch_manager/common/log.hpp"

namespace score::mw::lifecycle::internal
{

static_assert(std::is_trivially_copyable_v<ControlClientMessage>, "ControlClientMessage is copied as raw bytes");
static_assert(sizeof(ControlClientMessage) <= osal::IpcMessage::kMaxPayload, "IpcMessage payload too small");

namespace
{

bool sendControlMessage(int fd, osal::IpcMessageType type, const ControlClientMessage& msg)
{
    osal::IpcMessage frame{};
    frame.type = type;
    static_cast<void>(std::memcpy(frame.payload.data(), &msg, sizeof(msg)));
    return osal::ipc::sendMessage(fd, frame);
}

void extractControlMessage(const osal::IpcMessage& frame, ControlClientMessage& msg)
{
    static_cast<void>(std::memcpy(&msg, frame.payload.data(), sizeof(msg)));
}

}  // namespace

ControlClientChannel::ControlClientChannel(int fd, osal::IpcCommsP parent) noexcept
    : fd_{fd}, ipc_parent_{std::move(parent)}
{
}

bool ControlClientChannel::sendResponse(ControlClientMessage& msg)
{
    if (!sendControlMessage(fd_, osal::IpcMessageType::kControlResponse, msg))
    {
        LM_LOG_DEBUG() << "Failed to send response: socket full or closed.";
        return false;
    }

    LM_LOG_DEBUG() << "Response sent.";
    return true;
}

void ControlClientChannel::receivePending()
{
    // Stop when the queue is full: the rest stays in the socket until getResponse() makes room.
    while (!closed_ && (responses_count_ < kResponseQueueSize))
    {
        osal::IpcMessage frame{};
        const auto received = osal::ipc::receiveMessage(fd_, frame, std::chrono::milliseconds{0});
        if (received == osal::IpcReceiveResult::kClosed)
        {
            closed_ = true;
            LM_LOG_ERROR() << "Launch Manager closed the Control Client channel.";
        }
        if (received != osal::IpcReceiveResult::kOk)
        {
            break;
        }

        if (frame.type == osal::IpcMessageType::kControlAck)
        {
            extractControlMessage(frame, ack_);
            ack_available_ = true;
        }
        else if (frame.type == osal::IpcMessageType::kControlResponse)
        {
            extractControlMessage(frame, responses_[(responses_head_ + responses_count_) % kResponseQueueSize]);
            ++responses_count_;
        }
        else
        {
            LM_LOG_WARN() << "Unexpected message type" << static_cast<std::uint32_t>(frame.type)
                          << "on the Control Client channel.";
        }
    }
}

bool ControlClientChannel::getResponse(ControlClientMessage& msg)
{
    std::lock_guard<score::cpp::compat::mutex> lock{rx_mutex_};
    receivePending();

    if (responses_count_ == 0U)
    {
        return false;
    }

    msg = responses_[responses_head_];
    responses_head_ = (responses_head_ + 1U) % kResponseQueueSize;
    --responses_count_;
    LM_LOG_DEBUG() << "Response retrieved.";
    return true;
}

void ControlClientChannel::sendRequest(ControlClientMessage& msg)
{
    {
        std::lock_guard<score::cpp::compat::mutex> lock{rx_mutex_};
        ack_available_ = false;
    }

    if (!sendControlMessage(fd_, osal::IpcMessageType::kControlRequest, msg))
    {
        LM_LOG_ERROR() << "ControlClientChannel: sending the request failed:" << errno;
        msg.request_or_response_ = ControlClientCode::kSetStateFailed;
        return;
    }
    LM_LOG_DEBUG() << "Request sent. Waiting for acknowledgment...";

    // Wait for acknowledgment
    while (true)
    {
        {
            std::lock_guard<score::cpp::compat::mutex> lock{rx_mutex_};
            receivePending();
            if (ack_available_)
            {
                msg = ack_;
                ack_available_ = false;
                break;
            }
            if (closed_)
            {
                msg.request_or_response_ = ControlClientCode::kSetStateFailed;
                return;
            }
        }
        score::cpp::compat::this_thread::sleep_for(kControlClientPollingDelay);
    }

    LM_LOG_DEBUG() << "Request acknowledged.";
}

bool ControlClientChannel::getRequest()
{
    if (!request_pending_)
    {
        osal::IpcMessage frame{};
        if ((osal::ipc::receiveMessage(fd_, frame, std::chrono::milliseconds{0}) == osal::IpcReceiveResult::kOk) &&
            (frame.type == osal::IpcMessageType::kControlRequest))
        {
            extractControlMessage(frame, request_);
            request_pending_ = true;
        }
    }
    return request_pending_;
}

ControlClientMessage& ControlClientChannel::request()
{
    return request_;
}

void ControlClientChannel::acknowledgeRequest()
{
    // request_ keeps the last request: its originating_control_client_ is reused for deferred responses.
    request_pending_ = false;
    if (!sendControlMessage(fd_, osal::IpcMessageType::kControlAck, request_))
    {
        LM_LOG_ERROR() << "ControlClientChannel: sending the acknowledgement failed:" << errno;
        return;
    }

    LM_LOG_DEBUG() << "Request acknowledged.";
}

ControlClientChannelP ControlClientChannel::initializeControlClientChannel(int fd)
{
    if (!osal::ipc::isSocket(fd))
    {
        LM_LOG_ERROR() << "Control Client channel fd" << fd << "is not a socket.";
        return nullptr;
    }
    return std::make_shared<ControlClientChannel>(fd);
}

ControlClientChannelP ControlClientChannel::getControlClientChannel(osal::IpcCommsP sync)
{
    if (sync && (osal::CommsType::kControlClient == sync->comms_type_) && (sync->control_fd_ >= 0))
    {
        const int fd = sync->control_fd_;
        LM_LOG_DEBUG() << "ControlClientChannel obtained from sync.";
        return std::make_shared<ControlClientChannel>(fd, std::move(sync));
    }

    LM_LOG_ERROR() << "Invalid comms type in getControlClientChannel.";
    return nullptr;
}

void ControlClientChannel::nudgeControlClientHandler()
{
}

void ControlClientChannel::releaseParentMapping()
{
    ipc_parent_.reset();
}

std::string_view ControlClientChannel::toString(ControlClientCode code)
{
    for (const auto& mapping : stateArray)
    {
        if (mapping.code == code)
        {
            return mapping.description;
        }
    }

    return "Unknown ControlClientCode";
}

}  // namespace score::mw::lifecycle::internal
