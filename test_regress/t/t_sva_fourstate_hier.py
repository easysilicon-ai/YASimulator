#!/usr/bin/env python3
# DESCRIPTION: Verilator: Four-state values across hierarchical Verilation blocks
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.priority(30)
test.scenarios('vlt')

test.clean_objs()
test.compile(verilator_flags2=[
    '--assert', '--binary', '--fourstate', '--hierarchical', '--stats', '--timing', '--x-assign',
    '1', '-Wno-FUTURE'
])
test.execute()

test.file_grep(test.obj_dir + '/Vfourstate_hier_child/fourstate_hier_child.sv',
               r'^module\s+(\S+)\s+', 'fourstate_hier_child')
test.file_grep(test.stats, r'HierBlock,\s+Hierarchical blocks\s+(\d+)', 1)

test.passes()
