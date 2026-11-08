#!/usr/bin/env python3
# DESCRIPTION: Verilator: Library dynamic frames retain their lexical class owner
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import re

import vltest_bootstrap


def active_frames():
    with open(test.obj_dir + '/' + test.vm_prefix + '__verFiles.dat', encoding='utf8') as output:
        return set(
            re.findall(r'^T[^\n]* "([^"\n]*__VDynScope_z[^"\n]*__Vclpkg\.h)"$', output.read(),
                       re.MULTILINE))


test.scenarios('vlt')
test.top_filename = 't/t_fork_library_scope.sv'
flags = [
    '--binary', '--no-skip-identical', '--output-groups', '4', '--output-groups-library', '1',
    '--output-groups-stable'
]
for extra in [[], ['--fourstate', '-Wno-FUTURE'], ['--protect-ids'],
              ['--fourstate', '-Wno-FUTURE', '--protect-ids'], ['--coverage-line']]:
    test.compile(verilator_flags2=flags + extra, v_flags2=['-v', 't/t_fork_library_scope_lib.sv'])
    test.execute(all_run_flags=['+verilator+coverage+file+' + test.obj_dir + '/coverage.dat'])
    if not extra:
        original_frames = active_frames()
        if not original_frames:
            test.error('No generated library dynamic frames found')
        test.compile(verilator_flags2=flags + ['+define+ADD_WORKER'],
                     v_flags2=['-v', 't/t_fork_library_scope_lib.sv'])
        test.execute(all_run_flags=['+verilator+coverage+file+' + test.obj_dir + '/coverage.dat'])
        frames = active_frames()
        if not original_frames < frames:
            test.error('Adding a specialization must retain previous library frame names')

test.passes()
