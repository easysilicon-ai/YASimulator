#!/usr/bin/env python3
# DESCRIPTION: Verilator: Canonical PCH cache across build directories
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import os
import shutil
import sys

import vltest_bootstrap

test.scenarios('dist')

helper = os.environ["VERILATOR_ROOT"] + "/bin/verilator_pch_cache"
cache_dir = os.path.abspath(test.obj_dir + "/pch-cache")
first_dir = os.path.abspath(test.obj_dir + "/first")
second_dir = os.path.abspath(test.obj_dir + "/second")
shutil.rmtree(cache_dir, ignore_errors=True)
test.mkdir_ok(first_dir)
test.mkdir_ok(second_dir)


def write_inputs(directory, header_contents, pch_contents):
    with open(directory + "/input.h", "w", encoding="utf8") as output:
        output.write(header_contents)
    with open(directory + "/input.h.fast.d", "w", encoding="utf8") as output:
        output.write("input.h.fast.gch: input.h\n")
    with open(directory + "/input.h.fast.gch", "wb") as output:
        output.write(pch_contents)


def canonicalize(directory):
    test.run(cmd=["cd", directory, "&&", sys.executable, helper,
                  "--cache-dir", cache_dir, "--max-mib", "16",
                  "--pch", "input.h.fast.gch", "--depfile", "input.h.fast.d",
                  "--compiler", sys.executable, "--", "-O2"])


write_inputs(first_dir, "int stable;\n", b"first-pch")
write_inputs(second_dir, "int stable;\n", b"second-pch")
canonicalize(first_dir)
canonicalize(second_dir)
test.files_identical(first_dir + "/input.h.fast.gch", second_dir + "/input.h.fast.gch")

write_inputs(second_dir, "int changed;\n", b"changed-pch")
canonicalize(second_dir)
with open(second_dir + "/input.h.fast.gch", "rb") as input_file:
    if input_file.read() != b"changed-pch":
        test.error("Changed PCH input incorrectly reused the old cache entry")

cached = []
for root, _dirs, files in os.walk(cache_dir):
    cached.extend(os.path.join(root, filename) for filename in files if filename.endswith(".gch"))
if len(cached) != 2:
    test.error("Expected two content-addressed PCH entries, got %d" % len(cached))

test.passes()
