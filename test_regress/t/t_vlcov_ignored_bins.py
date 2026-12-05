#!/usr/bin/env python3
# DESCRIPTION: Verilator: Excluded covergroup bins do not affect coverage reports
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import os

import vltest_bootstrap

from coverage_common import init_log, run_vlcov, vlcov_run_context

test.scenarios('dist')

source = test.obj_dir + '/coverage_source.sv'
with open(source, 'w', encoding='utf8') as stream:
    stream.write('// First bin\n// Second bin\n// Third bin\n')


def point(name, line, kind=''):
    filename = 'excluded_bins.sv' if kind else source
    hier = 'tb.excluded_' + kind if kind else 'tb.cg'
    return (f'\001f\002{filename}\001l\002{line}\001t\002covergroup'
            f'\001page\002v_covergroup/demo\001h\002{hier}\001bin\002{name}' +
            (f'\001bin_type\002{kind}' if kind else ''))


counts = {
    point('first', 1): 0,
    point('second', 2): 1,
    point('third', 3): 0,
    point('ignore_zero', 1, 'ignore'): 0,
    point('ignore_hit', 2, 'ignore'): 100,
    point('illegal_zero', 3, 'illegal'): 0,
    point('illegal_hit', 4, 'illegal'): 5,
}
first = test.obj_dir + '/first.dat'
second = test.obj_dir + '/second.dat'
merged = test.obj_dir + '/merged.dat'
with open(first, 'w', encoding='utf8') as stream:
    stream.write('# SystemC::Coverage-3\n')
    for key, count in counts.items():
        stream.write(f"C '{key}' {count}\n")
with open(second, 'w', encoding='utf8') as stream:
    stream.write('# SystemC::Coverage-3\n')
    stream.write(f"C '{point('third', 3)}' 1\n")

log = test.obj_dir + '/vlcov.log'
init_log(log)
context = vlcov_run_context(test, log, test.obj_dir + '/vlcov.tmp')
run_vlcov(context, 'summary before merge', args=['--report', 'summary', first])
run_vlcov(context,
          'summary and hierarchy after merge',
          args=['--report', 'summary,hier', '--write', merged, first, second])
run_vlcov(context, 'rank ignores diagnostic bins', args=['--rank', first, second])
test.files_identical(log, test.golden_filename)

# Excluding bins from reports must not remove their diagnostic counters.
counts[point('third', 3)] = 1
with open(merged, encoding='utf8') as stream:
    actual = {}
    for line in stream:
        if line.startswith('C '):
            key, value = line.rsplit(' ', 1)
            actual[key[3:-1]] = int(value)
if actual != counts:
    test.error('Merged database lost or changed excluded-bin counters')

test.run(cmd=[
    os.environ['VERILATOR_ROOT'] + '/bin/verilator_coverage', '--write-info',
    test.obj_dir + '/coverage.info', merged
],
         verilator_run=True)
with open(test.obj_dir + '/coverage.info', encoding='utf8') as stream:
    if 'excluded_bins.sv' in stream.read():
        test.error('Excluded covergroup bins leaked into LCOV coverage')

# An excluded bin's source file need not exist for source annotation.
test.run(cmd=[
    os.environ['VERILATOR_ROOT'] + '/bin/verilator_coverage', '--annotate',
    test.obj_dir + '/annotated', '--annotate-points', merged
],
         verilator_run=True)
test.file_grep(test.obj_dir + '/annotated/coverage_source.sv', 'Second bin')

test.passes()
