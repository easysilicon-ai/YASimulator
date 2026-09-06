#!/usr/bin/env python3
# DESCRIPTION: Verilator: Hierarchical assertion-control scope and level selection

# This file ONLY is placed under the Creative Commons Public Domain.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: CC0-1.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile(verilator_flags2=['--binary', '--assert', '--timing'])
test.execute()

test.passes()
