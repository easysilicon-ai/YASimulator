#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('simulator')
test.top_filename = "t/t_sched_guard_mask_union.v"
test.sim_time = 100000

test.compile(threads=2 if test.vltmt else -1,
             verilator_flags2=['--stats', '-fno-trigger-fanout'])

# Batches keep their word guards; no condition words are precomputed
if test.vlt:
    test.file_grep(test.stats, r"Scheduling, 'nba' trigger word guard groups\s+(\d+)", 4)
    test.file_grep(test.stats, r"Scheduling, 'nba' trigger domains word guarded\s+(\d+)", 228)
    test.file_grep_not(test.stats, r"trigger fanout")

test.execute()
test.passes()
