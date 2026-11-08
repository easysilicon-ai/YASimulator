#!/usr/bin/env python3
# DESCRIPTION: Verilator: Dynamic coverage bounds with unequal operand widths
#
# This file ONLY is placed under the Creative Commons Public Domain.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: CC0-1.0

import vltest_bootstrap

import coverage_covergroup_common

test.scenarios('vlt')

for flags in ([], ['--fourstate', '-Wno-FUTURE', '-DTEST_FOURSTATE']):
    coverage_covergroup_common.run(test, verilator_flags2=flags)
