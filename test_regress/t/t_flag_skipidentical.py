#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2024 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap
import shutil
import time

FileTimes = {}


def prep_output_file(filename):
    oldstats = os.path.getmtime(filename)
    if not oldstats:
        test.error("No output file found: " + filename)
    print("Old %s mtime=%d" % (filename, oldstats))
    FileTimes[filename] = oldstats


def check_times():
    for filename, oldtime in FileTimes.items():
        newstats = os.path.getmtime(filename)
        print("New %s mtime=%d" % (filename, newstats))
        if oldtime != newstats:
            test.error("--skip-identical was ignored -- regenerated %s" % (filename))


test.scenarios('vlt')

# Generated HDL can be large and is often rewritten without a content change.  Keep this source
# above the former 1 MiB hash limit to ensure such rewrites still use the hash fallback.
source_filename = test.top_filename
test.top_filename = test.obj_dir + "/" + test.name + ".v"
test.write_wholefile(test.top_filename,
                     test.file_contents(source_filename) + "// " + ("x" * (1024 * 1024)) + "\n")

test.setenv('VERILATOR_DEBUG_SKIP_HASH', "1")
test.compile(verilator_flags2=['--stats'])

print("NOTE: use --debugi, as --debug in driver turns off skip-identical")

prep_output_file(test.obj_dir + "/V" + test.name + ".cpp")
prep_output_file(test.obj_dir + "/V" + test.name + "__stats.txt")

time.sleep(2)  # Or else it might take < 1 second to compile and see no diff.

print("\nTest skip without hash fallback")
test.setenv('VERILATOR_DEBUG_SKIP_IDENTICAL', "1")
test.setenv('VERILATOR_DEBUG_SKIP_HASH', "1")
test.compile(verilator_flags2=['--stats'])
check_times()

time.sleep(2)  # Or else it might take < 1 second to compile and see no diff.

print("\nTest skip with hash fallback")
os.utime(test.top_filename, None)
test.setenv('VERILATOR_DEBUG_SKIP_IDENTICAL', "1")
test.setenv('VERILATOR_DEBUG_SKIP_HASH', "")
test.compile(verilator_flags2=['--stats'])
check_times()

print("\nTest compiler executable changes")
test.setenv('VERILATOR_DEBUG_SKIP_IDENTICAL', "")
compiler = os.environ.get('VERILATOR_BIN') or os.environ['VERILATOR_ROOT'] + '/bin/verilator_bin'
for name in ['compiler_a', 'compiler_b']:
    replacement = os.path.abspath(test.obj_dir + '/' + name)
    shutil.copy2(compiler, replacement)
    test.setenv('VERILATOR_BIN', replacement)
    test.compile(verilator_flags2=['--stats'])
    with open(test.obj_dir + '/V' + test.name + '__verFiles.dat',
              encoding='utf8') as dependency_file:
        if replacement not in dependency_file.read():
            test.error('Compiler change did not refresh generated dependencies')

prep_output_file(test.obj_dir + "/V" + test.name + ".cpp")
prep_output_file(test.obj_dir + "/V" + test.name + "__stats.txt")
test.setenv('VERILATOR_DEBUG_SKIP_IDENTICAL', "1")
test.compile(verilator_flags2=['--stats'])
check_times()

test.passes()
