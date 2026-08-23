#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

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

uvm_example.run_examples(
    test,
    [
        E("tlm1_fifo", "simple/tlm1/fifo", ["test.sv"]),
        E("tlm1_bidir", "simple/tlm1/bidir", ["bidir.sv"]),
        E("tlm1_hierarchy", "simple/tlm1/hierarchy", ["hierarchy.sv"]),
        E("tlm1_producer_consumer", "simple/tlm1/producer_consumer", ["fifo.sv"]),
        E("tlm2_blocking", "simple/tlm2/blocking_simple", ["tb_run.sv"]),
        E("tlm2_nonblocking", "simple/tlm2/nonblocking_simple", ["tb_run.sv"]),
        E("tlm2_temporal", "simple/tlm2/temporal_decoupling", ["tb_run.sv"]),
    ],
    use_dpi=False)

test.passes()
