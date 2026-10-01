#!/usr/bin/env python3
# DESCRIPTION: Forked task output must update the enclosing automatic class handle
#
# This file ONLY is placed under the Creative Commons Public Domain.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: CC0-1.0

import vltest_bootstrap

test.scenarios('vlt')
test.compile(v_flags=['--binary'])
test.execute()

test.passes()
