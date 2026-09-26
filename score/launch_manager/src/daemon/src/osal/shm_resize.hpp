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

#ifndef SHM_RESIZE_HPP_INCLUDED
#define SHM_RESIZE_HPP_INCLUDED

#include <sys/types.h>
#include <unistd.h>
#include <cstddef>

namespace score::mw::lifecycle::internal::osal
{

/// @brief Grows a freshly created (empty) shared memory object to @p length bytes.
/// @details EB corbos Linux for Safety Applications (HI application) PoC:
///          This replaces `ftruncate(fd, length)`. MoniLisa does not allow `ftruncate` (syscall 46)
///          for high-integrity applications, but it does allow `pwrite64`. Writing one zero byte
///          at offset `length - 1` extends the tmpfs object behind `/dev/shm` to exactly `length`
///          bytes, and the gap reads back as zeros, the same as after `ftruncate`.
///          Only valid for growing an empty object, which is the case directly after
///          `shm_open(..., O_CREAT | O_EXCL, ...)`.
/// @param fd File descriptor of the shared memory object, opened read-write.
/// @param length Requested size in bytes.
/// @return 0 on success, -1 on failure (errno is set by pwrite).
inline int resizeSharedMemory(int fd, std::size_t length) noexcept
{
    if (length == 0U)
    {
        return 0;
    }
    const char zero = '\0';
    return (::pwrite(fd, &zero, 1U, static_cast<off_t>(length - 1U)) == 1) ? 0 : -1;
}

}  // namespace score::mw::lifecycle::internal::osal

#endif  // SHM_RESIZE_HPP_INCLUDED
