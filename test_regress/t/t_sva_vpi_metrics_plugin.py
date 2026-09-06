#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.compile(make_pli=True, verilator_flags2=['--assert', '--binary', '--timing', '--vpi'])
test.execute(all_run_flags=[
    '+verilator+vpi+' + test.obj_dir + '/libvpi.so:sva_metrics_bootstrap',
    '+sva_metrics_match=a_metric',
    '+sva_metrics_expect_matches=1',
    '+sva_metrics_min_nonvacuous=1',
    '+sva_metrics_max_failures=0',
])
test.file_grep(
    test.run_log_filename,
    r'SVA_METRICS_SUMMARY matched=1 active=1 attempts=\d+ successes=1 failures=0 '
    r'vacuous=\d+ disabled=\d+ killed=0 nonvacuous=1')
test.passes()
