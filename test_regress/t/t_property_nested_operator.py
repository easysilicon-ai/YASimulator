#!/usr/bin/env python3
# DESCRIPTION: Verilator: stateful named property operands of property operators
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile(timing_loop=True,
             verilator_flags2=['--assert', '--no-stop-fail', '--timing'])
test.execute()

test.file_grep_count(test.run_log_filename, r'^AND_PASS$', 2)
test.file_grep_count(test.run_log_filename, r'^AND_FAIL$', 1)
test.file_grep_count(test.run_log_filename, r'^OR_PASS$', 2)
test.file_grep_count(test.run_log_filename, r'^OR_FAIL$', 1)
test.file_grep_count(test.run_log_filename, r'^IMPLIES_PASS$', 1)
test.file_grep_count(test.run_log_filename, r'^IMPLIES_FAIL$', 1)
test.file_grep_count(test.run_log_filename, r'^IFF_PASS$', 2)
test.file_grep_count(test.run_log_filename, r'^IFF_FAIL$', 1)
test.file_grep_count(test.run_log_filename, r'^NOT_PASS$', 1)
test.file_grep_count(test.run_log_filename, r'^NOT_FAIL$', 1)
test.file_grep_count(test.run_log_filename, r'_BAD$', 0)

test.passes()
