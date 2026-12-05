#!/usr/bin/env python3
# DESCRIPTION: Verilator: Explicit clocking writes repeat unchanged output values
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

# Two clocking blocks deliberately share one output signal.
flags = ['--binary', '--timing', '-Wno-MULTIDRIVEN']

test.compile(verilator_flags2=flags)
test.execute()

test.compile(verilator_flags2=flags + ['--fourstate', '+define+FOURSTATE', '-Wno-FUTURE'])
test.execute()

test.compile(verilator_flags2=flags + ['--protect-ids'])
test.execute()

test.compile(verilator_flags2=flags +
             ['--fourstate', '--protect-ids', '+define+FOURSTATE', '-Wno-FUTURE'])
test.execute()

test.passes()
