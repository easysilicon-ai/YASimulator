#!/usr/bin/env python3
# DESCRIPTION: Verilator: Associative array defaults and side effects with X/Z keys
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

flags = ['--binary', '--fourstate', '-Wno-FUTURE']
for extra in [[], ['--protect-ids'], ['--output-groups', '4', '--output-groups-library', '1']]:
    test.compile(verilator_flags2=flags + extra)
    test.execute()

test.passes()
