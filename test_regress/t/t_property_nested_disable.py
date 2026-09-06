#!/usr/bin/env python3
# DESCRIPTION: Verilator: nested named property with disable iff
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

test.file_grep_count(test.run_log_filename, r'^NESTED_PASS$', 1)
test.file_grep_count(test.run_log_filename, r'^NESTED_FAIL$', 1)
test.file_grep_count(test.run_log_filename, r'^NESTED_COVER$', 1)
test.file_grep_count(test.run_log_filename, r'^NESTED_NONOVERLAP_PASS$', 1)
test.file_grep_count(test.run_log_filename, r'^NESTED_NONOVERLAP_FAIL$', 1)
test.file_grep_count(test.run_log_filename, r'^NESTED_NONOVERLAP_COVER$', 1)
test.file_grep_count(test.run_log_filename, r'_BAD$', 0)

test.passes()
