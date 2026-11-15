#!/usr/bin/env python3
# DESCRIPTION: Verilator: Serial MTask runtime argument
#
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vltmt')
test.top_filename = 't/t_threads_serial_mode.v'
test.pli_filename = 't/t_threads_serial_mode.cpp'
test.compile(make_main=False,
             threads=2,
             verilator_flags2=['--exe', test.pli_filename, '--no-threads-coarsen',
                               '--threads-dpi', 'all'])
test.execute(all_run_flags=['+verilator+mtasks+serial'])
test.passes()
