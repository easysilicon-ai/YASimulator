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
        E("trivial", "simple/trivial", ["component.sv"]),
        E("callbacks", "simple/callbacks", ["top.sv"]),
        E("objections", "simple/objections", ["simple.sv"]),
        E("factory", "simple/factory",
          ["packet_pkg.sv", "gen_pkg.sv", "env_pkg.sv", "test.sv"]),
        E("hello_world", "simple/hello_world", ["hello_world.sv"]),
        E("interfaces", "simple/interfaces", ["interface.sv"]),
        E("basic_event_pool", "simple/basic_examples/event_pool", ["test.sv"]),
        E("basic_module", "simple/basic_examples/module", ["test.sv"]),
        E("basic_pkg", "simple/basic_examples/pkg", ["test.sv"]),
        E("config_automated", "simple/configuration/automated",
          ["my_env_pkg.sv", "top.sv"]),
        E("config_manual", "simple/configuration/manual", ["my_env_pkg.sv", "top.sv"]),
    ],
    use_dpi=False)

test.passes()
