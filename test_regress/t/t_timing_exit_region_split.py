#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import shutil

import vltest_bootstrap

test.scenarios('simulator')
for mode, extra_flags, expected in [
    ('two_state', [], 29),
    ('four_state', ['--fourstate', '-Wno-FUTURE', '+define+YVS_TEST_FOURSTATE'], 32),
]:
    test.compile(threads=2 if test.vltmt else 1,
                 verilator_flags2=[
                     '--binary',
                     '--stats',
                     '--output-split-cfuncs',
                     '256',
                     '--comp-limit-blocks',
                     '8',
                     '-fno-inline-cfuncs',
                     '-fno-reloop',
                 ] + extra_flags)
    test.execute()
    if test.vlt_all:
        # Each compile overwrites the stats file; give the cached reader a distinct path.
        snapshot = test.stats + '.' + mode
        shutil.copyfile(test.stats, snapshot)
        shutil.copyfile(test.obj_dir + '/vlt_sim.log', test.obj_dir + '/vlt_sim_' + mode + '.log')
        test.file_grep(snapshot, r'Optimizations, Wide exit regions split\s+(\d+)', expected)
test.passes()
