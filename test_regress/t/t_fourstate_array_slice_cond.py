#!/usr/bin/env python3
# DESCRIPTION: Verilator: Four-state fixed-array slices and conditional expressions

# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('simulator')

test.compile(timing_loop=True,
             verilator_flags2=['--fourstate', '--timing', '-Wno-FUTURE'])

test.execute()

test.passes()
