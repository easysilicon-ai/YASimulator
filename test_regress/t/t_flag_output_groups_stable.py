#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import os
import re

import vltest_bootstrap

test.scenarios('vlt_all')

test.top_filename = "t/t_flag_output_groups.v"

test.compile(verilator_flags2=["--output-groups", "2", "--output-groups-stable",
                               "--unroll-limit", "256"],
             verilator_make_gmake=False)


def group_assignments():
    assignments = {}
    for filename in test.glob_some(test.obj_dir + "/" + test.vm_prefix + "_vm_classes*.cpp"):
        match = re.search(r'_vm_classes(?:_Slow)?_(\d+)\.cpp$', filename)
        if not match:
            continue
        group = match.group(0)
        with open(filename, encoding="utf8") as input_file:
            for line in input_file:
                included = re.fullmatch(r'#include "([^"]+)\.cpp"\n?', line)
                if not included:
                    continue
                stem = included.group(1)
                if stem in assignments:
                    test.error("Class file is in multiple output groups: " + stem)
                assignments[stem] = group
    return assignments


def group_snapshots():
    snapshots = {}
    for filename in test.glob_some(test.obj_dir + "/" + test.vm_prefix + "_vm_classes*.cpp"):
        if not re.search(r'_vm_classes(?:_Slow)?_\d+\.cpp$', filename):
            continue
        with open(filename, "rb") as input_file:
            snapshots[filename] = (input_file.read(), os.stat(filename).st_mtime_ns)
    return snapshots


before = group_assignments()
before_snapshots = group_snapshots()
if len(before) < 100:
    test.error("Expected class files in stable output groups")

group_sizes = {}
for group in before.values():
    group_sizes[group] = group_sizes.get(group, 0) + 1
ideal_group_size = (len(before) + len(group_sizes) - 1) // len(group_sizes)
if max(group_sizes.values()) > ideal_group_size + 2:
    test.error("Stable output groups place too many class fragments in one group: "
               + str(sorted(group_sizes.values())))


def header_snapshots():
    snapshots = {}
    for suffix in ["__pch.h", "__Syms.h", ".h", "___024root.h"]:
        filename = test.obj_dir + "/" + test.vm_prefix + suffix
        with open(filename, "rb") as input_file:
            snapshots[filename] = (input_file.read(), os.stat(filename).st_mtime_ns)
    return snapshots


def check_header_snapshots(snapshots, change):
    for filename, (contents, mtime_ns) in snapshots.items():
        with open(filename, "rb") as input_file:
            if input_file.read() != contents:
                test.error(change + " modified stable header: " + filename)
        if os.stat(filename).st_mtime_ns != mtime_ns:
            test.error(change + " rewrote stable header: " + filename)


before_headers = header_snapshots()

test.compile(verilator_flags2=["--output-groups", "2", "--output-groups-stable",
                               "--unroll-limit", "256", "+define+ADD_OUTPUT_GROUP_CLASS"])

check_header_snapshots(before_headers, "New class")

after = group_assignments()
if not any("AppendedOutputGroupClass" in stem for stem in after):
    test.error("New class was not emitted into a stable output group")
for stem, group in before.items():
    if after.get(stem) != group:
        test.error("Class file changed stable output group: " + stem)

unchanged_groups = 0
for filename, (contents, mtime_ns) in before_snapshots.items():
    with open(filename, "rb") as input_file:
        if input_file.read() != contents:
            continue
    unchanged_groups += 1
    if os.stat(filename).st_mtime_ns != mtime_ns:
        test.error("Unchanged stable output group was rewritten: " + filename)
if unchanged_groups == 0:
    test.error("Expected at least one unchanged stable output group")

stable_headers = header_snapshots()

test.compile(verilator_flags2=["--output-groups", "2", "--output-groups-stable",
                               "--unroll-limit", "256", "+define+ADD_OUTPUT_GROUP_CLASS",
                               "+define+ADD_OUTPUT_GROUP_CLASS_FIELD"])

check_header_snapshots(stable_headers, "Class layout change")

test.passes()
