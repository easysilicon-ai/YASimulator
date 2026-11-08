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

test.scenarios('vlt')

test.compile(verilator_flags2=['--binary', '--timing', '--fourstate',
                               '-fno-inline-funcs', '-Wno-FUTURE', '-Wno-IMPURE'])

definitions = {'run': 0, 'wait_tick': 0, 'wait_tock': 0}
patterns = {
    name: re.compile(r'^VlCoroutine\s+\S+__VnoInFunc_' + name + r'_', re.MULTILINE)
    for name in definitions
}
for filename in test.glob_some(test.obj_dir + '/' + test.vm_prefix + '*.cpp'):
    with open(filename, encoding='utf8') as input_file:
        contents = input_file.read()
        for name, pattern in patterns.items():
            definitions[name] += len(pattern.findall(contents))
    test.file_grep_not(filename, r'Inlined CFunc: .*capture_payload')
for name, count in definitions.items():
    if count != 1:
        test.error('Expected one shared ' + name + ' task body, got ' + str(count))

test.execute()

test.passes()
