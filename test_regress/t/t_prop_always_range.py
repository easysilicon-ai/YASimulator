#!/usr/bin/env python3
# DESCRIPTION: Verilator: Bounded always with a finite ranged sequence operand
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile(timing_loop=True,
             verilator_flags2=['--assert', '--timing', '--no-stop-fail', '-Wno-SIDEEFFECT'])
test.execute()

test.file_grep_count(test.run_log_filename, r'^ALWAYS_RANGE_PASS$', 1)
test.file_grep_count(test.run_log_filename, r'^ALWAYS_RANGE_FAIL$', 1)
test.file_grep_count(test.run_log_filename, r'^ALWAYS_EXACT_REPEAT_PASS$', 1)
test.file_grep_count(test.run_log_filename, r'^ALWAYS_EXACT_REPEAT_FAIL$', 1)
test.file_grep_count(test.run_log_filename, r'_BAD$', 0)

test.passes()
