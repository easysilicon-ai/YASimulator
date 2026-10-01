# DESCRIPTION: Verilator: UVM DPI test-log path normalization
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3,
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import re


def check_log(test, version):
    source = test.obj_dir + "/vlt_sim.log"
    normalized = source + ".normalized"
    # A symlinked object directory changes only this C __FILE__ diagnostic path.
    pattern = r'(?<=UVM Report )\S*/t/uvm/' + re.escape(version) + r'/dpi/uvm_hdl_verilator\.c'
    replacement = '../../t/uvm/' + version + '/dpi/uvm_hdl_verilator.c'
    test.file_sed(source, normalized, lambda data: re.sub(pattern, replacement, data))
    test.files_identical(normalized, test.golden_filename, is_logfile=True)
