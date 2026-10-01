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
# names must not collide after the class methods' lexical scopes are flattened.
helpers = set()
for filename in glob.glob(test.obj_dir + "/*Vclpkg__0.cpp"):
    with open(filename, encoding="utf-8") as fh:
        helpers.update(re.findall(r"__VforeachWidth_i__Vloopsize__\d+", fh.read()))
if len(helpers) != 4:
    test.error("Expected four distinct foreach resize helpers, got " + str(len(helpers)))

test.passes()
