#!/usr/bin/env python3
# DESCRIPTION: Verilator: Four-state sampled value-change semantics
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.compile(verilator_flags2=[
    '--assert', '--binary', '--coverage-user', '--dumpi-tree', '3', '--fourstate', '--timing',
    '-Wno-FUTURE'
])

# The sampled-value pass must preserve the IEEE four-state comparisons, and the executable
# test below verifies that their X/Z transitions survive into generated storage.
tree_files = test.glob_some(test.obj_dir + '/V*_assertpre.tree')
test.file_grep_any(tree_files, r'EQCASE')
test.file_grep_any(tree_files, r'NEQCASE')
test.execute()
test.passes()
