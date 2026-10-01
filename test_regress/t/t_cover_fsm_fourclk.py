#!/usr/bin/env python3
# DESCRIPTION: Verilator: FSM coverage follows four-state clock edges
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('simulator')

test.compile(
    verilator_flags2=['--binary', '--timing', '--fourstate', '--coverage-fsm', '-Wno-FUTURE'])
test.execute(all_run_flags=['+verilator+coverage+file+' + test.obj_dir + '/coverage.dat'])

coverage = test.obj_dir + '/coverage.dat'
test.file_grep(coverage, r'v_fsm_state/.*state::IDLE.* 2$')
test.file_grep(coverage, r'v_fsm_state/.*state::BUSY.* 2$')
test.file_grep(coverage, r'v_fsm_state/.*state::DONE.* 2$')
test.file_grep(coverage, r'v_fsm_arc/.*ANY->IDLE\[reset_include\].* 1$')
test.file_grep(coverage, r'v_fsm_arc/.*IDLE->BUSY.* 2$')
test.file_grep(coverage, r'v_fsm_arc/.*BUSY->DONE.* 2$')
test.file_grep(coverage, r'v_fsm_arc/.*DONE->IDLE.* 2$')

test.passes()
