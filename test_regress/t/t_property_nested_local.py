#!/usr/bin/env python3
# DESCRIPTION: Verilator: nested named property with attempt-local storage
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

test.file_grep_count(test.run_log_filename, r'^LOCAL_PASS$', 2)
test.file_grep_count(test.run_log_filename, r'^LOCAL_FAIL$', 1)
test.file_grep_count(test.run_log_filename, r'^LOCAL_COVER$', 2)
test.file_grep_count(test.run_log_filename, r'^FORMAL_PASS$', 2)
test.file_grep_count(test.run_log_filename, r'^INIT_PASS$', 1)
test.file_grep_count(test.run_log_filename, r'^FORWARD_PASS$', 2)
test.file_grep_count(test.run_log_filename, r'^STATEFUL_PASS$', 2)
test.file_grep_count(test.run_log_filename, r'^SEQUENCE_PASS$', 2)
test.file_grep_count(test.run_log_filename, r'^IMPLICATION_PASS$', 2)
test.file_grep_count(test.run_log_filename, r'^IMPLICATION_FAIL$', 1)
test.file_grep_count(test.run_log_filename, r'^STRONG_EOS_FAIL$', 1)
test.file_grep_count(test.run_log_filename, r'^WEAK_EOS_PASS$', 1)
test.file_grep_count(test.run_log_filename, r'_BAD$', 0)

test.passes()
