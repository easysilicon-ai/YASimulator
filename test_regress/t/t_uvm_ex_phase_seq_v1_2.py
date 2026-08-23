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
        E("phases_basic", "simple/phases/basic", ["test.sv"]),
        E("phases_run_test", "simple/phases/run_test", ["test.sv"]),
        # The timeout example intentionally ends with one UVM_FATAL timeout
        E("phases_timeout", "simple/phases/timeout", ["test.sv"], exp_fatals=1),
        E("sequence_brw", "simple/sequence/basic_read_write_sequence", ["top.sv"]),
    ],
    use_dpi=False)

test.passes()
