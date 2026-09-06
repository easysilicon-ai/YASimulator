#!/usr/bin/env python3
# DESCRIPTION: Verilator: IEEE 1800 legal bounded recursive property
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile(timing_loop=True, verilator_flags2=['--assert', '--coverage-user', '--timing'])
test.execute()

test.passes()
