#!/usr/bin/env python3
# DESCRIPTION: Verilator: Representative UVM 1.2 examples with four-state simulation
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import os

import vltest_bootstrap

import uvm_ex_common_v1_2 as uvm_example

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
COMMON = os.path.join(EXROOT, "simple", "registers", "common")
FOURSTATE = ["--fourstate", "-Wno-FUTURE"]

uvm_example.run_examples(test, [
    E("fourstate_factory",
      "simple/factory", ["packet_pkg.sv", "gen_pkg.sv", "env_pkg.sv", "test.sv"],
      vflags=FOURSTATE),
    E("fourstate_sequence_brw",
      "simple/sequence/basic_read_write_sequence", ["top.sv"],
      vflags=FOURSTATE),
    E("fourstate_tlm1_fifo", "simple/tlm1/fifo", ["test.sv"], vflags=FOURSTATE),
    E("fourstate_reg_model_coverage",
      "simple/registers/models/coverage", ["tb_run.sv"],
      incdirs=[COMMON],
      vflags=FOURSTATE + ["--coverage-user"],
      coverage=True),
    E("fourstate_integrated_ubus",
      "integrated/ubus/examples", ["ubus_tb_top.sv"],
      incdirs=[os.path.join(EXROOT, "integrated", "ubus", "sv")],
      runsets=["+UVM_TESTNAME=test_2m_4s"],
      defines=["+define+UVM_USE_RESOURCE_CONVERTER"],
      vflags=FOURSTATE),
],
                         use_dpi=False)

test.passes()
