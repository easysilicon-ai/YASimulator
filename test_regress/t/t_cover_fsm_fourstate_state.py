#!/usr/bin/env python3
# DESCRIPTION: Verilator: Four-state FSM state and arc coverage
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import os

import vltest_bootstrap

test.scenarios('simulator')

test.compile(verilator_flags2=[
    '--binary', '--timing', '--fourstate', '--coverage-fsm', '-Wno-FUTURE', '-Wno-CASEWITHX'
])
test.execute(all_run_flags=['+verilator+coverage+file+' + test.obj_dir + '/coverage.dat'])

coverage = test.obj_dir + '/coverage.dat'
test.file_grep(coverage, r"v_fsm_state/.*state::2'h0.* 2$")
test.file_grep(coverage, r"v_fsm_state/.*state::2'bx.* 2$")
test.file_grep(coverage, r"v_fsm_state/.*state::2'bz.* 1$")
test.file_grep(coverage, r"v_fsm_state/.*state::2'h3.* 0$")
test.file_grep(coverage, r"v_fsm_arc/.*ANY->2'h0\[reset_include\].* 1$")
test.file_grep(coverage, r"v_fsm_arc/.*2'h0->2'bx.* 2$")
test.file_grep(coverage, r"v_fsm_arc/.*2'bx->2'bz.* 1$")
test.file_grep(coverage, r"v_fsm_arc/.*2'bz->2'h0.* 1$")
test.file_grep(coverage, r"v_fsm_arc/.*2'h3->2'h0.* 0$")
test.file_grep(coverage, r"v_fsm_state/.*wide_state::65'h.* 2$")
test.file_grep(coverage, r"v_fsm_state/.*wide_state::65'b.*xxxx.* 2$")
test.file_grep(coverage, r"v_fsm_state/.*wide_state::65'b.*zzzz.* 1$")
test.file_grep(coverage, r"v_fsm_arc/.*wide_state::ANY->65'h.*\[reset_include\].* 1$")
test.file_grep(coverage, r"v_fsm_arc/.*wide_state::65'h.*->65'b.*xxxx.* 2$")
test.file_grep(coverage, r"v_fsm_arc/.*wide_state::65'b.*xxxx->65'b.*zzzz.* 1$")
test.file_grep(coverage, r"v_fsm_arc/.*wide_state::65'b.*zzzz->65'h.* 1$")
test.file_grep_not(coverage, r'v_fsm_.*mixed_state')
test.file_grep_not(coverage, r'v_fsm_.*mixed_default_state')

report = test.obj_dir + '/coverage-summary.log'
test.run(cmd=[
    os.environ['VERILATOR_ROOT'] + '/bin/verilator_coverage', '--report', 'summary', '--annotate',
    test.obj_dir + '/annotated', '--annotate-points', '--annotate-all', coverage
],
         logfile=report,
         tee=False,
         verilator_run=True)
test.file_grep(report, r'fsm_state\s+: 85\.7% \(6/7\)')
test.file_grep(report, r'fsm_arc\s+: 85\.7% \(6/7\)')
annotated = test.obj_dir + '/annotated/t_cover_fsm_fourstate_state.v'
test.file_grep(annotated, r"%000000.*fsm_state t\.state::2'h3.*UNCOVERED")
test.file_grep(annotated, r"%000001.*fsm_arc t\.state::2'bx->2'bz")

test.passes()
