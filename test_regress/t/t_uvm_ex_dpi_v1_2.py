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

test.priority(50)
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
INTEGRATION_COMMON = os.path.join(EXROOT, "simple", "registers", "integration", "common")

# These examples need the DPI-compiled UVM library: the primer tests use
# uvm_cmdline_processor regex plusarg matching (uvm_dpi_*), the others use
# the uvm_hdl_* backdoor routines.  Backdoor access also needs public signal
# visibility, like a commercial simulator's default +acc behavior.
uvm_example.run_examples(
    test,
    [
        E("reg_primer_hw_reset", "simple/registers/primer", ["tb_top.sv", "test.sv"],
          incdirs=[APB],
          runsets=["+UVM_TESTNAME=cmdline_test +UVM_REG_SEQ=uvm_reg_hw_reset_seq"]),
        E("reg_primer_user", "simple/registers/primer", ["tb_top.sv", "test.sv"],
          incdirs=[APB],
          runsets=["+UVM_TESTNAME=cmdline_test +UVM_REG_SEQ=user_test_seq"]),
        E("reg_sequence_api", "simple/registers/sequence_api", ["blk_run.sv"],
          incdirs=[APB], runsets=["+UVM_TESTNAME=blk_R_test"],
          vflags=["--public-flat-rw"]),
        E("reg_integration_10direct", "simple/registers/integration/10direct",
          [os.path.join(INTEGRATION_COMMON, "test.sv")],
          incdirs=[INTEGRATION_COMMON, APB],
          runsets=["+UVM_SEQUENCE=uvm_reg_mem_built_in_seq"],
          vflags=["--public-flat-rw"]),
        E("reg_integration_20layered", "simple/registers/integration/20layered",
          [os.path.join(INTEGRATION_COMMON, "test.sv")],
          incdirs=[INTEGRATION_COMMON, APB],
          runsets=["+UVM_SEQUENCE=uvm_reg_mem_built_in_seq"],
          vflags=["--public-flat-rw"]),
        E("reg_model_broadcast", "simple/registers/models/broadcast", ["tb_run.sv"],
          incdirs=[APB], vflags=["--public-flat-rw"]),
    ],
    use_dpi=True)

test.passes()
