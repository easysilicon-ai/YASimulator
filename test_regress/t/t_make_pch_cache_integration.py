#!/usr/bin/env python3
# DESCRIPTION: Verilator: Generated makefile caches PCH across Mdirs
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import os
import shlex
import shutil

import vltest_bootstrap

test.scenarios('vlt')

test.top_filename = "t/t_flag_output_groups_stable_deps.v"
test.compile(verilator_flags2=["--output-groups", "2", "--output-groups-stable"],
             verilator_make_gmake=False)

first_dir = os.path.abspath(test.obj_dir)
second_dir = first_dir + "_second"
fake_bin = first_dir + "/fake-bin"
cache_dir = first_dir + "/fake-cache"
fake_cxx = fake_bin + "/fake-cxx"
fake_ccache = fake_bin + "/ccache"
pch_compile_log = first_dir + "/pch-compiles.log"
shutil.rmtree(second_dir, ignore_errors=True)
shutil.rmtree(fake_bin, ignore_errors=True)
shutil.rmtree(cache_dir, ignore_errors=True)
for suffix in [".fast.gch", ".slow.gch", ".fast.d", ".slow.d"]:
    try:
        os.unlink(first_dir + "/" + test.vm_prefix + "__pch.h" + suffix)
    except FileNotFoundError:
        pass
try:
    os.unlink(pch_compile_log)
except FileNotFoundError:
    pass
shutil.copytree(first_dir, second_dir)
test.mkdir_ok(fake_bin)

with open(fake_cxx, "w", encoding="utf8") as output:
    output.write("#!/bin/sh\n")
    output.write('if test "$1" = --version; then echo "fake-cxx 1"; exit 0; fi\n')
    output.write("out=\ndepfile=\ninput=\nprevious=\n")
    output.write('for arg in "$@"; do\n')
    output.write('  if test "$previous" = -o; then out="$arg"; previous=; continue; fi\n')
    output.write('  if test "$previous" = -MF; then depfile="$arg"; previous=; continue; fi\n')
    output.write('  case "$arg" in -o|-MF) previous="$arg";; *.h|*.cpp) input="$arg";; esac\n')
    output.write("done\n")
    output.write('if test -z "$out"; then out="${input%.cpp}.o"; fi\n')
    output.write('if test "$out" = /dev/null; then '
                 'printf "scan: %s\\n" "$input" > "$depfile"; exit 0; fi\n')
    output.write('case "$out" in\n')
    output.write('  *.gch) echo pch >> ' + shlex.quote(pch_compile_log) + '; '
                 'printf "pch:%s\\n" "$PWD" > "$out"; '
                 'printf "%s: %s\\n" "$out" "$input" > "${out%.gch}.d";;\n')
    output.write('  *) printf "object\\n" > "$out";;\n')
    output.write("esac\n")
with open(fake_ccache, "w", encoding="utf8") as output:
    output.write("#!/bin/sh\n")
    output.write('if test "$1" = --get-config; then echo '
                 + shlex.quote(cache_dir) + "; exit 0; fi\n")
    output.write('exec "$@"\n')
os.chmod(fake_cxx, 0o755)
os.chmod(fake_ccache, 0o755)


def build_pch(directory):
    prefix = test.vm_prefix + "__pch.h"
    test.run(cmd=["env", "PATH=" + fake_bin + ":" + os.environ["PATH"],
                  os.environ["MAKE"], "-C", directory, "-f", test.vm_prefix + ".mk",
                  "CXX=fake-cxx", "OBJCACHE=ccache", prefix + ".fast.gch",
                  prefix + ".slow.gch"])


build_pch(first_dir)
build_pch(second_dir)
with open(pch_compile_log, encoding="utf8") as input_file:
    compile_count = len(input_file.readlines())
if compile_count != 2:
    test.error("Expected only the two first-build PCH compilations, got %d" % compile_count)
for suffix in [".fast.gch", ".slow.gch"]:
    test.files_identical(first_dir + "/" + test.vm_prefix + "__pch.h" + suffix,
                         second_dir + "/" + test.vm_prefix + "__pch.h" + suffix)

with open(second_dir + "/" + test.vm_prefix + "__pch.h", "a", encoding="utf8") as output:
    output.write("// dependency changed\n")
build_pch(second_dir)
with open(pch_compile_log, encoding="utf8") as input_file:
    compile_count = len(input_file.readlines())
if compile_count != 4:
    test.error("Expected changed dependencies to compile two new PCH files, got %d total"
               % compile_count)
for suffix in [".fast.gch", ".slow.gch"]:
    with open(first_dir + "/" + test.vm_prefix + "__pch.h" + suffix, "rb") as first_file:
        first_contents = first_file.read()
    with open(second_dir + "/" + test.vm_prefix + "__pch.h" + suffix, "rb") as second_file:
        second_contents = second_file.read()
    if first_contents == second_contents:
        test.error("Changed dependency incorrectly reused the old PCH" + suffix)

cached = []
for root, _dirs, files in os.walk(cache_dir):
    cached.extend(os.path.join(root, filename) for filename in files if filename.endswith(".gch"))
if len(cached) != 4:
    test.error("Expected four generated-make PCH cache entries, got %d" % len(cached))

test.passes()
