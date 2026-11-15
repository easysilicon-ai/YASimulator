#!/usr/bin/env python3
# DESCRIPTION: Verilator: Repeated pure predicates preserve logical semantics
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('simulator')

test.compile(verilator_flags2=['--coverage', '--comp-limit-blocks', '8'])
test.execute()
if test.vlt:
    test.file_grep(test.coverage_filename, r'\(bump\(\)==0 && bump\(\)==0\) => 0[^\n]*\x27 0\n')
    test.file_grep(test.coverage_filename, r'\(bump\(\)==0 && bump\(\)==0\) => 1[^\n]*\x27 0\n')
    test.compile(verilator_flags2=[
        '--coverage', '--comp-limit-blocks', '8', '--fourstate', '-Wno-FUTURE', '-DTEST_FOURSTATE'
    ])
    test.execute(all_run_flags=['+fourstate'])
    test.file_grep(test.coverage_filename, r'\(bump\(\)==0 && bump\(\)==0\) => 0[^\n]*\x27 0\n')
    test.file_grep(test.coverage_filename, r'\(bump\(\)==0 && bump\(\)==0\) => 1[^\n]*\x27 0\n')
    test.run(cmd=[
        os.environ['VERILATOR_ROOT'] + '/bin/verilator_coverage', '--write-info',
        test.obj_dir + '/coverage.info', test.coverage_filename
    ],
             verilator_run=True)
test.passes()
