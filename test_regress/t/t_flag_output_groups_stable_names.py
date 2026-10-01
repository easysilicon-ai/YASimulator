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

flags = ["--output-groups", "2", "--output-groups-stable"]


def active_specializations():
    classes_mk = test.obj_dir + "/" + test.vm_prefix + "_classes.mk"
    with open(classes_mk, encoding="utf8") as input_file:
        contents = input_file.read()
    pattern = r'^\s+(\S*VeryLongParameterizedClassNameForStableOutput\S*)\s+\\?$'
    return set(re.findall(pattern, contents, re.MULTILINE))


test.compile(verilator_flags2=flags, verilator_make_gmake=False)

before = {}
for stem in active_specializations():
    filename = test.obj_dir + "/" + stem + ".cpp"
    with open(filename, "rb") as input_file:
        before[stem] = input_file.read()

if len(before) < 3:
    test.error("Expected stable parameterized class specializations")

test.compile(verilator_flags2=flags + ["+define+INSERT_EXTRA_SPECIALIZATION"],
             verilator_make_gmake=False)

after = active_specializations()
for stem, contents in before.items():
    if stem not in after:
        test.error("Parameterized class specialization was renamed: " + stem)
        continue
    filename = test.obj_dir + "/" + stem + ".cpp"
    with open(filename, "rb") as input_file:
        if contents != input_file.read():
            test.error("Unchanged parameterized class specialization was regenerated: " + stem)

test.passes()
