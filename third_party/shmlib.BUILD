# *******************************************************************************
# Copyright (c) 2026 Contributors to the Eclipse Foundation
#
# See the NOTICE file(s) distributed with this work for additional
# information regarding copyright ownership.
#
# This program and the accompanying materials are made available under the
# terms of the Apache License Version 2.0 which is available at
# https://www.apache.org/licenses/LICENSE-2.0
#
# SPDX-License-Identifier: Apache-2.0
# *******************************************************************************

load("@rules_cc//cc:defs.bzl", "cc_library")

package(default_visibility = ["//visibility:public"])

cc_library(
    name = "shmlib",
    srcs = [
        "apps/ebclfsa-demo/shmlib/src/shmlib_hi_shm.c",
        "apps/ebclfsa-demo/shmlib/src/shmlib_logger.c",
        "apps/ebclfsa-demo/shmlib/src/shmlib_watchdog.c",
    ],
    hdrs = [
        "apps/ebclfsa-demo/shmlib/include/shmlib_logger.h",
        "apps/ebclfsa-demo/shmlib/include/shmlib_shm.h",
        "apps/ebclfsa-demo/shmlib/include/shmlib_watchdog.h",
    ],
    defines = ["BUILD_HI"],
    includes = ["apps/ebclfsa-demo/shmlib/include"],
)
