#!/usr/bin/env python3
# DESCRIPTION: Verilator: Deep four-state conditional lowering stays linear
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile(verilator_flags2=['--binary', '--coverage', '--fourstate', '--timing', '-Wno-FUTURE'])

test.execute(all_run_flags=['+verilator+coverage+file+' + test.obj_dir + '/coverage.dat'])

test.file_grep(test.obj_dir + '/coverage.dat', 'cond_then')
test.file_grep(test.obj_dir + '/coverage.dat', 'cond_else')

test.passes()
