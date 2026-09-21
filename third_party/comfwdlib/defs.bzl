# *******************************************************************************
# Copyright (c) 2026 Contributors to the Eclipse Foundation
#
# See the NOTICE file(s) distributed with this work for additional
# information regarding copyright ownership.
#
# This program and the accompanying materials are made available under the
# terms of the Apache License 2.0 which is available at
# https://www.apache.org/licenses/LICENSE-2.0
#
# SPDX-License-Identifier: Apache-2.0
# *******************************************************************************

load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library")

def define_comfwdlib_targets(srcs, hdrs):
    cc_library(
        name = "comfwdlib",
        srcs = srcs,
        hdrs = hdrs,
        includes = [
            "comfwdlib/include",
            "comfwdlib/src",
        ],
        copts = ["-D_GNU_SOURCE"],
        linkopts = ["-pthread"],
        visibility = ["//visibility:public"],
    )

    cc_binary(
        name = "comfwdlib_smoke_network_server",
        srcs = [
            "comfwdlib/test/smoke_tests/network/server.c",
            "comfwdlib/test/smoke_tests/network/test.h",
        ],
        includes = ["comfwdlib/test/smoke_tests/network"],
        deps = [":comfwdlib"],
        visibility = ["//visibility:public"],
    )

    cc_binary(
        name = "comfwdlib_smoke_network_client",
        srcs = [
            "comfwdlib/test/smoke_tests/network/client.c",
            "comfwdlib/test/smoke_tests/network/test.h",
        ],
        includes = ["comfwdlib/test/smoke_tests/network"],
        deps = [":comfwdlib"],
        visibility = ["//visibility:public"],
    )

    cc_binary(
        name = "comfwdlib_smoke_commshm_hi",
        srcs = [
            "comfwdlib/test/smoke_tests/commshm/common.c",
            "comfwdlib/test/smoke_tests/commshm/common.h",
            "comfwdlib/test/smoke_tests/commshm/hi.c",
        ],
        includes = ["comfwdlib/test/smoke_tests/commshm"],
        deps = [":comfwdlib"],
        visibility = ["//visibility:public"],
    )

    cc_binary(
        name = "comfwdlib_smoke_commshm_li",
        srcs = [
            "comfwdlib/test/smoke_tests/commshm/common.c",
            "comfwdlib/test/smoke_tests/commshm/common.h",
            "comfwdlib/test/smoke_tests/commshm/li.c",
        ],
        includes = ["comfwdlib/test/smoke_tests/commshm"],
        deps = [":comfwdlib"],
        visibility = ["//visibility:public"],
    )

    cc_binary(
        name = "comfwdlib_smoke_shm_hi",
        srcs = ["comfwdlib/test/smoke_tests/shm/hi.c"],
        deps = [":comfwdlib"],
        visibility = ["//visibility:public"],
    )

    cc_binary(
        name = "comfwdlib_smoke_shm_li",
        srcs = ["comfwdlib/test/smoke_tests/shm/li.c"],
        deps = [":comfwdlib"],
        visibility = ["//visibility:public"],
    )
