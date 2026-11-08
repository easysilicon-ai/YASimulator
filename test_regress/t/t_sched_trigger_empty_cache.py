#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition

# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import glob

import vltest_bootstrap

test.scenarios('vlt_all')

test.compile(verilator_flags2=[
    '--binary', '--stats', '--fourstate', '--output-split-cfuncs', '1',
    '-Wno-FUTURE',
])

test.file_grep(test.stats, r"Scheduling, 'act' scheduler-empty caches\s+(\d+)", 1)
test.file_grep(test.stats,
               r"Scheduling, 'act' scheduler-empty checks avoided\s+(\d+)", 23)
test.file_grep_any(glob.glob(test.obj_dir + "/" + test.vm_prefix + "*.cpp"),
                   r'\.trackEmpty\(')

test.execute()

test.passes()
