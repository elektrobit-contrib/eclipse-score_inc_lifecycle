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

load("@rules_shell//shell:sh_test.bzl", "sh_test")

package(default_visibility = ["//visibility:public"])

sh_test(
    name = "smoke_network",
    srcs = ["smoke_network.sh"],
    args = [
        "$(location @ebcl_userland_utils//:comfwdlib_smoke_network_server)",
        "$(location @ebcl_userland_utils//:comfwdlib_smoke_network_client)",
    ],
    data = [
        "@ebcl_userland_utils//:comfwdlib_smoke_network_client",
        "@ebcl_userland_utils//:comfwdlib_smoke_network_server",
    ],
    tags = ["exclusive"],
)

sh_test(
    name = "smoke_commshm",
    srcs = ["smoke_commshm.sh"],
    args = [
        "$(location @ebcl_userland_utils//:comfwdlib_smoke_commshm_hi)",
        "$(location @ebcl_userland_utils//:comfwdlib_smoke_commshm_li)",
    ],
    data = [
        "@ebcl_userland_utils//:comfwdlib_smoke_commshm_hi",
        "@ebcl_userland_utils//:comfwdlib_smoke_commshm_li",
    ],
    tags = ["exclusive"],
)

sh_test(
    name = "smoke_shm",
    srcs = ["smoke_shm.sh"],
    args = [
        "$(location @ebcl_userland_utils//:comfwdlib_smoke_shm_hi)",
        "$(location @ebcl_userland_utils//:comfwdlib_smoke_shm_li)",
    ],
    data = [
        "@ebcl_userland_utils//:comfwdlib_smoke_shm_hi",
        "@ebcl_userland_utils//:comfwdlib_smoke_shm_li",
    ],
    tags = ["exclusive"],
)

test_suite(
    name = "smoke_tests",
    tests = [
        ":smoke_commshm",
        ":smoke_network",
        ":smoke_shm",
    ],
)
