#!/usr/bin/env python3
# DESCRIPTION: Verilator: Unsupported four-state language constructs
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.compile(
    verilator_flags2=['--cc', '--fourstate', '--timing', '-Wno-FUTURE',
                      '-Wno-DECLFILENAME', '-Wno-MULTIDRIVEN'],
    fails=True,
    expect_filename=test.golden_filename)
test.passes()
