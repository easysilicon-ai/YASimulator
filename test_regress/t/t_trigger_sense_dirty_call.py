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

test.compile(verilator_flags2=['--binary', '--timing', '-fno-inline-funcs', '-Wno-IMPURE', '--stats'])

test.file_grep(test.stats, r"Scheduling, 'act' sense trigger words tracked\s+4")
# Post updates behind scheduler gates are grouped under one test per word
test.file_grep(test.stats, r"Scheduling, 'act' sense trigger updates grouped\s+255")
test.file_grep(test.stats, r"Scheduling, 'act' sense trigger update groups\s+5")

test.execute()

test.passes()
