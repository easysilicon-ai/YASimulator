#!/usr/bin/env python3
# DESCRIPTION: Verilator: Library waits use a project-independent scheduler ABI
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import os
import re
import shutil

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_library_trigger_abi.sv'
base_dir = test.obj_dir
base_prefix = test.vm_prefix
flags = [
    '--timing', '--coverage-line', '--output-groups', '4', '--output-groups-library', '1',
    '--output-groups-stable'
]
library = ['-v', 't/t_library_trigger_abi_lib.sv']


def library_units():
    units = []
    with open(test.obj_dir + '/' + test.vm_prefix + '_classes.mk', encoding='utf8') as makefile:
        in_library = False
        for line in makefile:
            if line.startswith('VM_CLASSES_LIBRARY_'):
                in_library = True
            elif in_library and line.startswith('  '):
                units.append(line.split()[0])
            else:
                in_library = False
    return units


for index, extra in enumerate(
    [[], ['--fourstate', '-Wno-FUTURE'], ['--protect-ids', '--protect-key', 'trigger-abi'],
     ['--fourstate', '-Wno-FUTURE', '--protect-ids', '--protect-key', 'trigger-abi']]):
    cache_dir = os.path.abspath(base_dir + '_cache_' + str(index))
    shutil.rmtree(cache_dir, ignore_errors=True)
    make_flags = ['OBJCACHE=', 'VM_PCH_CACHE=', 'VM_LIBRARY_CACHE=' + cache_dir]
    profile_flags = flags + extra
    if index == 0:
        profile_flags += ['--dump-tree', '--dump-tree-json']
    snapshots = {}
    units = []
    for project in ['Alpha', 'Beta']:
        project_flags = profile_flags + (['+define+ADD_PROJECT_WAITER']
                                         if project == 'Beta' else [])
        test.obj_dir = base_dir + '_' + str(index) + '_' + project
        test.vm_prefix = base_prefix + project
        test.mkdir_ok(test.obj_dir)
        test.main_filename = test.obj_dir + '/' + test.vm_prefix + '__main.cpp'
        test.verilator_flags = [
            '-cc', '-Mdir', test.obj_dir, '--fdedup', '--debug-check', '--comp-limit-members', '10'
        ]
        test.compile(verilator_flags2=project_flags,
                     v_flags2=library,
                     timing_loop=True,
                     verilator_make_gmake=False)
        if index == 0:
            test.file_grep(test.glob_one(test.obj_dir + '/*_sched.tree'), r'\[SYMSBRIDGE\]')
            test.file_grep(test.glob_one(test.obj_dir + '/*_sched.tree.json'),
                           r'"isSymsBridge":true')
        if project == 'Alpha':
            units = library_units()
            if len(units) <= 2:
                test.error('Expected waiting class implementation in cached library units')
            filenames = [
                name for name in test.glob_some(test.obj_dir + '/V__verilator_library*.cpp')
                if '__Syms' not in os.path.basename(name)
            ]
            filenames += [
                name for name in test.glob_some(test.obj_dir + '/V__verilator_library*.h')
                if '__Syms' not in os.path.basename(name) and not name.endswith('__ProjectAbi.h')
            ]
            for filename in filenames:
                with open(filename, 'rb') as source:
                    snapshots[os.path.basename(filename)] = source.read()
        else:
            for name, contents in snapshots.items():
                with open(test.obj_dir + '/' + name, 'rb') as source:
                    if source.read() != contents:
                        test.error('Changing project prefix modified cached library file: ' + name)
        for unit in library_units():
            for suffix in ['.o', '.d', '.manifest.json']:
                filename = test.obj_dir + '/' + unit + suffix
                if os.path.isfile(filename):
                    os.unlink(filename)
        test.compile(verilator_flags2=project_flags,
                     v_flags2=library,
                     timing_loop=True,
                     make_flags=make_flags)
        test.execute()
        if project == 'Beta':
            for unit in units:
                test.file_grep(test.obj_dir + '/vlt_gcc.log',
                               r'library cache hit: ' + re.escape(unit + '.cpp'))

test.passes()
