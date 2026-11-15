#!/usr/bin/env python3
# DESCRIPTION: Verilator: Random four-state numeric differential matrix
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import os
import sys

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = test.obj_dir + "/" + test.name + ".v"
test.run(cmd=[
    sys.executable,
    os.environ["VERILATOR_ROOT"] + "/fourstate/tests/generators/random_numeric.py",
    "--output",
    test.top_filename,
],
         verilator_run=True)
test.compile(
    verilator_flags2=['--binary', '--fourstate', '--timing', '--x-assign', '1', '-Wno-FUTURE'])
test.execute()
test.passes()
