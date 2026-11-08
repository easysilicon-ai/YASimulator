#!/usr/bin/env python3
# DESCRIPTION: Verilator: Formatted conditional arms preserve evaluation and reuse temporaries
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile()
generated = test.glob_one(test.obj_dir + '/*aFormatter__Vclpkg__0.cpp')
test.file_grep(generated, r'\{\n\s+std::string __Vtemp_1;')
# The two outer arguments and their lazy nested arguments overlap and must use distinct slots.
test.file_grep(
    generated,
    r'std::string __Vtemp_1;\n\s+std::string __Vtemp_2;\n'
    r'\s+std::string __Vtemp_3;\n\s+std::string __Vtemp_4;',
)
# Two sequential nested calls reuse slot 0; the second statement needs slot 1 while slot 0 is live.
test.file_grep(
    generated,
    r'std::string __VlefCall_1__bracket;\n\s+std::string __VlefCall_0__touch;',
)
test.file_grep_not(generated, r'__VlefCall_2__')
test.file_grep(generated, r'\{\n\s+std::string __Vlef')
test.file_grep_not(generated, r'// Locals\n\s+std::string __Vtemp_')
test.file_grep_not(generated, r'// Body\n\s+std::string __Vlef')
nested_generated = test.glob_one(test.obj_dir + '/*aNestedFormatter__Vclpkg__0.cpp')
# Each function reuses one string slot between sequential or mutually exclusive statements.
test.file_grep_count(nested_generated, r'\{\n\s+std::string __Vtemp_[0-9]+;', 6)
test.file_grep_not(
    nested_generated,
    r'\{\n\s+std::string __Vtemp_[0-9]+;\n\s+std::string __Vtemp_[0-9]+;',
)
# The two complete if conditions reuse their string/call-result slots, while the two nested
# calls within either condition remain distinct.
test.file_grep(nested_generated, r'__VlefCall_1__condition_matches')
test.file_grep_not(nested_generated, r'__VlefCall_2__condition_value')
test.execute()

test.compile(verilator_flags2=['--fourstate', '-Wno-FUTURE'])
test.execute()

test.compile(verilator_flags2=['--protect-ids'])
test.execute()

test.compile(verilator_flags2=['--fourstate', '--protect-ids', '-Wno-FUTURE'])
test.execute()

test.passes()
