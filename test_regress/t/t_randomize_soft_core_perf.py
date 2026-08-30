#!/usr/bin/env python3
# DESCRIPTION: Verilator: Bounded solver queries when relaxing many compatible soft constraints
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import re

import vltest_bootstrap

test.scenarios('vlt')

if not test.have_solver:
    test.skip("No constraint solver installed")

test.compile()

solver_log = test.obj_dir + "/solver.log"
test.execute(all_run_flags=['+verilator+solver+file+' + solver_log])
test.file_grep(test.run_log_filename, r'All Finished')

# Startup probe, priority-preserving batched soft selection, primary model, and
# diversity attempts.  A linear soft scan takes over thirty-five checks here.
solver_queries = len(re.findall(r'^  \(check-sat(?:-assuming)?',
                                test.file_contents(solver_log), re.MULTILINE))
if solver_queries > 18:
    test.error("Too many solver queries for soft relaxation: " + str(solver_queries))

test.passes()
