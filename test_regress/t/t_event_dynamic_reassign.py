#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt', 'vltmt')

test.compile(verilator_flags2=[
    '--binary',
    '--fourstate',
    '-Wno-FUTURE',
    '--output-groups',
    '4',
    '--output-groups-stable',
    '--stats',
    '--timing',
],
             threads=2 if test.vltmt else 1)

test.file_grep(test.stats, r'Timing, dynamic triggers\s+(\d+)', 5)
test.file_grep(test.stats, r'Timing, dynamic direct events\s+(\d+)', 2)
test.file_grep(test.stats, r'Timing, dynamic sampled direct events\s+(\d+)', 0)
test.file_grep(test.stats, r'Timing, dynamic complex events\s+(\d+)', 1)
test.file_grep(test.stats, r'Timing, dynamic ordinary predicates\s+(\d+)', 2)

test.execute()
test.file_grep(test.run_log_filename, r'All Finished')

test.passes()
