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

for flags in ([], ['--fourstate', '-Wno-FUTURE', '-DTEST_FOURSTATE']):
    test.compile(verilator_flags2=['--binary', '--output-split-cfuncs', '128'] + flags)
    split_regions = set()
    pattern = test.obj_dir + '/' + test.vm_prefix + '___024root*.cpp'
    for filename in test.glob_some(pattern):
        with open(filename, encoding='utf8') as cpp_file:
            cpp = cpp_file.read()
        if 'virtual interface member: unused_if.__PVT__data' in cpp:
            test.error('Generated unused virtual-interface trigger in ' + filename)
        for match in re.finditer(
                r'^void \w+___eval_triggers_vec__(ico|act)(__\d+)?'
                r'\([^)]*\) \{\n(.*?)^\}',
                cpp, re.MULTILINE | re.DOTALL):
            # Late-added VIF comparisons must move into the split helpers too.
            if '__Vtrigprevvif_' in match[3]:
                if not match[2]:
                    test.error('Unsplit virtual-interface triggers in ' + match[1])
                split_regions.add(match[1])
    if split_regions != {'ico', 'act'}:
        test.error('Missing split VIF trigger helpers: ' + str(split_regions))
    test.execute()

test.passes()
