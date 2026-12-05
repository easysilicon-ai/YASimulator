#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.lint(expect_filename=test.golden_filename,
          verilator_flags2=['--assert', '--error-limit', '100'],
          fails=True)
test.passes()
