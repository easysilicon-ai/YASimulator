#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile(verilator_flags2=['--binary', '--stats'])

test.execute(check_finished=True)

# Every assertion now has independently controllable runtime state. Checks for different
# assertion handles must remain distinct so a selective $assertoff/VPI operation cannot affect
# a sibling. Pure control flow can still be hoisted around each individual check.
test.file_grep(test.stats, r'Assertions, assertOn checks combined\s+(\d+)', 0)
test.file_grep(test.stats, r'Assertions, assertOn checks hoisted\s+(\d+)', 32)

test.passes()
