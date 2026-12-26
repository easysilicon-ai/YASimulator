#!/usr/bin/env python3
# DESCRIPTION: Verilator: Four-state FST tracing, including B-only changes
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import os

import vltest_bootstrap

test.scenarios('vlt')

test.top_filename = 't/t_sva_fourstate_trace.v'
test.compile(verilator_flags=['-Mdir ' + test.obj_dir, '--debug-check'],
             verilator_flags2=['--binary --fourstate --timing --trace-fst -Wno-FUTURE'])
test.execute()
# FST has an extra scope for each array dimension. Keep its own text reference.
if 'HARNESS_UPDATE_GOLDEN' in os.environ:
    vcd = test.obj_dir + '/reference.vcd'
    test.run(cmd=['fst2vcd', test.trace_filename], logfile=vcd, tee=False)
    test.copy_if_golden(vcd, test.golden_filename)
os.environ['WAVEDIFF'] = 'wavediff --no-attrs'
test.vcd_identical(test.trace_filename, test.golden_filename)

test.passes()
