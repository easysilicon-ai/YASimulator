#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile(timing_loop=True,
             verilator_flags2=['--assert', '--assert-unroll-limit', '2',
                               '--no-stop-fail', '--timing'])
test.execute()

for marker in [
        'INNER_REPEAT_PASS', 'INNER_OR_PASS', 'PREFIX_DELAY_PASS',
        'INNER_RANGE_PASS', 'INNER_RANGE_WINDOW_FAIL', 'INNER_OR_WINDOW_FAIL',
        'STRONG_RANGE_PASS', 'STRONG_RANGE_FAIL', 'WEAK_RANGE_FAIL',
        'LINEAR_DELAY_PASS', 'STRONG_EOS_FAIL', 'WEAK_EOS_PASS',
        'STRONG_LATE_CHANGE_FAIL', 'WEAK_LATE_CHANGE_PASS']:
    test.file_grep_count(test.run_log_filename, rf'^{marker}$', 1)
test.file_grep_count(test.run_log_filename, r'_BAD$', 0)

test.passes()
