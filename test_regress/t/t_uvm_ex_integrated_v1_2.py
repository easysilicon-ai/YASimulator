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

uvm_example.run_examples(
    test,
    [
        E("integrated_codec", "integrated/codec", ["tb_top.sv", "test.sv"],
          incdirs=[APB, os.path.join(EXROOT, "integrated", "codec", "vip")],
          runsets=["", "+UVM_TESTNAME=hw_reset_test"]),
        E("integrated_ubus", "integrated/ubus/examples", ["ubus_tb_top.sv"],
          incdirs=[os.path.join(EXROOT, "integrated", "ubus", "sv")],
          runsets=["+UVM_TESTNAME=test_2m_4s"],
          defines=["+define+UVM_USE_RESOURCE_CONVERTER"]),
    ],
    use_dpi=False)

test.passes()
