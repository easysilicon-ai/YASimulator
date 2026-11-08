#!/usr/bin/env python3
# DESCRIPTION: Verilator: Library provenance survives preprocessor source locations
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import re

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_library_source_origin.sv'
flags = [
    '--binary', '-fno-inline', '--output-groups', '4', '--output-groups-library', '1',
    '--output-groups-stable'
]
for extra in [['+define+NO_DELAY', '-CFLAGS', '-std=c++14'],
              [
                  '+define+NO_DELAY', '--fourstate', '-Wno-FUTURE', '--protect-ids', '-CFLAGS',
                  '-std=c++14'
              ], ['--no-timing', '+define+NO_DELAY', '-CFLAGS', '-std=c++14'],
              [
                  '--no-timing', '+define+NO_DELAY', '--fourstate', '-Wno-FUTURE', '--protect-ids',
                  '-CFLAGS', '-std=c++14'
              ], [], ['--fourstate', '-Wno-FUTURE'], ['--protect-ids'],
              ['--fourstate', '-Wno-FUTURE', '--protect-ids']]:
    test.compile(verilator_flags2=flags + extra,
                 v_flags2=['-v', 't/t_library_source_origin_lib.sv'])
    test.execute()
    if '+define+NO_DELAY' in extra:
        with open(test.obj_dir + '/' + test.vm_prefix + '_classes.mk', encoding='utf8') as classes:
            if 'VM_TIMING = 0' not in classes.read():
                test.error('Delay-free library must not require the timing runtime')
    if '--protect-ids' not in extra:
        assignments = test.obj_dir + '/' + test.vm_prefix + '__vm_classes_Lib_stable.dat'
        test.file_grep(assignments, r'\bV__verilator_library_origin_library__0\b')
        test.file_grep(assignments, r'origin_library.*Worker')
        test.file_grep(assignments, r'origin_library.*Registry')
        test.file_grep_not(assignments, r'origin_project|ProjectWorker')
        project_registry_seen = False
        for header_name in test.glob_some(
                test.obj_dir + '/V__verilator_library_origin_library*Registry*__Vclpkg.h'):
            with open(header_name, encoding='utf8') as header:
                contents = header.read()
            if 'origin_project__03a__03aProjectWorker' in contents:
                project_registry_seen = True
                stem = header_name.rsplit('/', 1)[-1][:-2]
                test.file_grep_not(assignments, re.escape(stem))
        if not project_registry_seen:
            test.error('Expected a project-dependent specialization outside cached library units')

test.passes()
