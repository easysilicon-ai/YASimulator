#!/usr/bin/env python3
# DESCRIPTION: Verilator: Standalone FSM coverage recognizes compact reset commits
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('simulator')
test.top_filename = 't/t_cover_fsm_side_effects.v'

test.compile(verilator_flags2=['--binary', '--timing', '--coverage-fsm'])
test.execute(all_run_flags=['+verilator+coverage+file+' + test.obj_dir + '/coverage.dat'])

coverage = test.obj_dir + '/coverage.dat'
test.file_grep(coverage, r'fsm_arc.*t\.u\.state_q::Idle->AlertHsPhase1.* 2$')
test.file_grep(coverage, r'fsm_arc.*t\.u\.state_q::Idle->PingHsPhase1.* 0$')
test.file_grep(coverage, r'fsm_arc.*t\.u\.state_q::AlertHsPhase1->AlertHsPhase2.* 1$')
test.file_grep(coverage, r'fsm_arc.*t\.u\.state_q::AlertHsPhase2->Pause0.* 1$')
test.file_grep(coverage, r'fsm_arc.*t\.u\.state_q::AlertHsPhase1->Idle.* 1$')
test.file_grep(coverage, r'fsm_arc.*t\.u\.state_q::AlertHsPhase2->Idle.* 0$')

test.passes()
