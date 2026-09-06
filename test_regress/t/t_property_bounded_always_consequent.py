#!/usr/bin/env python3
# DESCRIPTION: Verilator: Per-attempt payload in bounded always implication consequences
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile(timing_loop=True,
             verilator_flags2=['--assert', '--no-stop-fail', '--timing', '-Wno-SIDEEFFECT'])
test.execute(expect_filename=test.golden_filename)

test.file_grep_count(test.run_log_filename, r'^NESTED_AND_STRONG_EOS_FAIL$', 1)
test.file_grep_count(test.run_log_filename, r'^NESTED_AND_STRONG_EOS_PASS_BAD$', 0)
test.file_grep_count(test.run_log_filename, r'^NESTED_WITHIN_STRONG_EOS_FAIL$', 1)
test.file_grep_count(test.run_log_filename, r'^NESTED_WITHIN_STRONG_EOS_PASS_BAD$', 0)
test.file_grep_count(test.run_log_filename, r'^NESTED_INTERSECT_STRONG_EOS_FAIL$', 1)
test.file_grep_count(test.run_log_filename, r'^NESTED_INTERSECT_STRONG_EOS_PASS_BAD$', 0)

test.passes()
