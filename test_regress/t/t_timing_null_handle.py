#!/usr/bin/env python3
# DESCRIPTION: Verilator: Null handles across intra-assignment delays
#
# This file ONLY is placed under the Creative Commons Public Domain.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: CC0-1.0

import vltest_bootstrap

test.scenarios('vlt')

for flags in ([], ['--fourstate', '-Wno-FUTURE']):
    test.compile(verilator_flags2=['--binary', *flags])
    test.execute()
test.passes()
