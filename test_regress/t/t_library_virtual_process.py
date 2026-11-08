#!/usr/bin/env python3
# DESCRIPTION: Verilator: Process signatures on library virtual overrides
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import xml.etree.ElementTree as ET

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_library_virtual_process.sv'

flags = [
    '--binary', '--output-groups', '4', '--output-groups-library', '1', '-CFLAGS',
    '-Werror=overloaded-virtual'
]
library = ['-v', 't/t_library_virtual_process_lib.sv', 't/t_library_virtual_process.cpp']
for extra in [[], ['--fourstate', '-Wno-FUTURE'], ['--protect-ids'],
              ['--fourstate', '-Wno-FUTURE', '--protect-ids'],
              [
                  '--protect-ids', '--coverage', '--comp-limit-blocks', '8',
                  '--output-groups-stable'
              ],
              [
                  '--fourstate', '-Wno-FUTURE', '--protect-ids', '--coverage',
                  '--comp-limit-blocks', '8', '--output-groups-stable'
              ]]:
    test.compile(verilator_flags2=flags + extra, v_flags2=library)
    test.execute()
    if '--protect-ids' in extra:
        ET.parse(test.obj_dir + '/' + test.vm_prefix + '__idmap.xml')
    if '--protect-ids' not in extra:
        derived = test.glob_one(test.obj_dir + '/*Derived*__Vclpkg.h')
        other = test.glob_one(test.obj_dir + '/*Other*__Vclpkg.h')
        test.file_grep(derived, r'__VnoInFunc_unused\(VlProcessRef vlProcess,')
        test.file_grep_not(other, r'__VnoInFunc_unused\(VlProcessRef')

test.passes()
