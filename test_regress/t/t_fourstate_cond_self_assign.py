#!/usr/bin/env python3
# DESCRIPTION: Verilator: Four-state conditional self-assignment elimination
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile(verilator_flags2=['--fourstate', '--inline-mult', '0', '-Wno-FUTURE'])

for filename in test.glob_some(test.obj_dir + '/' + test.vm_prefix + '*.cpp'):
    test.file_grep_not(filename, r'\bvalue = value;')
    test.file_grep_not(filename, r'\bvalue__Vxz = value__Vxz;')

test.execute()

test.passes()
