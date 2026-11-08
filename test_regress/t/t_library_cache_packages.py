#!/usr/bin/env python3
# DESCRIPTION: Verilator: Cache a library independently of additional library packages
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
if not test.have_solver:
    test.skip('No constraint solver installed')
test.top_filename = 't/t_library_cache_packages.sv'
base_dir = test.obj_dir
flags = [
    '--timing', '--coverage-line', '--coverage-expr', '--output-groups', '4',
    '--output-groups-library', '1', '--output-groups-stable', '-fno-inline'
]
library = ['-v', 't/t_library_cache_packages_lib.sv']


def select_directory(name):
    test.obj_dir = base_dir + '_' + name
    test.mkdir_ok(test.obj_dir)
    test.main_filename = test.obj_dir + '/' + test.vm_prefix + '__main.cpp'
    test.verilator_flags = [
        '-cc', '-Mdir', test.obj_dir, '--fdedup', '--debug-check', '--comp-limit-members', '10'
    ]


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


for index, extra_flags in enumerate(
    [[], ['--fourstate', '-Wno-FUTURE'], ['--protect-ids', '--protect-key', 'cache-packages'],
     ['--fourstate', '-Wno-FUTURE', '--protect-ids', '--protect-key', 'cache-packages']]):
    cache_dir = os.path.abspath(base_dir + '_cache_' + str(index))
    shutil.rmtree(cache_dir, ignore_errors=True)
    make_flags = ['OBJCACHE=', 'VM_PCH_CACHE=', 'VM_LIBRARY_CACHE=' + cache_dir]
    select_directory(str(index) + '_first')
    test.compile(verilator_flags2=flags + extra_flags,
                 v_flags2=library,
                 timing_loop=True,
                 verilator_make_gmake=False)
    if '--protect-ids' not in extra_flags:
        worker_header = test.obj_dir + '/V__verilator_library_cache_core__03a__03aWorker__Vclpkg.h'
        test.file_grep(worker_header, r'virtual void __VnoInFunc_set_state\(')
        test.file_grep(worker_header, r'virtual VlCoroutine __VnoInFunc_step\(')
    for unit in library_units():
        for suffix in ['.o', '.d', '.manifest.json']:
            filename = test.obj_dir + '/' + unit + suffix
            if os.path.isfile(filename):
                os.unlink(filename)
    test.compile(verilator_flags2=flags + extra_flags,
                 v_flags2=library,
                 timing_loop=True,
                 make_flags=make_flags)
    test.execute()
    units = library_units()
    if not units:
        test.error('Expected independently cached library translation units')
    snapshots = {}
    for unit in units:
        with open(test.obj_dir + '/' + unit + '.cpp', 'rb') as source:
            snapshots[unit] = source.read()
    headers = {}
    for filename in test.glob_some(test.obj_dir + '/V__verilator_library_*.h'):
        if '__Syms' in os.path.basename(filename) or filename.endswith('__ProjectAbi.h'):
            continue
        with open(filename, 'rb') as header:
            headers[os.path.basename(filename)] = header.read()

    select_directory(str(index) + '_extra')
    extra_sources = library + ['-v', 't/t_library_cache_packages_extra.sv']
    extra_flags = flags + extra_flags + ['+define+ADD_EXTRA_LIBRARY', '+define+PRINT_LIBRARY']
    test.compile(verilator_flags2=extra_flags,
                 v_flags2=extra_sources,
                 timing_loop=True,
                 verilator_make_gmake=False)
    for name, contents in headers.items():
        with open(test.obj_dir + '/' + name, 'rb') as header:
            if header.read() != contents:
                test.error('Additional library package modified existing header: ' + name)
    extra_units = library_units()
    for unit, contents in snapshots.items():
        if unit not in extra_units:
            test.error('Additional library package changed a cached translation unit: ' + unit)
        with open(test.obj_dir + '/' + unit + '.cpp', 'rb') as source:
            if source.read() != contents:
                test.error('Additional library package changed cached source: ' + unit)
        for suffix in ['.o', '.d', '.manifest.json']:
            filename = test.obj_dir + '/' + unit + suffix
            if os.path.isfile(filename):
                os.unlink(filename)
    test.compile(verilator_flags2=extra_flags,
                 v_flags2=extra_sources,
                 timing_loop=True,
                 make_flags=make_flags)
    test.execute()
    for unit in units:
        test.file_grep(test.obj_dir + '/vlt_gcc.log',
                       r'library cache hit: ' + re.escape(unit + '.cpp'))

select_directory('no_timing')
test.compile(verilator_flags2=flags + ['--no-timing', '+define+NO_DELAY', '-CFLAGS', '-std=c++14'],
             v_flags2=library,
             timing_loop=True)
test.execute()

test.passes()
