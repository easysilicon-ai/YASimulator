#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('simulator')
test.compile(threads=2 if test.vltmt else 1,
             make_main=False,
             verilator_flags2=[
                 '--binary',
                 '--stats',
                 '--output-split-cfuncs',
                 '256',
                 '--comp-limit-blocks',
                 '8',
                 '-fno-inline-cfuncs',
                 '-fno-reloop',
             ])
test.execute()
if test.vlt_all:
    test.file_grep(test.stats, r'Optimizations, Wide exit regions split\s+(\d+)', 7)
test.passes()
