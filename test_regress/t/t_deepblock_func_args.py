#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('simulator')

test.compile(verilator_flags2=["--binary", "--comp-limit-blocks", "2", "-fno-inline-cfuncs"])
if test.vlt:
    test.file_grep(test.glob_one(test.obj_dir + "/*Cls*__0.cpp"), r"__deep")
    test.file_grep(test.glob_one(test.obj_dir + "/*Cls*__0.cpp"), r"VlCoroutine .*__deep")
    test.file_grep(test.glob_one(test.obj_dir + "/*Cls*__0.cpp"), r"delayed_check__deep")
    test.file_grep_count(test.glob_one(test.obj_dir + "/*Cls*__0.cpp"),
                         r"^VlCoroutine .*early_return__deep", 1)
    test.file_grep(test.glob_one(test.obj_dir + "/*Cls*__0.cpp"), r"with_deep__deep")
    test.file_grep_not(test.glob_one(test.obj_dir + "/*Cls*__0.cpp"), r"plain_return__deep")
test.execute()
if test.vlt:
    test.compile(verilator_flags2=[
        "--binary", "--comp-limit-blocks", "2", "-fno-inline-cfuncs", "--fourstate", "-Wno-FUTURE"
    ])
    test.execute(all_run_flags=["+fourstate"])
test.passes()
