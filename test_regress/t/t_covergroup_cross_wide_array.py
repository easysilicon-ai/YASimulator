#!/usr/bin/env python3
# DESCRIPTION: Verilator: Cross selection over a wide explicitly-sized array bin
#
# This file ONLY is placed under the Creative Commons Public Domain.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: CC0-1.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile(v_flags=['--coverage', '--fourstate', '-Wno-FUTURE'])
test.execute()
test.passes()
