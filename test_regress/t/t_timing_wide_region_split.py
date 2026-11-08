#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import re

import vltest_bootstrap

test.scenarios('simulator')


def check_generated():
    helper_defs = 0
    pattern = re.compile(
        r'^void\s+\S+__wide\d+\([^;\n]*\)\s*\{',
        re.MULTILINE)
    capture_pattern = re.compile(
        r'^void\s+\S+__wide\d+\([^;\n]*&[^;\n]*\)\s*\{',
        re.MULTILINE)
    captured_defs = 0
    generated = ''
    for filename in test.glob_some(test.obj_dir + '/' + test.vm_prefix + '*.cpp'):
        with open(filename, encoding='utf8') as input_file:
            contents = input_file.read()
            generated += contents
            helper_defs += len(pattern.findall(contents))
            captured_defs += len(capture_pattern.findall(contents))
    if helper_defs != 35:
        test.error(f'Expected 35 wide region helpers, found {helper_defs}')
    if captured_defs != 34:
        test.error(f'Expected 34 wide helpers with captured locals, found {captured_defs}')
    test.file_grep(test.stats, r'Optimizations, Wide regions split\s+(\d+)', 35)
    test.file_grep(test.obj_dir + '/' + test.vm_prefix
                   + '___024unit__03a__03aWideCls__Vclpkg__0.cpp',
                   r'ordinary_wide__wide\d+\(')
    test.file_grep(test.obj_dir + '/' + test.vm_prefix
                   + '___024unit__03a__03aWideCls__Vclpkg__0.cpp',
                   r'ordinary_many_deep__wide\d+\(')
    if not re.search(r'internal_scope_deep[^\n]*__Vscopep0', generated):
        test.error('Expected internal task with a hidden scope-pointer argument')
    if re.search(r'internal_scope_deep__wide\d+', generated):
        test.error('Internal task with hidden scope pointers was split after V3Descope')


base_flags = [
    '--binary', '--output-split-cfuncs', '100', '--comp-limit-blocks', '8',
    '-fno-inline-cfuncs', '-fno-reloop', '--stats'
]
for extra_flags in [[], ['--fourstate', '-Wno-FUTURE']]:
    test.compile(verilator_flags2=base_flags + extra_flags)
    if test.vlt:
        check_generated()
    test.execute(all_run_flags=['+run'])

test.passes()
