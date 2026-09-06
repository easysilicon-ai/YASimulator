#!/usr/bin/env python3
# DESCRIPTION: Verilator: Unbounded first_match with multi-cycle payload suffixes
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile(verilator_flags2=['--assert', '--binary', '--coverage-user', '--timing',
                               '-Wno-SIDEEFFECT'])
test.execute()

test.file_grep_count(test.run_log_filename, r'^UNBOUNDED_SUFFIX_FALLBACK$', 1)
test.file_grep_count(test.run_log_filename, r'^UNBOUNDED_SUFFIX_OVERLAP$', 2)
test.file_grep_count(test.run_log_filename, r'^UNBOUNDED_SUFFIX_RECOVER$', 1)
test.file_grep_count(test.run_log_filename, r'^UNBOUNDED_SUFFIX_ANTECEDENT$', 1)
test.file_grep_count(test.run_log_filename, r'^UNBOUNDED_SUFFIX_CONSEQUENT$', 1)
test.file_grep_count(test.run_log_filename, r'^UNBOUNDED_SUFFIX_ASSERT$', 1)
test.file_grep_count(test.run_log_filename, r'_BAD$', 0)

test.passes()
