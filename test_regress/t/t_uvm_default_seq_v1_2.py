#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: CC0-1.0

import vltest_bootstrap

test.priority(50)
test.scenarios('vlt')

if test.have_dev_gcov:
    test.skip("Test suite intended for full dev coverage without needing this test")
if not test.have_solver:
    test.skip("No constraint solver installed")

test.compile(v_flags2=[
    "--binary",
    test.build_jobs_groups,
    "--CFLAGS -O0",
    "-Wno-TIMESCALEMOD",
    "-Wno-WIDTHTRUNC",
    "+incdir+t/uvm",
    "t/uvm/uvm_pkg_all_v1_2_nodpi.svh",
])

test.execute(all_run_flags=['' if test.verbose else '+UVM_NO_RELNOTES'])

test.file_grep_not(test.compile_log_filename,
                   r"%(Error|Warning)-(UNSUPPORTED|CONSTRAINTIGN|COVERIGN)")
test.file_grep(test.run_log_filename, r'UVM DEFAULT SEQUENCE TEST PASSED')
test.file_grep(test.run_log_filename, r'UVM_ERROR\s*:\s*0')
test.file_grep(test.run_log_filename, r'UVM_FATAL\s*:\s*0')

test.passes()
