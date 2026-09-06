#!/usr/bin/env python3
# DESCRIPTION: Verilator: Static property binary with eventually and until operands
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile(timing_loop=True,
             verilator_flags2=['--assert', '--timing', '--no-stop-fail'])
test.execute()

test.file_grep_count(test.run_log_filename, r'^STATIC_EVENTUALLY_EQUAL_PASS$', 5)
test.file_grep_count(test.run_log_filename, r'^STATIC_EVENTUALLY_UNEQUAL_FAIL$', 4)
test.file_grep_count(test.run_log_filename, r'^STATIC_UNTIL_IMPLIES_FAIL$', 6)
test.file_grep_count(test.run_log_filename, r'^STATIC_UNTIL_IFF_PASS$', 6)
test.file_grep_count(test.run_log_filename, r'_BAD$', 0)

test.passes()
