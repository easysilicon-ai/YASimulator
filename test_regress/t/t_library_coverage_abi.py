#!/usr/bin/env python3
# DESCRIPTION: Verilator: Library coverage counters use the symbol-table ABI
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import os
import re

import vltest_bootstrap

test.scenarios('vlt', 'vltmt')
test.top_filename = 't/t_library_coverage_abi.sv'
flags = [
    '--binary', '--no-skip-identical', '--coverage-line', '--output-groups', '4',
    '--output-groups-library', '1', '--output-split-cfuncs', '1'
]
for extra in [[], ['--fourstate', '-Wno-FUTURE'], ['--protect-ids'],
              ['--fourstate', '-Wno-FUTURE', '--protect-ids']]:
    test.compile(verilator_flags2=flags + extra,
                 v_flags2=['-v', 't/t_library_coverage_abi_lib.sv'],
                 threads=2 if test.vltmt else 1)
    test.execute(all_run_flags=['+verilator+coverage+file+' + test.coverage_filename])
    if '--protect-ids' not in extra:
        for class_name, abi in [('Counter', 'LibAbi'), ('ProjectCounter', 'ProjectAbi')]:
            source = (test.obj_dir + '/V__verilator_library_coverage_library__03a__03a' +
                      class_name + '__Vclpkg__0.cpp')
            with open(source, encoding='utf8') as implementation:
                if '#include "V__verilator_library__' + abi + '.h"' not in implementation.read():
                    test.error('Unexpected library reuse classification for ' + class_name)
        test.run(cmd=[
            os.environ['VERILATOR_ROOT'] +
            '/bin/verilator_coverage', '--write-info', test.obj_dir +
            '/coverage.info', test.coverage_filename
        ])
        with open(test.obj_dir + '/coverage.info', encoding='utf8') as coverage_file:
            records = coverage_file.read().split('end_of_record')
        library = [record for record in records if 't_library_coverage_abi_lib.sv\n' in record]
        if len(library) != 1:
            test.error('Expected one coverage record for the library source')
        counts = dict(re.findall(r'^DA:(\d+),(\d+)$', library[0], re.MULTILINE))
        for number, line in enumerate(
                test.file_contents('t/t_library_coverage_abi_lib.sv').splitlines(), 1):
            expected = re.search(r'hit_count: (\d+)', line)
            if expected and counts.get(str(number)) != expected.group(1):
                test.error('Unexpected library coverage count at line ' + str(number))

test.passes()
