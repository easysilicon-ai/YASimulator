#!/usr/bin/env python3
# DESCRIPTION: Verilator: Two-state event-network performance workload
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile(make_main=False, verilator_flags2=['--exe', test.pli_filename])
test.file_grep(test.obj_dir + "/" + test.vm_prefix + "_classes.mk", r'VM_ASSERT\s*=\s*0')
test.execute()

test.passes()
