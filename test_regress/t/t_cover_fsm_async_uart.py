#!/usr/bin/env python3
# DESCRIPTION: Verilator: FSM coverage for an asynchronous-reset UART-style state machine
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('simulator')

test.compile(verilator_flags2=['--cc --coverage'])
test.execute()

test.file_grep(test.obj_dir + '/coverage.dat', r'fsm_state.*break_st_q::BRK_CHK.* 1$')
test.file_grep(test.obj_dir + '/coverage.dat', r'fsm_state.*break_st_q::BRK_WAIT.* 1$')
test.file_grep(test.obj_dir + '/coverage.dat', r'fsm_state.*two_st_q::TWO_IDLE.* 1$')
test.file_grep(test.obj_dir + '/coverage.dat', r'fsm_state.*two_st_q::TWO_BUSY.* 1$')
test.file_grep(test.obj_dir + '/coverage.dat', r'fsm_state.*if_st_q::IF_IDLE.* 3$')
test.file_grep(test.obj_dir + '/coverage.dat', r'fsm_state.*if_st_q::IF_BUSY.* 3$')
test.file_grep(test.obj_dir + '/coverage.dat', r'fsm_arc.*break_st_q::ANY->BRK_CHK.* 1$')
test.file_grep(test.obj_dir + '/coverage.dat', r'fsm_arc.*break_st_q::BRK_CHK->BRK_WAIT.* 1$')
test.file_grep(test.obj_dir + '/coverage.dat', r'fsm_arc.*break_st_q::BRK_WAIT->BRK_CHK.* 1$')
test.file_grep(test.obj_dir + '/coverage.dat', r'fsm_arc.*two_st_q::TWO_IDLE->TWO_BUSY.* 1$')
test.file_grep(test.obj_dir + '/coverage.dat', r'fsm_arc.*two_st_q::TWO_BUSY->TWO_IDLE.* 1$')
test.file_grep(test.obj_dir + '/coverage.dat', r'fsm_arc.*if_st_q::IF_IDLE->IF_BUSY.* 3$')

test.passes()
