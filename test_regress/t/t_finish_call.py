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

test.compile(make_main=False, verilator_flags2=['--binary'])

if test.vlt_all:
    worker_files = test.glob_some(test.obj_dir + "/" + test.vm_prefix
                                  + "*Worker__Vclpkg__0.cpp")
    if len(worker_files) != 1:
        test.error("Expected one generated Worker implementation file")
    else:
        text = test.file_contents(worker_files[0])
        push_body = text.split("::__VnoInFunc_push", 1)[1].split("\n}", 1)[0]
        work_body = text.split("::__VnoInFunc_work", 1)[1].split("\n}", 1)[0]
        if "gotFinish()" in push_body:
            test.error("Harmless push() call received a finish check")
        if "gotFinish()" not in work_body:
            test.error("Potentially finishing work() call lacks a finish check")

test.execute()

test.passes()
