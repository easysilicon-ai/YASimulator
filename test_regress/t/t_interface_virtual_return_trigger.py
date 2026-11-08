#!/usr/bin/env python3
# DESCRIPTION: Verilator: Interface methods return the nested virtual interface method write triggers
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile(verilator_flags2=['--binary', '--timing'])
test.execute()

test.compile(verilator_flags2=['--binary', '--timing', '--protect-ids'])
test.execute()

test.compile(verilator_flags2=['--binary', '--timing', '--fourstate', '-Wno-FUTURE'])
test.execute()

test.passes()
