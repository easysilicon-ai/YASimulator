#!/usr/bin/env python3
# DESCRIPTION: Verilator: Reusable library groups are opt-in and can bypass the cache
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

from pathlib import Path

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_flag_output_groups_library.sv'

for name, options, enabled in [
    ('default', [], False),
    ('disabled', ['--output-groups-library', '0'], False),
    ('enabled_uncached', ['--output-groups-library', '1'], True),
]:
    test.compile(verilator_flags2=[
        '--timing',
        '--fourstate',
        '-Wno-FUTURE',
        '--output-groups',
        '4',
        '+define+ADD_USER_CLASS',
    ] + options,
                 v_flags2=['-v', 't/t_flag_output_groups_library_lib.sv'],
                 make_flags=['VM_LIBRARY_CACHE='])
    classes = Path(test.obj_dir) / (test.vm_prefix + '_classes.mk')
    expected = 'VM_OUTPUT_GROUPS_LIBRARY = ' + ('1' if enabled else '0')
    if expected not in classes.read_text(encoding='utf8'):
        test.error(name + ': reusable library setting differs')
    log = (Path(test.obj_dir) / 'vlt_gcc.log').read_text(encoding='utf8')
    if 'verilator_library_cache ' in log:
        test.error(name + ': VM_LIBRARY_CACHE= did not bypass the object cache')
    test.execute()

test.passes()
