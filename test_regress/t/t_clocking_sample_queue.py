#!/usr/bin/env python3
# DESCRIPTION: Verilator: Bound clocking input sample history without clock events
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt', 'vltmt')

test.compile(make_top_shell=False,
             make_main=False,
             verilator_flags2=['--exe', test.pli_filename, '--no-timing', '-CFLAGS', '-std=c++14'],
             threads=(2 if test.vltmt else 1))
test.execute()
test.passes()
