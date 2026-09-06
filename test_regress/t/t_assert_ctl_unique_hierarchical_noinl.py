#!/usr/bin/env python3
# DESCRIPTION: Verilator: Hierarchical implicit assertion control without module inlining
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't_assert_ctl_unique_hierarchical.v'

test.compile(
    verilator_flags2=['--binary', '--assert', '--no-stop-fail', '--timing', '--fno-inline'])
test.execute(check_finished=True)
test.file_grep_count(test.run_log_filename, r"\[1\].*in t\.u1: 'unique if'", 1)
test.file_grep_count(test.run_log_filename, r"\[3\].*in t\.u0: 'unique if'", 1)
test.file_grep_count(test.run_log_filename, r"\[5\].*in t\.u[01]: 'unique if'", 2)
test.file_grep_count(test.run_log_filename, r"\[1\].*in t\.u1: priority case", 1)
test.file_grep_count(test.run_log_filename, r"\[3\].*in t\.u[01]: priority case", 2)
test.file_grep_count(test.run_log_filename, r"\[5\].*in t\.u1: priority case", 1)
test.file_grep_count(test.run_log_filename, r"\[1\].*in t\.u1: 'priority if'", 1)
test.file_grep_count(test.run_log_filename, r"\[3\].*in t\.u[01]: 'priority if'", 2)
test.file_grep_count(test.run_log_filename, r"\[5\].*in t\.u1: 'priority if'", 1)

test.passes()
