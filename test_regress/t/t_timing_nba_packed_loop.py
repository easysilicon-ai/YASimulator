#!/usr/bin/env python3
# DESCRIPTION: Verilator: Timed packed-select NBAs retain every loop iteration
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt', 'vltmt')

test.compile(verilator_flags2=['--binary', '--timing', '--fourstate', '-Wno-FUTURE'],
             threads=2 if test.vltmt else 1)

test.execute()

test.passes()
