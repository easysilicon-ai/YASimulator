#!/usr/bin/env python3
# DESCRIPTION: Verilator: Embedded covergroup with multiple constructor-dependent array bins
#
# This file ONLY is placed under the Creative Commons Public Domain.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: CC0-1.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile(v_flags=['--coverage', '--fourstate', '-Wno-FUTURE'])
test.execute()
test.passes()
