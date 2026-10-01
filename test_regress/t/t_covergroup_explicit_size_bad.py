#!/usr/bin/env python3
# DESCRIPTION: Verilator: Diagnose invalid explicit coverage bin array sizes
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.lint(verilator_flags2=['--coverage'], expect_filename=test.golden_filename, fails=True)
test.passes()
