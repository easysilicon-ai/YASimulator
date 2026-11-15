#!/usr/bin/env python3
# DESCRIPTION: Verilator: Sparse static named-event trigger groups
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt_all')

test.compile(verilator_flags2=[
    '--binary',
    '--stats',
    '--output-split-cfuncs',
    '5',
    '--output-groups',
    '4',
    '--output-groups-stable',
])

test.file_grep(test.stats, r"Scheduling, 'act' event triggers registered\s+(\d+)", 130)
test.file_grep(test.stats, r"Scheduling, 'act' event trigger words registered\s+(\d+)", 3)

test.execute()

test.passes()
