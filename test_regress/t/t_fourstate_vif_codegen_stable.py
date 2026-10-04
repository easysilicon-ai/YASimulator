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


def alias_order():
    order = []
    pattern = re.compile(r"alias_(\d+)\s*=.*source_\1")
    for filename in test.glob_some(test.obj_dir + "/" + test.vm_prefix + "_alias_if*.cpp"):
        if "__Slow.cpp" in filename:
            continue
        with open(filename, encoding="utf8") as input_file:
            order.extend(int(index) for index in pattern.findall(input_file.read()))
    if sorted(order) != list(range(8)):
        test.error("Expected eight interface alias assignments: " + str(order))
    return order


def trigger_order():
    order = []
    pattern = re.compile(r"virtual interface member: (a_if|alias_if|z_if)\.")
    for filename in test.glob_some(test.obj_dir + "/" + test.vm_prefix + "___024root*Slow.cpp"):
        with open(filename, encoding="utf8") as input_file:
            order.extend(pattern.findall(input_file.read()))
    if set(order) != {"a_if", "alias_if", "z_if"}:
        test.error("Expected triggers for three virtual interface types: " + str(order))
    return order


flags = ["--fourstate", "-Wno-FUTURE"]
test.compile(verilator_flags2=flags, verilator_make_gmake=False)
short_message = alias_order()
forward_triggers = trigger_order()

test.compile(verilator_flags2=flags + ["+define+LONG_MESSAGE", "+define+REVERSE_IFACE_ORDER"],
             verilator_make_gmake=False)
long_message = alias_order()
reverse_triggers = trigger_order()

if long_message != short_message:
    test.error("Virtual-interface scheduling depends on unrelated AST allocation: "
               + str(short_message) + " != " + str(long_message))
if reverse_triggers != forward_triggers:
    test.error("Virtual-interface trigger order depends on AST allocation order: "
               + str(forward_triggers) + " != " + str(reverse_triggers))

test.passes()
