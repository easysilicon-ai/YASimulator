#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt_all')
test.top_filename = "t/t_flag_fast_compile.v"

# The optimization is opt-in so existing command lines retain the legacy single-thread behavior.
test.compile(verilator_flags2=["--stats"])
test.file_grep(test.obj_dir + "/" + test.vm_prefix + "__stats.txt",
               r'Verilate jobs:\s+1')
test.file_grep_not(test.obj_dir + "/" + test.vm_prefix + "__stats.txt",
                   r'Reorder duplicate edges avoided')

# The explicit negative form must also take precedence when options are composed by wrappers.
test.compile(verilator_flags2=["--fast-compile --no-fast-compile --stats"])

test.file_grep(test.obj_dir + "/" + test.vm_prefix + "__stats.txt",
               r'Verilate jobs:\s+1')
test.file_grep_not(test.obj_dir + "/" + test.vm_prefix + "__stats.txt",
                   r'Reorder duplicate edges avoided')

# Disabling the mode changes only Verilation parallelism; normal module inlining and assignment
# reordering remain enabled.  Check the current makefile rather than stale generated files that an
# earlier invocation may have left in obj_dir.
test.file_grep_not(test.obj_dir + "/" + test.vm_prefix + "_classes.mk",
                   test.vm_prefix + r'_sub')
files = (test.glob_some(test.obj_dir + "/" + test.vm_prefix + "___024root*.h") +
         test.glob_some(test.obj_dir + "/" + test.vm_prefix + "___024root*.cpp"))
for filename in files:
    test.file_grep_not(filename, r'__Vdly__v[12]')

test.execute()

test.passes()
