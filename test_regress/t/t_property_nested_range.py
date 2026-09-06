#!/usr/bin/env python3
# DESCRIPTION: Verilator: ranged named property with attempt-local state
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile(timing_loop=True,
             verilator_flags2=['--assert', '--coverage', '--no-stop-fail', '--timing'])
test.execute()

test.file_grep_count(test.run_log_filename, r'^DIRECT_PASS$', 2)
test.file_grep_count(test.run_log_filename, r'^DIRECT_FAIL$', 1)
test.file_grep_count(test.run_log_filename, r'^IMPLIED_PASS$', 2)
test.file_grep_count(test.run_log_filename, r'^IMPLIED_FAIL$', 1)
test.file_grep_count(test.run_log_filename, r'^OR_PASS$', 2)
test.file_grep_count(test.run_log_filename, r'^OR_FAIL$', 1)
test.file_grep_count(test.run_log_filename, r'^NOT_PASS$', 1)
test.file_grep_count(test.run_log_filename, r'^NOT_FAIL$', 1)
test.file_grep_count(test.run_log_filename, r'^NAMED_PASS$', 1)
test.file_grep_count(test.run_log_filename, r'^NAMED_FAIL$', 1)
test.file_grep_count(test.run_log_filename, r'^RANGE_COVER$', 1)
test.file_grep_count(test.run_log_filename, r'^MULTI_PASS ', 3)
test.file_grep_count(test.run_log_filename, r'^MULTI_FAIL ', 1)
test.file_grep_count(test.run_log_filename, r'^NESTED_MULTI_PASS$', 4)
test.file_grep_count(test.run_log_filename, r'_BAD$', 0)

test.passes()
