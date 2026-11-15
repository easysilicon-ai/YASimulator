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

test.top_filename = 't/t_timing_wide_changed.v'
test.compile(verilator_flags2=[
    '--binary',
    '+define+TWO_STATE_CONTROL',
    '--replication-limit',
    '160256',
    '-Wno-FUTURE',
])
test.execute()
files = test.glob_some(test.obj_dir + '/*.cpp')
test.file_grep_any(files, r'VL_NEQ_W\(5008\s*,')
for filename in files:
    test.file_grep_not(filename, r'VL_XOR_W\(5008\s*,')
test.passes()
