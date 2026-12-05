#!/usr/bin/env python3
# DESCRIPTION: Verilator: Disabled library prefixes do not search the module list
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
base_dir = test.obj_dir
base_prefix = test.vm_prefix

for enabled in [0, 1]:
    test.obj_dir = base_dir + '_' + str(enabled)
    test.mkdir_ok(test.obj_dir)
    test.vm_prefix = base_prefix + '_' + str(enabled)
    test.main_filename = test.obj_dir + '/' + test.vm_prefix + '__main.cpp'
    test.verilator_flags = ['-cc', '-Mdir', test.obj_dir, '--debug-check']
    test.compile(verilator_flags2=[
        '--binary',
        '--stats',
        '--output-groups',
        '4',
        '--output-groups-stable',
        '--output-split',
        '16',
        '--output-split-cfuncs',
        '8',
        '--output-groups-library',
        str(enabled),
    ],
                 v_flags2=['-v', 't/t_emit_library_off_lib.sv'])
    stats = test.obj_dir + '/' + test.vm_prefix + '__stats.txt'
    if enabled:
        test.file_grep(stats, r'EmitC, Library include module searches\s+[1-9][0-9]*')
    else:
        # Sum statistics omit zero values. Reverting the guard emits a nonzero entry.
        test.file_grep_not(stats, r'EmitC, Library include module searches')
    test.execute()

test.passes()
