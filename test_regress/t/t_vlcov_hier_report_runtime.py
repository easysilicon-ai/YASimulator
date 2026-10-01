#!/usr/bin/env python3
# DESCRIPTION: Verilator: Runtime hierarchy report with per-instance coverage data
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3,
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

from coverage_common import init_log, run_vlcov, vlcov_run_context

test.scenarios('simulator')

if not test.have_coroutines:
    test.skip("Test requires Coroutines; ignore error since not available")

test.compile(top_filename="t/t_vlcov_hier_report_runtime.v",
             verilator_flags2=[
                 "--binary",
                 "--coverage",
                 "--coverage-fsm",
                 "--coverage-per-instance",
                 "--top-module",
                 "tb",
                 "--timing",
             ])

test.execute(all_run_flags=[" +verilator+coverage+file+" + test.obj_dir + "/coverage.dat"])

# Explicit self-assignments are FSM arcs even though they do not enter a new state.
test.file_grep(test.obj_dir + "/coverage.dat",
               r'fsm_arc.*tb\.cluster_a\.u_core\.state_q::S_ERR->S_ERR.* 0$')
test.file_grep(test.obj_dir + "/coverage.dat",
               r'fsm_arc.*tb\.cluster_b\.u_core\.state_q::S_ERR->S_ERR.* 2$')

summary_log = test.obj_dir + "/summary.log"
hier_log = test.obj_dir + "/hierarchy.log"
combined_log = test.obj_dir + "/vlcov.log"

init_log(combined_log)
run_vlcov(vlcov_run_context(test, combined_log, summary_log),
          "verilator_coverage --report summary coverage.dat",
          args=["--report", "summary", test.obj_dir + "/coverage.dat"])
run_vlcov(vlcov_run_context(test, combined_log, hier_log),
          "verilator_coverage --report hierarchy --levels 3 coverage.dat",
          args=["--report", "hierarchy", "--levels", "3", test.obj_dir + "/coverage.dat"])

test.files_identical(combined_log, test.golden_filename)

# The opt-in report includes the two reset arcs excluded from default percentages.
included_log = test.obj_dir + "/included.log"
included_summary_log = test.obj_dir + "/included-summary.log"
included_hier_log = test.obj_dir + "/included-hierarchy.log"
init_log(included_log)
run_vlcov(vlcov_run_context(test, included_log, included_summary_log),
          "verilator_coverage --include-reset-arcs --report summary coverage.dat",
          args=["--include-reset-arcs", "--report", "summary", test.obj_dir + "/coverage.dat"])
run_vlcov(vlcov_run_context(test, included_log, included_hier_log),
          "verilator_coverage --include-reset-arcs --report hierarchy --levels 3 coverage.dat",
          args=[
              "--include-reset-arcs", "--report", "hierarchy", "--levels", "3",
              test.obj_dir + "/coverage.dat"
          ])
test.file_grep(included_summary_log, r'fsm_arc\s+: 68\.2% \(15/22\)')
test.file_grep(included_hier_log, r'fsm_arc\s+: 68\.2% \(15/22\)')
test.file_grep(included_hier_log, r'fsm_arc\s+: 54\.5% \( 6/11\)')
test.file_grep(included_hier_log, r'fsm_arc\s+: 81\.8% \( 9/11\)')

test.passes()
