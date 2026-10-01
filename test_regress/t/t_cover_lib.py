#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2024 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import re

import vltest_bootstrap

test.scenarios('vlt')

test.compile(v_flags2=["--coverage t/t_cover_lib_c.cpp"],
             verilator_flags2=["--exe -Wall -Wno-DECLFILENAME"],
             make_flags=['CPPFLAGS_ADD=-DTEST_OBJ_DIR="' + test.obj_dir + '"'],
             make_top_shell=False,
             make_main=False)

test.execute()


def compare_coverage(name, golden):
    source = test.obj_dir + "/" + name + ".dat"
    normalized = source + ".normalized"
    # The object directory may be a symlink, changing only the C++ __FILE__ path.
    test.file_sed(
        source, normalized,
        lambda data: re.sub(r'(?<=\x01f\x02)[^\x01\n]*t/t_cover_lib_c\.cpp(?=\x01l\x02)',
                            '../../t/t_cover_lib_c.cpp', data))
    test.files_identical_sorted(normalized, golden)


compare_coverage("coverage1", "t/t_cover_lib__1.out")
compare_coverage("coverage2", "t/t_cover_lib__2.out")
compare_coverage("coverage3", "t/t_cover_lib__3.out")
compare_coverage("coverage4", "t/t_cover_lib__4.out")
compare_coverage("coverage1_per_instance", "t/t_cover_lib__1_per_instance.out")

test.passes()
