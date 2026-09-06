#!/usr/bin/env python3
# DESCRIPTION: Verilator: Assertion VPI pre-evaluation discovery without module inlining
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't_sva_assertion_vpi.v'
test.pli_filename = 't/t_sva_assertion_vpi.cpp'

test.compile(make_top_shell=False,
             make_main=False,
             verilator_flags2=[
                 '--assert --exe --timing --vpi --no-l2name --fno-inline --output-split 20',
                 test.pli_filename, 't/TestVpiMain.cpp'
             ])

test.execute(expect_filename='t/t_sva_assertion_vpi.out')

test.passes()
