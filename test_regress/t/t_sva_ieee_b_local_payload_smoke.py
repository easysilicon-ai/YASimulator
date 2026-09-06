#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap
test.scenarios('vlt')
test.compile(timing_loop=True,
             verilator_flags2=['--assert', '--no-stop-fail', '--timing'])
test.execute()
test.passes()
