#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('simulator')

test.compile()

header = test.obj_dir + "/" + test.vm_prefix + "_cleanup_pkg.h"
implementation = test.obj_dir + "/" + test.vm_prefix + "_cleanup_pkg__Slow.cpp"
test.file_grep(header, r'_cleanup_pkg\(\) = default;')
test.file_grep(header, r'~V.*_cleanup_pkg\(\) = default;')
test.file_grep(header, r'void dtor\(\) \{')
test.file_grep_not(implementation, r'::dtor\(\)')

test.execute()

test.passes()
