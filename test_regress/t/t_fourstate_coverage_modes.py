#!/usr/bin/env python3
# DESCRIPTION: Verilator: Four-state coverage modes run together
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt', 'vltmt')
test.compile(verilator_flags2=[
    '--binary', '--timing', '--assert', '--fourstate', '--coverage-line', '--coverage-toggle',
    '--coverage-expr', '--coverage-fsm', '--coverage-user', '-Wno-FUTURE'
])
test.execute(all_run_flags=['+verilator+coverage+file+' + test.obj_dir + '/coverage.dat'])
coverage = test.obj_dir + '/coverage.dat'
test.file_grep(coverage, r'v_line/t.* [1-9][0-9]*$')
test.file_grep(coverage, r'v_toggle/t.*a:0->1.* [1-9][0-9]*$')
test.file_grep(coverage, r'v_toggle/t.*b:1->0.* 1$')
test.file_grep(coverage, r'v_toggle/t.*observed\[0\]:0->1.* 1$')
test.file_grep(coverage, r'v_toggle/t.*observed\[0\]:1->0.* 3$')
test.file_grep(coverage, r'v_toggle/t.*wide\[64\]:0->1.* 1$')
test.file_grep(coverage, r'v_toggle/t.*wide\[32\]:0->1.* 1$')
test.file_grep(coverage, r'v_toggle/t.*wide\[32\]:1->0.* 3$')
test.file_grep(coverage, r'v_branch/t.*if.* [1-9][0-9]*$')
test.file_grep(coverage, r'v_expr/t.*clk==0.* [1-9][0-9]*$')
test.file_grep(coverage, r'v_fsm_state/t.*state::BUSY.* [1-9][0-9]*$')
test.file_grep(coverage, r'v_fsm_arc/t.*BUSY->DONE.* [1-9][0-9]*$')
test.file_grep(coverage, r'l\x0227.*v_user/t.* 3$')
test.file_grep(coverage, r'l\x0228.*v_user/t.* 0$')
test.file_grep(coverage, r'l\x0229.*v_user/t.* 1$')
test.file_grep(coverage, r'l\x0230.*v_user/t.* 1$')
test.file_grep(coverage, r'l\x0245.*v_user/t.* 1$')
test.file_grep(coverage, r'v_covergroup.*cp\.unknown\x27 [1-9][0-9]*$')
test.file_grep(coverage, r'v_covergroup.*cp\.highz\x27 [1-9][0-9]*$')
report = test.obj_dir + '/coverage-summary.log'
test.run(cmd=[
    os.environ['VERILATOR_ROOT'] + '/bin/verilator_coverage', '--report', 'summary', '--annotate',
    test.obj_dir + '/annotated', '--annotate-points', '--annotate-all', '--annotate-min', '1',
    coverage
],
         logfile=report,
         tee=False,
         verilator_run=True)
test.file_grep(report, r'user\s+: 80\.0% \( *4/ *5\)')
annotated = test.obj_dir + '/annotated/t_fourstate_coverage_modes.v'
test.file_grep(annotated, r' 000003 +cover property \(@\(posedge clk\) !rst && a\);')
test.file_grep(annotated, r'%000000 +cover property \(@\(posedge clk\) !rst && a && b\);')
test.file_grep(annotated, r" 000001 +cover property \(@\(posedge clk\) observed === 2'b0x\);")
test.file_grep(annotated, r" 000001 +cover property \(@\(posedge clk\) observed === 2'b0z\);")
test.passes()
