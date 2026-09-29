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
#ifndef CONTROL_HPP
#define CONTROL_HPP

#include <sys/socket.h>
#include <sys/un.h>

#include <cstddef>
#include <cstring>

struct RunTargetInfo
{
    char runTargetName[1024]{};
};

// Abstract Unix socket instead of shared memory: HI apps must not use writable MAP_SHARED or ftruncate,
// and an abstract name does not depend on /dev/shm or /run being mounted yet.
static constexpr char control_socket_name[] = "score_lm_sm_control";

inline socklen_t makeControlSocketAddress(sockaddr_un& address)
{
    address = {};
    address.sun_family = AF_UNIX;
    // sun_path[0] stays '\0', which selects the abstract namespace.
    static_cast<void>(std::memcpy(&address.sun_path[1], control_socket_name, sizeof(control_socket_name) - 1U));
    return static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + sizeof(control_socket_name));
}

#endif
