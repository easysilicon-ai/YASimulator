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
test.timeout(30)

# Many harmless virtual methods and a few finishing override families must scale
# without scanning every method again whenever a finish flag propagates.
class_count = 2500
method_count = 32
source = ['module t;', 'class Base;']
for method in range(method_count):
    source.append(f'virtual function void work{method}(); endfunction')
source.append('endclass')
source.extend([
    'class UnrelatedBase; endclass',
    'class UnrelatedLeafA extends UnrelatedBase;',
    'virtual function void work0(); if ($test$plusargs("finish")) $finish; endfunction',
    'endclass',
    'class UnrelatedLeafB extends UnrelatedBase;',
    'virtual function void work0(); endfunction',
    'function void call_work(); work0(); endfunction',
    'endclass',
])
for index in range(class_count):
    source.append(f'class Child{index} extends Base;')
    for method in range(method_count):
        body = 'if ($test$plusargs("finish")) $finish;' if index == 0 and method < 16 else ''
        source.append(f'virtual function void work{method}(); {body} endfunction')
    source.append('endclass')
source.extend([
    f'Base handles[{class_count}];', 'initial begin',
    'UnrelatedLeafA unrelated_a;', 'UnrelatedLeafB unrelated_b;'
])
for index in range(class_count):
    source.append(f'Child{index} obj{index};')
for index in range(class_count):
    source.append(f'obj{index} = new; handles[{index}] = obj{index};')
source.extend(['unrelated_a = new; unrelated_b = new;',
               'unrelated_a.work0(); unrelated_b.call_work();'])
source.append('foreach (handles[index]) begin')
for method in range(method_count):
    source.append(f'handles[index].work{method}();')
source.extend(['end', 'end', 'endmodule'])
test.top_filename = test.obj_dir + '/' + test.name + '.v'
test.write_wholefile(test.top_filename, '\n'.join(source) + '\n')
test.compile(make_main=False,
             verilator_make_gmake=False,
             verilator_flags2=['--no-skip-identical', '--stats'])
test.file_grep(test.stats, r'Optimizations, Virtual finish inheritance edges\s+(\d+)',
               2 * class_count * method_count)
unrelated_file = test.glob_one(test.obj_dir + '/*UnrelatedLeafB__Vclpkg__0.cpp')
unrelated_text = test.file_contents(unrelated_file)
if '::__VnoInFunc_call_work' not in unrelated_text:
    test.error('Missing unrelated virtual method caller')
if 'gotFinish()' in unrelated_text:
    test.error('Finishing sibling without an ancestor declaration affected unrelated caller')

test.passes()
