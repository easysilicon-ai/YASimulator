#!/usr/bin/env python3
# DESCRIPTION: Verilator: Four-state SVA values across module ports
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile(
    verilator_flags2=[
        '--assert', '--binary', '--fourstate', '--timing', '--x-assign', '1', '-Wno-FUTURE'
    ],
)
test.execute()

test.passes()
