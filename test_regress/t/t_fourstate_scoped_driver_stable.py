#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import re

import vltest_bootstrap

test.scenarios('vlt')


def scoped_driver_assignments():
    assignments = {}
    pattern = re.compile(
        r"cellout__d(\d+)____pinNumber3\s*=\s*"
        r"\(\(IData\)\(__VfourstateScopedDriver(\d+)__Vvalue\)")
    for filename in test.glob_some(test.obj_dir + "/" + test.vm_prefix + "___024root*.cpp"):
        with open(filename, encoding="utf8") as input_file:
            for instance, driver in pattern.findall(input_file.read()):
                assignments[int(instance)] = int(driver)
    if len(assignments) != 8:
        test.error("Expected eight scoped four-state driver assignments: "
                   + str(assignments))
    return assignments


flags = ["--fourstate", "-Wno-FUTURE"]
test.compile(verilator_flags2=flags, verilator_make_gmake=False)
forward = scoped_driver_assignments()

test.compile(verilator_flags2=flags + ["+define+REVERSE_ORDER"],
             verilator_make_gmake=False)
reverse = scoped_driver_assignments()

if reverse != forward:
    test.error("Scoped four-state driver names depend on AST allocation order: "
               + str(forward) + " != " + str(reverse))

test.passes()
