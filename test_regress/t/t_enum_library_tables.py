#!/usr/bin/env python3
# DESCRIPTION: Verilator: Shared enum lookup tables across library specializations
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_enum_library_tables.sv'

flags = ['--binary', '--stats', '--output-groups', '4', '--output-groups-library', '1']
library = ['-v', 't/t_enum_library_tables_lib.sv']
for extra in [[], ['--fourstate', '-Wno-FUTURE'], ['--protect-ids'],
              ['--fourstate', '-Wno-FUTURE', '--protect-ids']]:
    test.compile(verilator_flags2=flags + extra, v_flags2=library)
    test.execute()
    test.file_grep(test.stats, r'Optimizations, Shared enum lookup tables\s+(\d+)', 12)

test.passes()
