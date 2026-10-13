#!/usr/bin/env python3
# pylint: disable=R0913,R0917
# DESCRIPTION: Verilator: Strict generated library object cache
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import json
import os
import shutil
import sys

import vltest_bootstrap

test.scenarios('dist')

helper = os.environ["VERILATOR_ROOT"] + "/bin/verilator_library_cache"
compiler = shutil.which(os.environ.get("CXX", "g++"))
if not compiler:
    test.skip("No C++ compiler found")

cache_dir = os.path.abspath(test.obj_dir + "/library-cache")
first_dir = os.path.abspath(test.obj_dir + "/first")
second_dir = os.path.abspath(test.obj_dir + "/second")
blocked_cache = os.path.abspath(test.obj_dir + "/blocked-cache")
auto_cache_home = os.path.abspath(test.obj_dir + "/auto-cache-home")
shutil.rmtree(cache_dir, ignore_errors=True)
shutil.rmtree(auto_cache_home, ignore_errors=True)
test.mkdir_ok(first_dir)
test.mkdir_ok(second_dir)


def write_inputs(directory, value, source="input.cpp"):
    with open(directory + "/input.h", "w", encoding="utf8") as output:
        output.write("#define INPUT_VALUE %d\n" % value)
    with open(directory + "/" + source, "w", encoding="utf8") as output:
        output.write('#include "input.h"\nint cached_value() { return INPUT_VALUE; }\n')


def run_cache(directory,
              optimization,
              cache=cache_dir,
              suffix="",
              include_dir=".",
              environment=None,
              source="input.cpp",
              launcher=None):
    logfile = directory + "/cache" + suffix + ".log"
    environment = environment or []
    command = ([launcher] if launcher else []) + [compiler, optimization, "-I" + include_dir]
    test.run(cmd=["cd", directory, "&&", "env"] + environment + [
        sys.executable, helper, "--cache-dir", cache, "--max-mib", "16", "--object", "input.o",
        "--source", source, "--depfile", "input.d", "--manifest", "input.manifest.json",
        "--compiler", compiler, "--"
    ] + command,
             logfile=logfile,
             tee=False)
    return logfile


def manifest_key(directory):
    with open(directory + "/input.manifest.json", encoding="utf8") as input_file:
        return json.load(input_file)["key"]


write_inputs(first_dir, 11)
write_inputs(second_dir, 11, source="renamed.cpp")
first_log = run_cache(first_dir,
                      "-O1",
                      suffix="_first",
                      include_dir=first_dir + "/unused-search-path",
                      environment=["LC_ALL=C", "LC_CTYPE=C"])
test.file_grep(first_log, r"library cache miss")
first_key = manifest_key(first_dir)

second_log = run_cache(second_dir,
                       "-O1",
                       suffix="_hit",
                       include_dir=second_dir + "/different-unused-search-path",
                       environment=["LC_ALL=C", "LC_CTYPE=C.UTF-8"],
                       source="renamed.cpp")
test.file_grep(second_log, r"library cache hit")
if manifest_key(second_dir) != first_key:
    test.error("Identical inputs did not produce the same library cache key")
test.files_identical(first_dir + "/input.o", second_dir + "/input.o")

# Debug objects embed their compilation directory unless the user supplies an explicit prefix
# map.  Do not reuse another project's debug paths even when its executable code is identical.
debug_first_log = run_cache(first_dir, "-g", suffix="_debug_first")
test.file_grep(debug_first_log, r"library cache miss")
debug_first_key = manifest_key(first_dir)
debug_second_log = run_cache(second_dir, "-g", suffix="_debug_second", source="renamed.cpp")
test.file_grep(debug_second_log, r"library cache miss")
if manifest_key(second_dir) == debug_first_key:
    test.error("Debug objects from different build directories shared a cache key")

# Coverage, profile-guided optimization, split DWARF, and save-temps create or consume files that
# an object-only cache cannot reproduce.  These modes must compile locally instead of returning a
# superficially valid object without its companion files.
coverage_log = run_cache(first_dir, "--coverage", suffix="_coverage_bypass")
test.file_grep(coverage_log, r"library cache bypass: --coverage")
if os.path.exists(first_dir + "/input.manifest.json"):
    test.error("Cache bypass left a stale local manifest")
if not os.path.isfile(first_dir + "/input.o"):
    test.error("Cache bypass did not compile a local object")

# Response files can carry code-generation options that do not affect preprocessed text.  Until
# their recursive inputs can be represented in the manifest, preserve correctness by bypassing.
with open(first_dir + "/options.rsp", "w", encoding="utf8") as output:
    output.write("-O1\n")
response_log = run_cache(first_dir, "@options.rsp", suffix="_response_bypass")
test.file_grep(response_log, r"library cache bypass: @options.rsp")
if os.path.exists(first_dir + "/input.manifest.json"):
    test.error("Response-file cache bypass left a stale local manifest")
if not os.path.isfile(first_dir + "/input.o"):
    test.error("Response-file cache bypass did not compile a local object")

# "auto" must select the user's platform cache rather than create a literal auto directory in
# the build tree.  Keep XDG_CACHE_HOME isolated so the test neither consumes nor modifies the
# developer's real cache.
auto_environment = ["LC_ALL=C", "XDG_CACHE_HOME=" + auto_cache_home]
auto_first_log = run_cache(first_dir,
                           "-O1",
                           cache="auto",
                           suffix="_auto_first",
                           include_dir=first_dir + "/unused-search-path",
                           environment=auto_environment)
test.file_grep(auto_first_log, r"library cache miss")
auto_second_log = run_cache(second_dir,
                            "-O1",
                            cache="auto",
                            suffix="_auto_hit",
                            include_dir=second_dir + "/different-unused-search-path",
                            environment=auto_environment,
                            source="renamed.cpp")
test.file_grep(auto_second_log, r"library cache hit")
if not os.path.isdir(auto_cache_home + "/verilator/library"):
    test.error("Automatic library cache did not use XDG_CACHE_HOME")
if os.path.exists(first_dir + "/auto") or os.path.exists(second_dir + "/auto"):
    test.error("Automatic library cache created a literal build-local auto directory")

launcher = shutil.which("ccache") or shutil.which("sccache")
if launcher:
    launcher_log = run_cache(second_dir,
                             "-O1",
                             suffix="_launcher_hit",
                             include_dir=second_dir + "/different-unused-search-path",
                             environment=["LC_ALL=C", "LC_CTYPE=C.UTF-8"],
                             source="renamed.cpp",
                             launcher=launcher)
    test.file_grep(launcher_log, r"library cache hit")
    if manifest_key(second_dir) != first_key:
        test.error("Compiler launcher changed the library cache key")

write_inputs(second_dir, 23, source="renamed.cpp")
changed_log = run_cache(second_dir, "-O1", suffix="_dependency_changed", source="renamed.cpp")
test.file_grep(changed_log, r"library cache miss")
if manifest_key(second_dir) == first_key:
    test.error("Changed header contents did not invalidate the library cache")

write_inputs(first_dir, 11)
flags_log = run_cache(first_dir, "-O2", suffix="_flags_changed")
test.file_grep(flags_log, r"library cache miss")
if manifest_key(first_dir) == first_key:
    test.error("Changed compiler flags did not invalidate the library cache")

cached_object = os.path.join(cache_dir, first_key[:2], first_key[2:] + ".o")
with open(cached_object, "wb") as output:
    output.write(b"corrupt")
corrupt_log = run_cache(first_dir, "-O1", suffix="_corrupt")
test.file_grep(corrupt_log, r"library cache miss")
if os.path.getsize(first_dir + "/input.o") <= len(b"corrupt"):
    test.error("A corrupt cached object was reused")

with open(blocked_cache, "w", encoding="utf8") as output:
    output.write("not a directory\n")
bypass_log = run_cache(first_dir, "-O3", cache=blocked_cache, suffix="_unavailable")
test.file_grep(bypass_log, r"cache unavailable, using local object")
if not os.path.isfile(first_dir + "/input.o"):
    test.error("Unavailable cache did not fall back to local compilation")

test.passes()
