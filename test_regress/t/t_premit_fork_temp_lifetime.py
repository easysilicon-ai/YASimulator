#!/usr/bin/env python3
# DESCRIPTION: Verilator: Lifted temporaries passed to fork coroutines retain their lifetime
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile(v_flags2=['--binary'])
generated = test.glob_one(test.obj_dir + '/*aRunner__Vclpkg__0.cpp')
# process::self() is inserted for disableable fork branches.  Its lifted return temporary is
# passed by reference to a spawned coroutine, so it must remain in the caller's coroutine frame.
test.file_grep(
    generated,
    r'VL_KEEP_THIS;\n\s+VlClassRef<.*process> __VlefCall_[0-9]+__self;',
)
test.execute()

test.passes()
