#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.compile(verilator_flags2=['--assert', '--binary', '--coverage-user', '--timing'])

normal_log = test.obj_dir + '/vlt_sim_normal.log'
test.execute(logfile=normal_log)
test.file_grep_count(normal_log, r'TLUL_FINAL_FAIL_2', 1)
test.file_grep_not(normal_log, r'TLUL_FINAL_FAIL_[013]')

disabled_log = test.obj_dir + '/vlt_sim_disabled.log'
test.execute(all_run_flags=['+disable_assert_final_checks'], logfile=disabled_log)
test.file_grep_not(disabled_log, r'TLUL_FINAL_FAIL_')
test.passes()
