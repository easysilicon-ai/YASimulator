#!/usr/bin/env python3
# DESCRIPTION: Verilator: Four-state queue element storage and mutation
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile(verilator_flags2=['--assert', '--binary', '--coverage-user', '--fourstate',
                               '--timing', '--x-assign', '1', '-Wno-FUTURE',
                               '-Wno-SIDEEFFECT'])
test.execute()

test.passes()
