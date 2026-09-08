#!/usr/bin/env python3
# DESCRIPTION: Verilator: Preserve matching SystemC package usage requirements
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('dist')
if not test.have_cmake:
    test.skip('No cmake installed')

for mode in ('match', 'mismatch', 'multiconfig', 'legacy'):
    test.run(cmd=[
        'cmake', '-S', 't/t_cmake_systemc_import', '-B', test.obj_dir + '/' +
        mode, '-DVERILATOR_ROOT=' + os.path.abspath(test.root), '-DIMPORT_MODE=' + mode
    ])

test.passes()
