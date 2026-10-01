#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2024 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap
import shlex

test.scenarios('vlt')

# This doesn't use the general compile rule as we want to make sure we form
# prefix properly using post-escaped identifiers. The literal $- in the
# build directory also checks that --build does not expand shell parameters.
test.run(cmd=[
    os.environ["VERILATOR_ROOT"] + "/bin/verilator",
    "--binary",
    "--Mdir " + shlex.quote(test.obj_dir + "/t_mod_dollar$-"),
    shlex.quote('t/t_mod_dollar$.v'),
],
         verilator_run=True)

test.passes()
