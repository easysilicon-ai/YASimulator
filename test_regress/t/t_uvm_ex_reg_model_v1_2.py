#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

import os
import sys

sys.path.insert(0, "t/uvm/v1_2")
import uvm_example  # noqa: E402

test.scenarios('vlt')

if test.have_dev_gcov:
    test.skip("Test suite intended for full dev coverage without needing this test")
if not test.have_solver:
    test.skip("No constraint solver available")
if not uvm_example.examples_available(test):
    test.skip("UVM 1.2 example sources not available (see t/uvm/v1_2/source.json)")

E = uvm_example.make_example
EXROOT = os.path.join(uvm_example.examples_tree(test), "examples")
APB = os.path.join(EXROOT, "integrated", "apb")
COMMON = os.path.join(EXROOT, "simple", "registers", "common")

uvm_example.run_examples(
    test,
    [
        E("reg_vertical_blk", "simple/registers/vertical_reuse", ["blk_run.sv"],
          incdirs=[APB], runsets=["+UVM_TESTNAME=blk_R_test"]),
        E("reg_vertical_sys", "simple/registers/vertical_reuse", ["sys_run.sv"],
          incdirs=[APB], runsets=["+UVM_TESTNAME=sys_R_test"]),
        E("reg_model_aliasing", "simple/registers/models/aliasing", ["tb_run.sv"],
          incdirs=[COMMON]),
        E("reg_model_coverage", "simple/registers/models/coverage", ["tb_run.sv"],
          incdirs=[COMMON]),
        E("reg_model_not_yet_impl", "simple/registers/models/not_yet_implemented",
          ["tb_run.sv"], incdirs=[COMMON]),
        E("reg_model_reg_without_field", "simple/registers/models/reg_without_field",
          ["tb_run.sv"]),
        E("reg_model_ro_wo", "simple/registers/models/ro_wo_same_addr", ["tb_run.sv"],
          incdirs=[COMMON]),
        E("reg_model_shared_reg", "simple/registers/models/shared_reg", ["blk_run.sv"],
          incdirs=[COMMON], runsets=["+UVM_TESTNAME=blk_test"]),
        E("reg_model_user_defined", "simple/registers/models/user-defined", ["tb_run.sv"],
          incdirs=[COMMON]),
    ],
    use_dpi=False)

test.passes()
