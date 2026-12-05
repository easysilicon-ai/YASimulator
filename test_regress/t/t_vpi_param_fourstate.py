#!/usr/bin/env python3
# DESCRIPTION: Verilator: Four-state VPI parameter metadata
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_vpi_param.v'
test.pli_filename = 't/t_vpi_param.cpp'

test.compile(make_top_shell=False,
             make_main=False,
             make_pli=True,
             v_flags2=['+define+USE_VPI_NOT_DPI'],
             verilator_flags2=[
                 '--exe', '--fourstate', '-Wno-FUTURE', '--vpi', '--no-l2name', test.pli_filename
             ])

test.execute(use_libvpi=True, expect_filename='t/t_vpi_param.out')

test.passes()
