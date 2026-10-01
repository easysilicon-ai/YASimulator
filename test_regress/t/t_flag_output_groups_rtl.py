#!/usr/bin/env python3
# DESCRIPTION: Verilator: Stable output groups with high-fanout RTL changes
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import hashlib
import os
import re

import vltest_bootstrap

test.scenarios('vlt')

base_flags = ["--output-groups", "16", "--output-groups-stable", "--unroll-limit", "256"]
make_flags = ["VM_PARALLEL_BUILDS=1", "OBJCACHE=", "VM_PCH_CACHE="]


def compile_version(defines=None, verilator_flags=None):
    flags = list(base_flags)
    if defines:
        flags.extend("+define+" + define for define in defines)
    kwargs = {
        "verilator_flags2": flags,
        "make_flags": make_flags,
        "tee": False,
    }
    if verilator_flags:
        kwargs["verilator_flags"] = verilator_flags
    test.compile(**kwargs)


def execute_version(version, directory=None):
    directory = directory or test.obj_dir
    logfile = directory + "/version_%d.log" % version
    test.execute(executable=directory + "/" + test.vm_prefix, logfile=logfile)
    with open(logfile, encoding="utf8") as input_file:
        contents = input_file.read()
    match = re.search(r"BUILD_VERSION=(\d+) RESULT=([0-9a-f]+)", contents)
    if not match:
        test.error("Missing build version result in " + logfile)
    if int(match.group(1)) != version:
        test.error("Incremental executable used stale RTL: " + match.group(0))
    return match.group(0)


def hash_file(filename):
    hasher = hashlib.sha256()
    with open(filename, "rb") as input_file:
        chunk = input_file.read(1024 * 1024)
        while chunk:
            hasher.update(chunk)
            chunk = input_file.read(1024 * 1024)
    return hasher.hexdigest()


def object_snapshot(directory=None):
    directory = directory or test.obj_dir
    snapshots = {}
    pattern = directory + "/" + test.vm_prefix + "*.o"
    for filename in test.glob_some(pattern):
        if filename.endswith("__main.o"):
            continue
        file_stat = os.stat(filename)
        snapshots[os.path.basename(filename)] = (file_stat.st_mtime_ns, file_stat.st_size,
                                                  hash_file(filename))
    return snapshots


def pch_snapshot(directory=None):
    directory = directory or test.obj_dir
    snapshots = {}
    for speed in ["fast", "slow"]:
        filename = directory + "/" + test.vm_prefix + "__pch.h." + speed + ".gch"
        file_stat = os.stat(filename)
        snapshots[speed] = (file_stat.st_mtime_ns, file_stat.st_size, hash_file(filename))
    return snapshots


def changed_objects(before, after):
    return sorted(name for name in set(before) | set(after) if before.get(name) != after.get(name))


compile_version()
execute_version(0)
objects_v0 = object_snapshot()
pch_v0 = pch_snapshot()

compile_version(["CHANGE_NOINLINE"])
execute_version(1)
objects_v1 = object_snapshot()
pch_v1 = pch_snapshot()
changed_noinline = changed_objects(objects_v0, objects_v1)
print("Non-inlined leaf rebuilt %d/%d generated objects: %s" %
      (len(changed_noinline), len(objects_v0), " ".join(changed_noinline)))
if not changed_noinline:
    test.error("A non-inlined leaf logic change rebuilt no generated objects")
if len(changed_noinline) >= len(objects_v0):
    test.error("A non-inlined leaf logic change rebuilt every generated object")
noinline_parents = [name for name in changed_noinline if "fanout_parent" in name]
if len(noinline_parents) < 8:
    test.error("A non-inlined high-fanout leaf did not rebuild all scheduled parent objects")
if pch_v1 != pch_v0:
    test.error("A logic-only non-inlined leaf change unnecessarily rebuilt the PCH")

compile_version(["CHANGE_NOINLINE", "CHANGE_INLINE"])
execute_version(2)
objects_v2 = object_snapshot()
pch_v2 = pch_snapshot()
changed_inline = changed_objects(objects_v1, objects_v2)
print("Inlined leaf rebuilt %d/%d generated objects: %s" %
      (len(changed_inline), len(objects_v1), " ".join(changed_inline)))
inline_parents = [name for name in changed_inline if "fanout_parent" in name]
if len(inline_parents) < 8:
    test.error("An inlined high-fanout leaf did not rebuild all parent specializations")
if pch_v2 != pch_v1:
    test.error("A logic-only inlined leaf change unnecessarily rebuilt the PCH")

compile_version(["CHANGE_NOINLINE", "CHANGE_INLINE", "CHANGE_LAYOUT"])
incremental_result = execute_version(3)
objects_v3 = object_snapshot()
pch_v3 = pch_snapshot()
changed_layout = changed_objects(objects_v2, objects_v3)
if not changed_layout:
    test.error("A leaf interface change rebuilt no generated objects")
if pch_v3 == pch_v2:
    test.error("A leaf interface change did not invalidate the PCH")
if not set(objects_v2).issubset(changed_layout):
    test.error("A PCH-invalidating interface change did not rebuild every existing object")

print("Interface change rebuilt or added %d objects (previously %d): %s" %
      (len(changed_layout), len(objects_v2), " ".join(changed_layout)))

# Build the final source configuration from scratch and compare its externally
# visible result with the incrementally produced executable.
incremental_dir = test.obj_dir
incremental_main = test.main_filename
clean_dir = incremental_dir + "_clean"
test.mkdir_ok(clean_dir)
test.obj_dir = clean_dir
test.main_filename = clean_dir + "/" + test.vm_prefix + "__main.cpp"
clean_verilator_flags = ["-cc", "-Mdir", clean_dir, "--fdedup", "--debug-check",
                         "--comp-limit-members", "10"]
compile_version(["CHANGE_NOINLINE", "CHANGE_INLINE", "CHANGE_LAYOUT"],
                verilator_flags=clean_verilator_flags)
clean_result = execute_version(3, clean_dir)
test.obj_dir = incremental_dir
test.main_filename = incremental_main

if clean_result != incremental_result:
    test.error("Incremental and clean executables produced different results")

test.passes()
