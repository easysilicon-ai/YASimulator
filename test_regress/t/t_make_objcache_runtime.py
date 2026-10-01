#!/usr/bin/env python3
# DESCRIPTION: Verilator: Detect ccache installed after configure
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import os
import shlex

import vltest_bootstrap

test.scenarios('vlt')

test.top_filename = "t_a1_first_cc.v"
test.compile(verilator_make_gmake=False)

fake_bin = os.path.abspath(test.obj_dir + "/fake-bin")
fake_ccache = fake_bin + "/ccache"
fake_marker = fake_bin + "/used"
test.mkdir_ok(fake_bin)
with open(fake_ccache, "w", encoding="utf8") as output:
    output.write("#!/bin/sh\n")
    output.write("touch " + shlex.quote(fake_marker) + "\n")
    output.write('exec "$@"\n')
os.chmod(fake_ccache, 0o755)

detected_log = test.obj_dir + "/objcache_detected.log"
test.run(cmd=["env", "-u", "OBJCACHE", "PATH=" + fake_bin + ":" + os.environ["PATH"],
              os.environ["MAKE"], "-C", test.obj_dir, "-f", test.vm_prefix + ".mk",
              "debug-make"],
         logfile=detected_log)
test.file_grep(detected_log, r"^OBJCACHE: ccache$")

test.run(cmd=["env", "-u", "OBJCACHE", "PATH=" + fake_bin + ":" + os.environ["PATH"],
              os.environ["MAKE"], "-C", test.obj_dir, "-f", test.vm_prefix + ".mk"])
if not os.path.exists(fake_marker):
    test.error("Runtime-detected ccache was not invoked")

disabled_log = test.obj_dir + "/objcache_disabled.log"
test.run(cmd=["env", "-u", "OBJCACHE", "PATH=" + fake_bin + ":" + os.environ["PATH"],
              os.environ["MAKE"], "-C", test.obj_dir, "-f", test.vm_prefix + ".mk",
              "debug-make", "OBJCACHE="],
         logfile=disabled_log)
test.file_grep(disabled_log, r"^OBJCACHE:\s*$")

test.passes()
