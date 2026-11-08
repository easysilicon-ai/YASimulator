#!/usr/bin/env python3
# DESCRIPTION: Verilator: Explicit coverage bins retain dynamic and wide exclusions
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

import coverage_covergroup_common

test.scenarios('vlt')

for flags in ([], ['--fourstate', '-Wno-FUTURE', '-DTEST_FOURSTATE']):
    coverage_covergroup_common.run(test, verilator_flags2=flags)
