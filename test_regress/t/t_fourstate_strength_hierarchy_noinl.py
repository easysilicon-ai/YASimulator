#!/usr/bin/env python3
# DESCRIPTION: Verilator: Cross-hierarchy drive strengths without inlining
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't_fourstate_strength_hierarchy.v'
test.compile(
    verilator_flags2=['--binary', '--fourstate', '--timing', '-fno-inline', '-Wno-FUTURE'])
test.execute()
test.passes()
