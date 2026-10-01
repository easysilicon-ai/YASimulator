#!/usr/bin/env python3
# DESCRIPTION: Verilator: Regression driver fail limit option
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import os
import sys

import vltest_bootstrap

test.scenarios('dist')

site_dir = test.obj_dir + "/fail_max_site"
os.makedirs(site_dir, exist_ok=True)

fail_test = site_dir + "/t_driver_fail_max_bad.py"
running_test = site_dir + "/t_driver_fail_max_running.py"
skip_test = site_dir + "/t_driver_fail_max_after.py"
with open(fail_test, "w", encoding="utf-8") as helper:
    helper.write("""import vltest_bootstrap

test.priority(2)
test.scenarios('dist')
test.error('intentional fail-max regression failure')
""")
with open(running_test, "w", encoding="utf-8") as helper:
    helper.write("""import vltest_bootstrap

test.priority(1)
test.scenarios('dist')
test.passes()
""")
with open(skip_test, "w", encoding="utf-8") as helper:
    helper.write("""import vltest_bootstrap

test.priority(0)
test.scenarios('dist')
test.passes()
""")

test.run(cmd=[
    "cd",
    test.root + "/test_regress",
    "&&",
    "env",
    "-u",
    "TEST_REGRESS",
    "VERILATOR_TESTS_SITE=" + os.path.abspath(site_dir),
    sys.executable,
    "driver.py",
    "--jobs",
    "1",
    "--fail-max",
    "1",
    "--dist",
    "--site",
    "--driver-clean",
    "--obj-suffix",
    "_nested_fail_max",
    os.path.abspath(fail_test),
    os.path.abspath(running_test),
    os.path.abspath(skip_test),
],
         fails='any',
         logfile=test.run_log_filename)

test.file_grep(test.run_log_filename, r"Passed 1  Failed 1  Skipped 1")
test.file_grep_not(test.run_log_filename, r"Child test did not return status")

test.passes()
