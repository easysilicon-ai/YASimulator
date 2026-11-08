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
import shutil

import vltest_bootstrap

test.scenarios('vlt_all')

test.top_filename = "t/t_flag_output_groups_library.sv"
flags_no_stable = [
    "--timing", "--fourstate", "-Wno-FUTURE", "--output-groups", "4", "--output-groups-library",
    "1", "--unroll-limit", "256"
]
flags = flags_no_stable + ["--output-groups-stable"]
library_file = "t/t_flag_output_groups_library_lib.sv"
cache_dir = os.path.abspath(test.obj_dir + "_shared_library_cache")
make_flags = [
    "OBJCACHE=", "VM_PCH_CACHE=", "TEST_OBJ_DIR=library_cache_test",
    "VM_LIBRARY_CACHE=" + cache_dir
]
shutil.rmtree(cache_dir, ignore_errors=True)

test.compile(verilator_flags2=flags, v_flags2=["-v", library_file], verilator_make_gmake=False)

# The library ABI must only bridge state actually referenced by generated library code.  Emitting
# accessors for every project signal makes the symbol implementation enormous on large RTL designs.
test.file_grep_not(test.obj_dir + "/V__verilator_library__Syms__Slow.cpp",
                   r"__Vget_[^\n]*project_only_state")

# Randomization creates a second kind of enum lookup table late in the pipeline.  Its ABI name
# must be content stable rather than depend on whole-design traversal order.  Project-owned
# $unit enum tables, meanwhile, must remain direct project references rather than library ABI
# accesses, otherwise unrelated user enums require undeclared bridge functions.
enum_owner = test.glob_one(test.obj_dir + "/*StableRandEnumOwner*__Vclpkg.h")
test.file_grep(enum_owner, r"__Vget___Venumvaltab_z[0-9a-f]{16}")
test.file_grep_not(test.obj_dir + "/V__verilator_library__LibAbi.h",
                   r"__Vget___Venumvaltab_z[0-9a-f]{16}")
test.file_grep_not(test.obj_dir + "/V__verilator_library__LibAbi.h",
                   r"__Vget___Venumvaltab_[0-9]+\(")

# Content-addressed group names can leave older generated sources in a reused directory.
# Check only outputs recorded by this invocation, including after compiler upgrades.
with open(test.obj_dir + "/" + test.vm_prefix + "__verFiles.dat",
          encoding="utf8") as dependency_file:
    active_outputs = {
        os.path.abspath(filename)
        for filename in re.findall(r'^T[^\n]* "([^"\n]+)"$', dependency_file.read(), re.MULTILINE)
    }

library_groups = [
    filename
    for filename in test.glob_some(test.obj_dir + "/V__verilator_library_*_vm_classes_Lib_*.cpp")
    if re.search(r'_vm_classes_Lib_\d+\.cpp$', filename)
    and os.path.abspath(filename) in active_outputs
]
if not library_groups:
    test.error("Expected a fast output group for the library package")

library_slow_groups = [
    filename for filename in test.glob_some(test.obj_dir +
                                            "/V__verilator_library_*_vm_classes_Lib_Slow_*.cpp")
    if re.search(r'_vm_classes_Lib_Slow_\d+\.cpp$', filename)
    and os.path.abspath(filename) in active_outputs
]
if not library_slow_groups:
    test.error("Expected a slow output group for the library package")

library_units = []
with open(test.obj_dir + "/" + test.vm_prefix + "_classes.mk", encoding="utf8") as makefile:
    in_library = False
    for line in makefile:
        if line.startswith("VM_CLASSES_LIBRARY_"):
            in_library = True
        elif in_library and line.startswith("  "):
            library_units.append(line.split()[0])
        else:
            in_library = False
library_sources = [test.obj_dir + "/" + unit + ".cpp" for unit in library_units]

library_snapshots = {}
has_intrinsic_specialization = False
for filename in library_sources:
    with open(filename, "rb") as input_file:
        contents = input_file.read()
    has_intrinsic_specialization |= b"StableParam" in contents
    if filename in library_groups + library_slow_groups:
        includes = re.findall(rb'^#include "([^"\n]+)\.cpp"$', contents, re.MULTILINE)
        if (any(b"_stable_lib_pkg__" in name for name in includes)
                and any(b"_std__" in name for name in includes)):
            test.error("Unrelated standard package entered the library output group")
    if b"StableTyped" in contents or b"StableWrapper" in contents:
        test.error("Project-interface-dependent library specialization entered reusable group")
    if b"StableVeryWide" in contents:
        test.error("Depth-split-sensitive wide implementation entered reusable group")
    if b"__VDynScope_" in contents:
        test.error("Project-numbered dynamic scope entered reusable library group")
    library_snapshots[filename] = (contents, os.stat(filename).st_mtime_ns)
if not has_intrinsic_specialization:
    test.error("Library-intrinsic parameter specialization is not reusable")

process_sources = test.glob_some(test.obj_dir + "/V__verilator_library_*StableProcessBase*__0.cpp")
if len(process_sources) != 1:
    test.error("Expected exactly one stable process base implementation")
test.file_grep(process_sources[0], r"vlProcess->schedulerp")
test.file_grep(process_sources[0], r"__VdynTrigger_")
intrinsic_sources = test.glob_some(test.obj_dir +
                                   "/V__verilator_library_*StableIntrinsicOwner*__0.cpp")
if len(intrinsic_sources) != 1:
    test.error("Expected exactly one stable intrinsic owner implementation")
test.file_grep(intrinsic_sources[0], r"__VfourstateTmp")
wide_sources = test.glob_some(test.obj_dir + "/V__verilator_library_*StableVeryWide*__0.cpp")
if len(wide_sources) != 1:
    test.error("Expected exactly one project-local wide implementation")
test.file_grep(wide_sources[0], r'#include "V__verilator_library__ProjectAbi.h"')
test.file_grep(test.obj_dir + "/V__verilator_library__ProjectAbi.h", r"__Vget_CONST_")
dpi_export_sources = test.glob_some(test.obj_dir + "/" + test.vm_prefix + "__Dpi_Export*.cpp")
if len(dpi_export_sources) != 1:
    test.error("Expected exactly one DPI export dispatcher source")
test.file_grep(dpi_export_sources[0], r"VlProcess::currentp\(nullptr\)")

# The regression driver may preserve local objects across repeated invocations.
# Force this run to populate its newly emptied shared cache instead of accepting
# a stale build-local library object as already up to date.
for filename in library_sources:
    object_stem = os.path.splitext(filename)[0]
    for suffix in [".o", ".d", ".manifest.json"]:
        try:
            os.unlink(object_stem + suffix)
        except FileNotFoundError:
            pass

test.compile(verilator_flags2=flags + ["+define+ADD_USER_CLASS"],
             v_flags2=["-v", library_file],
             make_flags=make_flags,
             verilator_make_gmake=True)
test.execute()

for filename, (contents, mtime_ns) in library_snapshots.items():
    with open(filename, "rb") as input_file:
        if input_file.read() != contents:
            test.error("User edit modified stable library output group")
    if os.stat(filename).st_mtime_ns != mtime_ns:
        test.error("User edit rewrote stable library output group")

project_dir = test.obj_dir
library_archive = project_dir + "/" + test.vm_prefix + "__LIBRARY.a"
if not os.path.isfile(library_archive):
    test.error("Build did not create a separate generated library archive")
for filename in library_sources:
    manifest = os.path.splitext(filename)[0] + ".manifest.json"
    if not os.path.isfile(manifest):
        test.error("Build did not create a strict library cache manifest: " + manifest)
cache_sentinel = cache_dir + "/preserve-across-builds"
os.makedirs(cache_dir, exist_ok=True)
with open(cache_sentinel, "w", encoding="utf8") as output:
    output.write("preserve\n")

# A fresh project with a different top name, generated model prefix, and user class set must
# reuse all cached library units while compiling and linking project-owned groups normally.
fresh_dir = project_dir + "_cache_hit"
shutil.rmtree(fresh_dir, ignore_errors=True)
test.mkdir_ok(fresh_dir)
original_main = test.main_filename
original_prefix = test.vm_prefix
test.obj_dir = fresh_dir
test.vm_prefix = original_prefix + "_other"
test.main_filename = fresh_dir + "/" + test.vm_prefix + "__main.cpp"
fresh_verilator_flags = [
    "-cc", "-Mdir", fresh_dir, "--fdedup", "--debug-check", "--comp-limit-members", "10",
    "--top-module", "t_other"
]
test.compile(
    verilator_flags=fresh_verilator_flags,
    verilator_flags2=flags +
    ["+define+ADD_USER_CLASS", "+define+ADD_LIBRARY_SPECIALIZATION", "+define+TOP_NAME=t_other"],
    v_flags2=["-v", library_file],
    make_flags=make_flags,
    tee=False)
test.execute(tee=False)
if not os.path.isfile(cache_sentinel):
    test.error("Fresh project build removed the shared library cache")
for unit in library_units:
    test.file_grep(fresh_dir + "/vlt_gcc.log", r"library cache hit: " + re.escape(unit + ".cpp"))

# The reusable ABI is independent of stable project-group assignments.  Exercise a complete
# compile and link without --output-groups-stable so its accessor implementations cannot regress.
nonstable_dir = project_dir + "_nonstable"
shutil.rmtree(nonstable_dir, ignore_errors=True)
test.mkdir_ok(nonstable_dir)
test.obj_dir = nonstable_dir
test.vm_prefix = original_prefix + "_nonstable"
test.main_filename = nonstable_dir + "/" + test.vm_prefix + "__main.cpp"
test.compile(verilator_flags=[
    "-cc", "-Mdir", nonstable_dir, "--fdedup", "--debug-check", "--comp-limit-members", "10"
],
             verilator_flags2=flags_no_stable + ["+define+ADD_USER_CLASS"],
             v_flags2=["-v", library_file],
             make_flags=make_flags,
             tee=False)
test.execute(tee=False)
thin_dir = project_dir + "_thin"
shutil.rmtree(thin_dir, ignore_errors=True)
test.mkdir_ok(thin_dir)
test.obj_dir = thin_dir
test.vm_prefix = original_prefix + "_thin"
test.main_filename = thin_dir + "/" + test.vm_prefix + "__main.cpp"
test.compile(verilator_flags=[
    "-cc", "-Mdir", thin_dir, "--fdedup", "--debug-check", "--comp-limit-members", "10"
],
             verilator_flags2=flags + ["+define+ADD_USER_CLASS"],
             v_flags2=["-v", library_file],
             make_flags=make_flags + ["AR='ar --thin'"],
             tee=False)
test.execute(tee=False)
for archive in [test.vm_prefix + "__ALL.a", test.vm_prefix + "__LIBRARY.a"]:
    with open(thin_dir + "/" + archive, "rb") as archive_file:
        if archive_file.read(8) != b"!<thin>\n":
            test.error("Expected thin generated archive: " + archive)
test.obj_dir = project_dir
test.vm_prefix = original_prefix
test.main_filename = original_main

test.passes()
