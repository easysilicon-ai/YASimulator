#!/usr/bin/env python3
# DESCRIPTION: Verilator: State-selective post-case FSM override arcs
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('simulator')

test.compile(verilator_flags2=['--binary', '--timing', '--coverage-fsm'])
test.execute(all_run_flags=['+verilator+coverage+file+' + test.obj_dir + '/coverage.dat'])

coverage = test.obj_dir + '/coverage.dat'
test.file_grep(coverage, r'fsm_arc.*t\.u\.state_q::Busy->Error.* 1$')
test.file_grep_not(coverage, r'fsm_arc.*t\.u\.state_q::Idle->Error')
test.file_grep_not(coverage, r'fsm_arc.*t\.u\.state_q::Done->Error')
test.file_grep(coverage, r'fsm_arc.*t\.u\.state_q::Idle->Busy.* 1$')
test.file_grep(coverage, r'fsm_arc.*t\.u\.state_q::Error->Idle.* 1$')

test.passes()
