#!/usr/bin/env python3
# DESCRIPTION: Verilator: Independent library ABI and virtual interface declarations
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_library_abi_types.sv'
base_dir = test.obj_dir


def set_mode_directory(name):
    test.obj_dir = base_dir + '_' + name
    test.mkdir_ok(test.obj_dir)
    test.verilator_flags = [
        '-cc', '-Mdir', test.obj_dir, '--fdedup', '--debug-check', '--comp-limit-members', '10'
    ]
    test.main_filename = test.obj_dir + '/' + test.vm_prefix + '__main.cpp'


for index, extra in enumerate([[], ['--output-groups', '4', '--output-groups-stable']]):
    set_mode_directory('normal_' + str(index))
    test.compile(verilator_flags2=['--binary', '--protect-ids'] + extra,
                 v_flags2=['-v', 't/t_library_abi_types_lib.sv'])
    test.execute()

flags = [
    '--binary', '--output-groups', '4', '--output-groups-library', '1', '--output-groups-stable'
]
sources = ['-v', 't/t_library_abi_types_lib.sv', 't/t_library_abi_types.cpp']
for index, extra in enumerate([[], ['--fourstate', '-Wno-FUTURE'], ['--protect-ids'],
                               ['--fourstate', '-Wno-FUTURE', '--protect-ids']]):
    set_mode_directory('library_' + str(index))
    test.compile(verilator_flags2=flags + extra, v_flags2=sources)
    test.execute()
    if '--protect-ids' not in extra:
        # Shared interface task bodies receive hidden scope pointers. Their caller
        # materializes the project scope addresses and therefore needs the layout.
        source = (test.obj_dir + '/V__verilator_library_library_types__03a__03a'
                  'CellReader__Vclpkg__0.cpp')
        with open(source, encoding='utf8') as implementation:
            contents = implementation.read()
        for header in [test.vm_prefix + '__pch.h', 'V__verilator_library__ProjectAbi.h']:
            if '#include "' + header + '"' not in contents:
                test.error('Hierarchical interface caller needs the project implementation: ' +
                           header)
        getter = test.glob_one(test.obj_dir + '/*Getter*__Vclpkg.h')
        test.file_grep(getter, r'class Vt_library_abi_types_Link;')
        source = (test.obj_dir + '/V__verilator_library_library_types__03a__03a'
                  'InterfaceWorker__Vclpkg__0.cpp')
        with open(source, encoding='utf8') as implementation:
            contents = implementation.read()
        for header in [
                'V__verilator_library__LibAbi.h', 'V__verilator_library_LibraryLink.h',
                'V__verilator_library_ConfigLink.h'
        ]:
            if '#include "' + header + '"' not in contents:
                test.error('Missing independent virtual interface implementation include: ' +
                           header)
        source = (test.obj_dir + '/V__verilator_library_library_types__03a__03a'
                  'ConfigReader__Vclpkg__0.cpp')
        with open(source, encoding='utf8') as implementation:
            if '#include "V__verilator_library_ConfigLink.h"' not in implementation.read():
                test.error('Missing virtual interface include for a returned member expression')
        source = (test.obj_dir + '/V__verilator_library_library_types__03a__03a'
                  'StaticWorker__Vclpkg__0.cpp')
        with open(source, encoding='utf8') as implementation:
            if '#include "V__verilator_library_StaticLink.h"' not in implementation.read():
                test.error(
                    'Missing virtual interface include for inherited static clocking access')

test.passes()
