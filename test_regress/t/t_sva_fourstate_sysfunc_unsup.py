#!/usr/bin/env python3
# DESCRIPTION: Verilator: Impure four-state system-function arguments in wait conditions
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.compile(verilator_flags2=[
    '--assert', '--binary', '--fourstate', '--timing', '--x-assign', '1', '-Wno-FUTURE',
    '-Wno-SIDEEFFECT', '-Wno-WIDTHTRUNC'
])
test.execute()
test.passes()
