#!/usr/bin/env python3
# DESCRIPTION: Verilator: Merge covergroup coverage from independent simulation runs
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import os
import vltest_bootstrap

test.scenarios('vlt')

test.compile(verilator_flags2=['--binary', '--coverage'])

case0 = test.obj_dir + '/coverage_case0.dat'
case1 = test.obj_dir + '/coverage_case1.dat'
merged = test.obj_dir + '/coverage_merged.dat'

test.execute(all_run_flags=['+verilator+coverage+file+' + case0],
             logfile=test.obj_dir + '/case0.log')
test.execute(all_run_flags=['+CASE1', '+verilator+coverage+file+' + case1],
             logfile=test.obj_dir + '/case1.log')

test.run(cmd=[
    os.environ['VERILATOR_ROOT'] + '/bin/verilator_coverage',
    '--no-unlink',
    '--write',
    merged,
    case0,
    case1,
],
         verilator_run=True)

zero = '\x01h\x02cg.cp.zero'
one = '\x01h\x02cg.cp.one'
test.file_grep(case0, zero + r".*' 1$")
test.file_grep(case0, one + r".*' 0$")
test.file_grep(case1, zero + r".*' 0$")
test.file_grep(case1, one + r".*' 1$")
test.file_grep(merged, zero + r".*' 1$")
test.file_grep(merged, one + r".*' 1$")

test.passes()
