#!/usr/bin/env python3
# DESCRIPTION: Verilator: Exact assertion-identifier control selection

# This file ONLY is placed under the Creative Commons Public Domain.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: CC0-1.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile(verilator_flags2=['--binary', '--assert', '--timing'])
test.file_grep(test.obj_dir + "/" + test.vm_prefix + "_classes.mk", r'VM_ASSERT\s*=\s*1')
test.execute()

test.passes()
