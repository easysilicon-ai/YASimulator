#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap
import coverage_covergroup_common

test.scenarios('vlt')

test.compile(verilator_flags2=['--coverage', '--Wno-COVERIGN'])
test.execute()
coverage_covergroup_common.covergroup_coverage_report(test)
report = test.obj_dir + '/covergroup_report.txt'
test.file_grep(report, r'cg\[0\]\.AWBURST_AWLEN_CROSS\.incr_short \[cross\]: 1')
test.file_grep(report, r'cg\[0\]\.AWBURST_AWLEN_CROSS\.fixed_wrap_short \[cross\]: 2')
test.file_grep(report, r'cg\[0\]\.AWBURST_AWLEN_CROSS\.ignr \[ignore,cross\]: 2')
test.file_grep_not(report, r'cg\[0\]\.AWBURST_AWLEN_CROSS\.fixed_x_long_len')
test.file_grep(report, r'cg_cross_bin_iff\[0\]\.guarded_cross\.fixed_long \[cross\]: 1')
test.file_grep(report, r'cg_cross_bin_iff\[0\]\.guarded_cross\.incr_short \[cross\]: 1')
test.file_grep_not(report, r'cg_cross_bin_iff\[0\]\.guarded_cross\.fixed_x_long_len')
test.files_identical(report, test.golden_filename)
test.passes()
