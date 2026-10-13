#!/usr/bin/env python3
# DESCRIPTION: Verilator: distinct helper names for repeated resizable foreach loops
#
# This file ONLY is placed under the Creative Commons Public Domain.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: CC0-1.0

import glob
import re

import vltest_bootstrap

test.scenarios('vlt')
test.compile()

# Two specializations each need two distinct resize helpers.  The generated
# names must not collide within a class method after its lexical scopes are
# flattened.  Different specializations may reuse stable source-based names.
filenames = glob.glob(test.obj_dir + "/*Vclpkg__0.cpp")
if len(filenames) != 2:
    test.error("Expected two class specialization files, got " + str(len(filenames)))
for filename in filenames:
    with open(filename, encoding="utf-8") as fh:
        helpers = set(
            re.findall(r"__VforeachWidth_i__Vloopsize__(?:[A-Za-z0-9]+__)?\d+", fh.read()))
    if len(helpers) != 2:
        test.error("Expected two distinct foreach resize helpers in " + filename + ", got " +
                   str(len(helpers)))

test.passes()
