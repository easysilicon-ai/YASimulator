#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')


def compile_with_model_flag(value, output_split):
    test.compile(v_flags2=[
        "--output-groups-stable",
        "--output-split " + str(output_split),
        "--output-split-cfuncs " + str(output_split),
        "-CFLAGS -DVM_USER_FLAG=77",
        "--build-model-cflags -DVM_MODEL_ONLY_FLAG=" + str(value),
        "t/t_flag_build_model_cflags_c.cpp",
    ])


compile_with_model_flag(123, 0)
test.execute(logfile=test.obj_dir + "/vlt_sim_123.log")
test.file_grep(test.obj_dir + "/vlt_sim_123.log", r'MODEL_FLAG=123')

# Exercise the parallel/PCH rules after the non-parallel unity rule above.
compile_with_model_flag(456, 1)
test.execute(logfile=test.obj_dir + "/vlt_sim_456.log")
test.file_grep(test.obj_dir + "/vlt_sim_456.log", r'MODEL_FLAG=456')

# Stable generated sources keep their timestamps.  Changing only model CFLAGS
# must nevertheless invalidate both their PCH and object files.
compile_with_model_flag(789, 1)
test.execute(logfile=test.obj_dir + "/vlt_sim_789.log")
test.file_grep(test.obj_dir + "/vlt_sim_789.log", r'MODEL_FLAG=789')

test.file_grep(test.obj_dir + "/" + test.vm_prefix + ".mk",
               r'VM_USER_CFLAGS\s*=.*\\\n\s+-DVM_USER_FLAG=77')
test.file_grep(test.obj_dir + "/" + test.vm_prefix + ".mk",
               r'VM_MODEL_CFLAGS\s*=.*\\\n\s+-DVM_MODEL_ONLY_FLAG=789')

test.passes()
