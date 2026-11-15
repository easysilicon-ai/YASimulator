#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt_all')
test.top_filename = 't/t_sched_indexed_trigger.v'

test.compile(verilator_flags2=[
    '--binary',
    '--stats',
    '--fourstate',
    '-Wno-FUTURE',
    '-DTEST_READY_TRUE',
    '--output-split-cfuncs',
    '5',
])
test.execute()
test.file_grep(test.stats, r"Scheduling, indexed trigger schedulers\s+(\d+)", 193)
test.file_grep(test.stats, r"Scheduling, indexed trigger covered ready calls\s+(\d+)", 193)
test.file_grep(test.stats, r"Scheduling, indexed trigger fallback schedulers\s+(\d+)", 193)
test.file_grep(test.stats, r"Scheduling, indexed trigger resume segments\s+(\d+)", 2)
test.passes()
