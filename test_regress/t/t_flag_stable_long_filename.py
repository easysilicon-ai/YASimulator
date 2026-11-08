#!/usr/bin/env python3
# DESCRIPTION: Verilator: Stable writes support legal filenames near NAME_MAX
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import os

import vltest_bootstrap

test.scenarios('vlt')
outer = 'Outer' + 'a' * 85
inner = 'Inner' + 'b' * 102
library = test.obj_dir + '/library.sv'
test.top_filename = test.obj_dir + '/project.sv'
test.write_wholefile(
    library, f'''
package p;
  class {outer};
    class {inner};
      int value = 42;
    endclass
    {inner} item;
    function new(); item = new; endfunction
    function int get(); return item.value; endfunction
  endclass
endpackage
''')
test.write_wholefile(
    test.top_filename, f'''
module t;
  initial begin
    p::{outer} item;
    item = new;
    #1;
    if (item.get() != 42) $stop;
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
''')
flags = [
    '--binary', '--no-skip-identical', '--output-groups', '4', '--output-groups-library', '1',
    '--output-groups-stable'
]
test.compile(verilator_flags2=flags, v_flags2=['-v', library])
test.execute()
long_files = [
    filename for filename in test.glob_some(test.obj_dir + '/*.cpp')
    if len(os.path.basename(filename)) >= 252
]
if not long_files:
    test.error('Expected a generated filename whose .tmp suffix exceeds NAME_MAX')
timestamps = {filename: os.stat(filename).st_mtime_ns for filename in long_files}
forced_cache_objects = 0
for filename in test.glob_some(test.obj_dir + '/*.cpp'):
    stem = filename[:-4]
    if len(os.path.basename(stem + '.manifest.json')) > 255 and os.path.exists(stem + '.o'):
        test.unlink_ok(stem + '.o')
        forced_cache_objects += 1
if not forced_cache_objects:
    test.error('Expected a library object that requires a compact manifest filename')
test.compile(verilator_flags2=flags, v_flags2=['-v', library])
test.execute()
for filename, timestamp in timestamps.items():
    if os.stat(filename).st_mtime_ns != timestamp:
        test.error('Unchanged long output filename lost its original timestamp')

test.passes()
