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
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <iostream>

#include "control.hpp"

int main(int argc, char** argv)
{
    if (argc <= 1)
    {
        std::cout << "Usage: " << argv[0] << " MyRunTargetName" << std::endl;
        return EXIT_FAILURE;
    }

    const int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    sockaddr_un address{};
    const socklen_t address_length = makeControlSocketAddress(address);
    if ((fd < 0) || (connect(fd, reinterpret_cast<const sockaddr*>(&address), address_length) != 0))
    {
        std::cerr << "Could not connect to control socket (" << std::strerror(errno) << ")" << std::endl;
        return EXIT_FAILURE;
    }

    RunTargetInfo info{};
    std::strncpy(info.runTargetName, argv[1], sizeof(info.runTargetName) - 1);
    const bool sent = send(fd, &info, sizeof(info), 0) == static_cast<ssize_t>(sizeof(info));
    static_cast<void>(close(fd));
    if (sent)
    {
        std::cout << "Successfully sent request" << std::endl;
        return EXIT_SUCCESS;
    }
    else
    {
        std::cerr << "Request could not be sent" << std::endl;
        return EXIT_FAILURE;
    }
}
