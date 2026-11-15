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

test.compile(top_filename='t/t_sched_module_dirty.v',
             verilator_flags2=[
                 '--binary', '--stats', '--fourstate', '-Wno-FUTURE', '+define+TEST_OPAQUE_C',
                 '+define+TEST_TWO_STATE', '+define+TEST_CTOR_WRITER'
             ])
test.file_grep(test.stats, r"Scheduling, Module snapshot dirty words\s+(\d+)", 0)
test.file_grep(test.stats, r"Scheduling, Module snapshot opaque write fallback\s+(\d+)", 1)
test.execute()
test.passes()
