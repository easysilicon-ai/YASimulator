#!/usr/bin/env python3
# DESCRIPTION: Verilator: UVM class randomization with a small literal inside set
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import re

import vltest_bootstrap

test.priority(50)
test.scenarios('vlt')

if test.have_dev_gcov:
    test.skip("Test suite intended for full dev coverage without needing this test")
if not test.have_solver:
    test.skip("No constraint solver installed")

test.compile(v_flags2=[
    "--binary",
    test.build_jobs_groups,
    "--CFLAGS -O0",
    "-Wno-fatal",
    "-Wno-TIMESCALEMOD",
    "+incdir+t/uvm",
    "t/uvm/uvm_pkg_all_v1_2_nodpi.svh",
])

solver_log = test.obj_dir + "/solver.log"
test.execute(all_run_flags=[
    '' if test.verbose else '+UVM_NO_RELNOTES',
    '+verilator+solver+file+' + solver_log,
])
test.file_grep(test.run_log_filename, r'All Finished')
# One startup probe and one uniformly pinned primary solve per call.  Finite-domain pins already
# provide distribution diversity, so the solver must not perform redundant diversity attempts.
solver_queries = len(re.findall(r'^  \(check-sat\)$',
                                test.file_contents(solver_log), re.MULTILINE))
if solver_queries != 101:
    test.error("Unexpected solver query count: " + str(solver_queries))

test.passes()
