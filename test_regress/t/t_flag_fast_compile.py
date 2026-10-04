#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import os
import re

import vltest_bootstrap

test.scenarios('vlt_all')

# The fallback and fast algorithms must emit identical model sources.  Compile the fallback first
# and snapshot only generated C++ sources and headers; makefiles and dependency files legitimately
# contain different command lines.
test.compile(verilator_flags2=["--no-fast-compile --stats"])
legacy_outputs = {}
for filename in (test.glob_some(test.obj_dir + "/" + test.vm_prefix + "*.h") +
                 test.glob_some(test.obj_dir + "/" + test.vm_prefix + "*.cpp")):
    with open(filename, "rb") as input_file:
        legacy_outputs[filename] = input_file.read()

test.compile(verilator_flags2=["--fast-compile --stats"])

try:
    available_jobs = len(os.sched_getaffinity(0))
except AttributeError:
    available_jobs = os.cpu_count() or 1
expected_jobs = max(1, min(4, available_jobs))
test.file_grep(test.obj_dir + "/" + test.vm_prefix + "__stats.txt",
               rf'Verilate jobs:\s+{expected_jobs}')
test.file_grep(test.obj_dir + "/" + test.vm_prefix + "__stats.txt",
               r'Reorder duplicate edges avoided\s+(\d+)', 9)

# Fast compilation must not change module inlining or assignment reordering.  Check the current
# makefile rather than stale generated files that an earlier invocation may have left in obj_dir.
test.file_grep_not(test.obj_dir + "/" + test.vm_prefix + "_classes.mk",
                   test.vm_prefix + r'_sub')
files = (test.glob_some(test.obj_dir + "/" + test.vm_prefix + "___024root*.h") +
         test.glob_some(test.obj_dir + "/" + test.vm_prefix + "___024root*.cpp"))
for filename in files:
    test.file_grep_not(filename, r'__Vdly__v[12]')

for filename, contents in legacy_outputs.items():
    with open(filename, "rb") as input_file:
        if input_file.read() != contents:
            test.error("Fast compilation changed generated model source: " + filename)

# User-selected parallelism takes precedence over the mode's default.
test.compile(verilator_flags2=["--fast-compile --verilate-jobs 2 --stats"])
stats_filename = test.obj_dir + "/" + test.vm_prefix + "__stats.txt"
with open(stats_filename, encoding="utf8") as stats_file:
    if not re.search(r'Verilate jobs:\s+2', stats_file.read(), re.MULTILINE):
        test.error("Explicit --verilate-jobs did not override --fast-compile")

test.execute()

test.passes()
