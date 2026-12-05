#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vltmt')
test.compile(make_main=False,
             threads=2,
             verilator_flags2=[
                 '--exe', test.pli_filename, '--no-threads-coarsen', '--threads-dpi', 'all',
                 '-CFLAGS', '-std=c++14'
             ])
test.execute()
test.passes()
