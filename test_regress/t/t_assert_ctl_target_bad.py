#!/usr/bin/env python3
# DESCRIPTION: Verilator: Malformed hierarchical assertion-control targets
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_assert_ctl_hierarchical_bad.v'

test.lint(expect_filename=test.golden_filename,
          verilator_flags2=['--assert', '--error-limit', '100',
                            '+define+TEST_TARGET_SHAPE'], fails=True)

test.passes()
