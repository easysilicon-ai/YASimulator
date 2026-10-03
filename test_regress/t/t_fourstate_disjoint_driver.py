#!/usr/bin/env python3
# DESCRIPTION: Verilator: Compact resolution of disjoint four-state packed-select drivers
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.compile(verilator_flags2=['--binary', '--fourstate', '--timing', '-Wno-FUTURE'])

wide_temp_decls = 0
for filename in test.glob_some(test.obj_dir + "/" + test.vm_prefix + "*.cpp"):
    with open(filename, encoding='utf-8') as fileh:
        wide_temp_decls += fileh.read().count('VlWide<16>/*511:0*/ __Vtemp_')
if wide_temp_decls > 256:
    test.error("Disjoint packed-select drivers generated too many wide temporaries: "
               + str(wide_temp_decls))

test.execute()
test.passes()
