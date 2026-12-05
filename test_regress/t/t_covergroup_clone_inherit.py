#!/usr/bin/env python3
# DESCRIPTION: Verilator: Inherited embedded covergroups in separate C++ files
#
# This file ONLY is placed under the Creative Commons Public Domain.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: CC0-1.0

import vltest_bootstrap

import coverage_covergroup_common

test.scenarios('vlt')

for flags in ([], ['--fourstate', '-Wno-FUTURE']):
    coverage_covergroup_common.run(test,
                                   verilator_flags2=[
                                       '--output-groups-stable',
                                       '--output-split',
                                       '1000',
                                       '--output-groups',
                                       '32',
                                       *flags,
                                   ])
