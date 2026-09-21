#!/bin/sh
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

set -eu

export CFL_ENABLE_SIM=1

"$1" &
server_pid=$!

trap 'kill "$server_pid" 2>/dev/null || true' EXIT

sleep 1
"$2"
wait "$server_pid"
