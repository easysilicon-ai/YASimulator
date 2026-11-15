#!/usr/bin/env python3
# DESCRIPTION: Verilator: Coverage hierarchy renaming scales and preserves counter aliases
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

test.compile(top_filename='t/t_cover_lib.v',
             verilator_flags2=['--coverage-user', '--exe', 't/t_cover_rename.cpp'],
             make_main=False)

# Bound the CPU cost of naming a large VIP coverage database, independently of build time.
test.timeout(60)
test.execute()


def check_records(filename, expected):
    records = {}
    for line in test.file_contents(test.obj_dir + '/' + filename).splitlines():
        if not line.startswith("C '"):
            continue
        encoded, hits = line[3:].rsplit("' ", 1)
        decoded = encoded.replace(r'\u0001', '\x01').replace(r'\u0002', '\x02')
        fields = dict(field.split('\x02', 1) for field in decoded.split('\x01')[1:])
        records[fields['o']] = (fields['h'], int(hits))
    if records != expected:
        test.error(f'{filename}: got {records!r}, expected {expected!r}')


check_records(
    'rename1.dat', {
        'stress': ('stress.renamed', 300000),
        'kept_shared': ('shared.renamed', 7),
        'dropped_shared': ('shared.renamed', 7),
        'kept_late': ('late.renamed', 11),
        'kept_wide': ('initial', 4294967299),
    })
check_records(
    'rename2.dat', {
        'kept_shared': ('shared.kept', 5),
        'kept_late': ('late.retained', 13),
        'kept_wide': ('initial', 0),
    })
check_records(
    'rename3.dat', {
        'kept_shared': ('shared.alias', 19),
        'kept_alias': ('shared.alias', 19),
        'kept_late': ('late.retained', 13),
        'kept_wide': ('initial', 0),
    })
check_records('rename4.dat', {'reinserted': ('fresh', 23)})

test.passes()
