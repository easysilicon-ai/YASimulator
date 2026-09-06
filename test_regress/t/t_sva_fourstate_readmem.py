#!/usr/bin/env python3
# DESCRIPTION: Verilator: Four-state readmem and writemem preserve X/Z
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile(verilator_flags2=['--binary --fourstate --timing -Wno-FUTURE'])
test.execute()
test.files_identical(test.obj_dir + '/readmem_b.mem',
                     't/t_sva_fourstate_readmem_b.mem.out')
test.files_identical(test.obj_dir + '/readmem_h.mem',
                     't/t_sva_fourstate_readmem_h.mem.out')
test.files_identical(test.obj_dir + '/readmem_w.mem',
                     't/t_sva_fourstate_readmem_w.mem.out')

test.passes()
